#include "sleep.h"

#include "accel.h"
#include <string.h>
#include <stdio.h>
#include "leds.h"
#include "log.h"
#include "usb_app.h"

#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "hardware/powman.h"
#include "pico/aon_timer.h"
#include "pico/low_power.h"
#include "pico/stdlib.h"
#include "tusb.h"

#define PIN_INT1 23
#define TAG 0x50534C50u /* 'PSLP' */
#define RAIL_DROP_MS 2000
#define SLEEP_ARM_TRIES 20

volatile int g_woke_from_pstate;

#ifdef POV_BENCH
static void pstate_resume(pstate_bitset_t *pstate) {
    (void)pstate;
    g_woke_from_pstate = 1;
}
#endif

static uint32_t aon_ms(void) {
    struct timespec ts;
    if (!aon_timer_is_running()) {
        struct timespec zero = {0, 0};
        aon_timer_start(&zero);
    }
    if (!aon_timer_get_time(&ts)) return 0;
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull);
}

int wake_threshold(double wake_g) {
    int ths = (int)(wake_g * 1000.0 / (8.0 * 16.0) + 0.5);
    if (ths < 1) ths = 1;
    if (ths > 127) ths = 127;
    return ths;
}

double wake_g_actual(double wake_g) {
    return wake_threshold(wake_g) * 8.0 * 16.0 / 1000.0;
}

void wake_int_setup(double wake_g) {
    accel_spi_slow(1);
    accel_wake_config(wake_threshold(wake_g), 0);
    accel_spi_slow(0);
}

static void wait_ms(int ms) {
    absolute_time_t until = make_timeout_time_ms(ms);
    while (!time_reached(until)) {
        watchdog_update();
        usb_task();
    }
}

static int int_source_idle(void) {
    uint8_t src = accel_read(0x31);
    accel_read(0x35);
    return (src & 0x40) == 0;
}

int wake_arm(void) {
    /* Clearing the latch makes the pin blip again about 50 ms later. */
    for (int i = 0; i < 8; i++) {
        accel_read(0x26);
        wait_ms(30);
        if (int_source_idle()) {
            wait_ms(80);
            if (int_source_idle()) return 1;
        }
    }
    return 0;
}

#ifdef POV_BENCH
static void hold_out(uint pin, int high) {
    gpio_put(pin, high ? 1 : 0);
    gpio_set_dir(pin, GPIO_OUT);
    gpio_set_function(pin, GPIO_FUNC_SIO);
}

static void hold_pins(void) {
    uint32_t keep = 0;
    for (int pin = 3; pin <= 19; pin++) keep |= 1u << pin;
    keep |= (1u << 22) | (1u << 23) | (1u << 24) | (1u << 25);
    low_power_set_pins_low_leakage_exclude_mask(keep);
    for (int pin = 3; pin <= 18; pin++) hold_out((uint)pin, 1);
    /* Drive MOSI / SCK / CS / SHCP as outputs without gpio_init(). That
     * function goes input first and a low CS clocks garbage into the
     * accelerometer. SPI mode 3 idle is SCK high, CS high. SHCP stays low
     * so the 74HC595s do not shift. */
    hold_out(19, 0);
    hold_out(22, 1);
    hold_out(24, 1);
    hold_out(25, 0);
    gpio_set_input_enabled(PIN_INT1, true);
    gpio_disable_pulls(PIN_INT1);
}

static void mark_sleep_time(void) {
    powman_hw->scratch[0] = TAG;
    powman_hw->scratch[1] = aon_ms();
}

static void usb_off(void) {
    usb_disconnect();
    absolute_time_t until = make_timeout_time_ms(20);
    while (!time_reached(until)) usb_task();
    tud_deinit(0);
}

static int enter_pstate(pstate_bitset_t *ps) {
    mark_sleep_time();
    hold_pins();
    if (accel_int1_high()) return -2;

    usb_off();
    /* A leftover alarm from the AON clock would make powman refuse to
     * isolate the core. GPIO23 is the only wake we want. */
    powman_disable_alarm_wakeup();
    powman_disable_all_wakeups();
    if (accel_int1_high()) return -2;

    /* Same path as the 5 s USB-gap bench: PRIMASK, no GPIO IRQ, no
     * SLEEPDEEP, infinite WFI. The GPIO-IRQ loop we had here was ordinary
     * sleep at about 1.5 mA; powman never cut the switched-core domain.
     * A successful power-down reboots and never returns. */
    int rc = low_power_pstate_until_gpio_pin_state(PIN_INT1, false, true, ps, pstate_resume);
    if (rc) {
        rc = low_power_pstate_until_gpio_pin_state(PIN_INT1, false, true, NULL, pstate_resume);
    }
    return rc;
}
#endif

/* Sleep arming, in order. Nothing releases the battery rail until every step has
 * been read back correctly, because a cane that sleeps without its wake interrupt
 * armed stays dead until it is plugged in. SC7A20 datasheet rev 1.3, section 12.
 *
 *   1. WHO_AM_I answers 0x11. The chip has been seen going silent for about a
 *      second, so wait for it rather than writing into nothing.
 *   2. CTRL1 = 0x00, power-down.
 *   3. Write the wake configuration. Each register is read straight back.
 *   4. CTRL1 = 0x4F: 50 Hz, low-power mode, X/Y/Z on. Read back.
 *   5. Let the data and the high-pass filter settle, then clear the latched
 *      motion interrupt (REFERENCE, INT1_SOURCE, INT2_SOURCE) until it stays idle.
 *   6. Read every register again, WHO_AM_I included.
 *   7. Release keep-awake.
 * A step that fails because the chip is not behaving starts the whole sequence
 * again. A motion interrupt that will not clear means the cane is moving, so give
 * up and go back to playing. Every miss is recorded: try, step, register, wanted,
 * got. */

#define WHO_AM_I_VAL 0x11
#define ALIVE_WAIT_MS 500
#define ARM_DEADLINE_MS 6000
#define REC_MAX 12

static char g_why[24];
static char g_bad[168];
void (*g_sleep_note)(int attempts, int ok, const char *bad);
const char *sleep_why(void) { return g_why; }

static struct { uint8_t try_n, stage, reg, want, got; } g_rec[REC_MAX];
static int g_rec_n;
static int g_down_ms;

static void rec(int try_n, char stage, int reg, int want, int got) {
    snprintf(g_why, sizeof g_why, "%c r%02x=%02x", stage, reg, got);
    if (g_rec_n < REC_MAX) {
        g_rec[g_rec_n].try_n = (uint8_t)try_n;
        g_rec[g_rec_n].stage = (uint8_t)stage;
        g_rec[g_rec_n].reg = (uint8_t)reg;
        g_rec[g_rec_n].want = (uint8_t)want;
        g_rec[g_rec_n].got = (uint8_t)got;
        g_rec_n++;
    }
    pov_log("POV> PROBLEM: sleep try %d step %c reg 0x%02x wanted 0x%02x got 0x%02x", try_n, stage, reg, want, got);
}

static void rec_format(void) {
    g_bad[0] = 0;
    size_t n = 0;
    if (g_down_ms > 0) n += (size_t)snprintf(g_bad + n, sizeof g_bad - n, "silent %dms ", g_down_ms);
    for (int i = 0; i < g_rec_n && n + 14 < sizeof g_bad; i++)
        n += (size_t)snprintf(g_bad + n, sizeof g_bad - n, "%d%c%02x/%02x/%02x ", g_rec[i].try_n, g_rec[i].stage,
                              g_rec[i].reg, g_rec[i].want, g_rec[i].got);
}

/* Wait for WHO_AM_I. Adds to g_down_ms however long the chip stayed silent. */
static int wait_alive(int try_n) {
    absolute_time_t t0 = get_absolute_time();
    int who = 0;
    for (;;) {
        who = accel_read(0x0F);
        if (who == WHO_AM_I_VAL) break;
        if (absolute_time_diff_us(t0, get_absolute_time()) > ALIVE_WAIT_MS * 1000) {
            rec(try_n, 'i', 0x0F, WHO_AM_I_VAL, who);
            return 0;
        }
        wait_ms(5);
    }
    int ms = (int)(absolute_time_diff_us(t0, get_absolute_time()) / 1000);
    if (ms > 5) g_down_ms += ms;
    return 1;
}

static int put_verified(int try_n, uint8_t reg, uint8_t val) {
    int got = 0;
    for (int i = 0; i < 3; i++) {
        accel_write(reg, val);
        got = accel_read(reg);
        if (got == val) return 1;
        rec(try_n, 'w', reg, val, got);
    }
    return 0;
}

typedef struct { uint8_t reg, val; } regval_t;
#define WAKE_TABLE_N 9

static void wake_table(regval_t *t, int ths) {
    const regval_t cfg[WAKE_TABLE_N] = {
        { 0x1F, 0x00 },                       /* temperature sensor off */
        { 0x23, 0x80 | (3 << 4) },            /* BDU, +/-16 g (128 mg per threshold step), high-res off */
        { 0x21, 0x01 },                       /* high-pass into interrupt 1 only */
        { 0x22, 0x00 },                       /* INT1 pin undriven, so it cannot feed the unpowered chip */
        { 0x24, 0x0A },                       /* latch interrupts 1 and 2 until their source is read */
        { 0x25, 0x42 },                       /* interrupt 1 on INT2, active low */
        { 0x32, (uint8_t)ths },               /* INT1 threshold */
        { 0x33, 0x00 },                       /* INT1 duration */
        { 0x30, 0x2A },                       /* X, Y or Z high */
    };
    for (int i = 0; i < WAKE_TABLE_N; i++) t[i] = cfg[i];
}

/* Read everything back. Returns 0 and records the first miss. */
static int verify_all(int try_n, const regval_t *t) {
    int got = accel_read(0x0F);
    if (got != WHO_AM_I_VAL) { rec(try_n, 'f', 0x0F, WHO_AM_I_VAL, got); return 0; }
    got = accel_read(0x20);
    if (got != 0x4F) { rec(try_n, 'f', 0x20, 0x4F, got); return 0; }
    for (int i = 0; i < WAKE_TABLE_N; i++) {
        got = accel_read(t[i].reg);
        if (got != t[i].val) { rec(try_n, 'f', t[i].reg, t[i].val, got); return 0; }
    }
    return 1;
}

/* Clear the latched interrupt until it stays clear. Returns 0 while the cane is still moving. */
static int clear_motion(int try_n) {
    int src = 0;
    for (int i = 0; i < 8; i++) {
        accel_read(0x26); /* REFERENCE: restarts the high-pass filter */
        wait_ms(30);
        src = accel_read(0x31);
        accel_read(0x35);
        if ((src & 0x40) == 0) {
            wait_ms(80);
            src = accel_read(0x31);
            accel_read(0x35);
            if ((src & 0x40) == 0) return 1;
        }
    }
    rec(try_n, 'a', 0x31, 0x00, src);
    return 0;
}

static int sleep_enter_slow(double wake_g) {
    g_why[0] = 0;
    g_rec_n = 0;
    g_down_ms = 0;
    /* On battery this does not return: INT2 high removes the rail, and motion
     * drives INT2 low again. On USB the diode holds the rail, so we come back. */
    leds_put(0);
    stay_awake_set(1);
    int ths = wake_threshold(wake_g);
    regval_t table[WAKE_TABLE_N];
    wake_table(table, ths);

    absolute_time_t start = get_absolute_time();
    int armed = 0, moving = 0, tries = 0;
    while (!armed && !moving && tries < SLEEP_ARM_TRIES &&
           absolute_time_diff_us(start, get_absolute_time()) < ARM_DEADLINE_MS * 1000) {
        int t = ++tries;
        if (!wait_alive(t)) continue;
        if (!put_verified(t, 0x20, 0x00)) continue; /* power-down */
        wait_ms(50);
        int ok = 1;
        for (int i = 0; i < WAKE_TABLE_N && ok; i++) ok = put_verified(t, table[i].reg, table[i].val);
        if (!ok) continue;
        if (!put_verified(t, 0x20, 0x4F)) continue; /* 50 Hz, low power, X/Y/Z */
        wait_ms(100);
        if (!clear_motion(t)) {
            moving = 1;
            break;
        }
        if (!verify_all(t, table)) continue;
        armed = 1;
    }
    rec_format();
    if (g_sleep_note) g_sleep_note(tries, armed, g_bad);
    pov_log_flush();
    if (!armed) {
        pov_log("POV> PROBLEM: the wake interrupt is not armed; not releasing the rail");
        pov_log_flush();
        accel_run_mode();
        return moving ? -1 : -2;
    }
    pov_log("POV> sleep accel ctrl1=0x%02x ctrl4=0x%02x, armed in %d tries", accel_read(0x20), accel_read(0x23), tries);
    pov_log("POV> releasing stay-awake. On battery the rail drops (INT2 high).");
    pov_log_flush();
    accel_park_bus();
    stay_awake_set(0);
    /* The rail has bulk capacitance, so on battery it can take well over 150 ms
     * to fall below brown-out. Letting go that soon let the cane re-latch itself. */
    wait_ms(RAIL_DROP_MS);
    stay_awake_set(1);
    accel_unpark_bus();
    accel_run_mode();
    pov_log("POV> still powered, so this is USB. Stay-awake is high again.");
    pov_log_flush();
    return -3;
}

/* The wake registers are written with the SPI slowed right down. */
int sleep_enter(double wake_g) {
    accel_spi_slow(1);
    int rc = sleep_enter_slow(wake_g);
    accel_spi_slow(0);
    return rc;
}

void ship_enter(void) {
    /* INT2 high turns the battery rail off. Leave keep-awake released so
     * unplugging USB does not hold the rail on through Q4. */
    leds_put(0);
    stay_awake_set(1);
    accel_ship();
    pov_log("POV> mode off. INT2 stays high, so the battery rail stays off until a computer changes the mode.");
    pov_log_flush();
    accel_park_bus();
    stay_awake_set(0);
    sleep_ms(150);
    pov_log("POV> still powered, so this is USB. Unplug it and the cane stays off.");
    pov_log_flush();
}

#ifdef POV_BENCH
int sleep_bench_ms(int ms) {
    leds_park();
    accel_pins_idle();
    hold_pins();
    pstate_bitset_t ps = pstate_bitset_none();
    mark_sleep_time();
    int rc = low_power_pstate_for_ms((uint32_t)ms, &ps, pstate_resume);
    if (rc) rc = low_power_pstate_for_ms((uint32_t)ms, NULL, pstate_resume);
    return rc;
}
#endif

int sleep_woke(void) {
    /* HAD_SWCORE_PD stays set after the first power-down, including across the
     * USB bootloader, so it cannot be used as "this boot woke". The resume
     * function runs only when this boot really came back from a P-state. */
    return g_woke_from_pstate ? 1 : 0;
}

int sleep_was_instant(void) {
    if (powman_hw->scratch[0] != TAG) return 0;
    uint32_t then = powman_hw->scratch[1];
    uint32_t now = aon_ms();
    powman_hw->scratch[0] = 0;
    return sleep_woke() && now >= then && (now - then) < 300;
}
