#include "sleep.h"

#include "accel.h"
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
    accel_wake_config(wake_threshold(wake_g), 0);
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

int sleep_enter(double wake_g) {
    /* On battery this does not return: INT2 high removes the rail, and motion
     * drives INT2 low again. On USB the diode holds the rail, so we come back. */
    leds_put(0);
    stay_awake_set(1);
    int ths = wake_threshold(wake_g);
    int bad = 0;
    int armed = 0;
    /* Releasing the rail with the chip not sensing leaves the cane dead until
     * it is plugged in, so read every wake register back before and after the
     * interrupt is armed. */
    for (int attempt = 0; attempt < 3 && !armed; attempt++) {
        accel_wake_config(ths, 1);
        wait_ms(50);
        if (!accel_wake_ok(ths, 1, &bad)) {
            pov_log("POV> PROBLEM: accelerometer register 0x%02x did not take the wake setting", bad);
            continue;
        }
        if (!wake_arm()) {
            pov_log("POV> PROBLEM: motion interrupt still latched; not releasing the rail");
            pov_log_flush();
            accel_run_mode();
            return -1;
        }
        if (!accel_wake_ok(ths, 1, &bad)) {
            pov_log("POV> PROBLEM: accelerometer register 0x%02x changed while arming", bad);
            continue;
        }
        armed = 1;
    }
    if (!armed) {
        pov_log("POV> PROBLEM: the wake interrupt is not armed; not releasing the rail");
        pov_log_flush();
        accel_run_mode();
        return -2;
    }
    pov_log("POV> sleep accel ctrl1=0x%02x ctrl4=0x%02x", accel_read(0x20), accel_read(0x23));
    pov_log("POV> releasing stay-awake. On battery the rail drops (INT2 high).");
    pov_log_flush();
    accel_park_bus();
    stay_awake_set(0);
    sleep_ms(150);
    stay_awake_set(1);
    accel_unpark_bus();
    accel_run_mode();
    pov_log("POV> still powered, so this is USB. Stay-awake is high again.");
    pov_log_flush();
    return -3;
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
