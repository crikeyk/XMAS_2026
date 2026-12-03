#include "accel.h"
#include <stdio.h>

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#define PIN_MOSI 19
#define PIN_MISO 20
#define PIN_SCK  22
#define PIN_CS   24
#define PIN_INT1 23
#define PIN_STAY 21

static int s16_count(uint8_t lo, uint8_t hi) {
    int v = (hi << 8) | lo;
    if (v & 0x8000) v -= 65536;
    return v >> 4;
}

static void cs_low(void) { gpio_put(PIN_CS, 0); }
static void cs_high(void) { gpio_put(PIN_CS, 1); }

void accel_write(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { (uint8_t)(reg & 0x3F), val };
    cs_low();
    spi_write_blocking(spi0, buf, 2);
    cs_high();
}

uint8_t accel_read(uint8_t reg) {
    uint8_t cmd = (uint8_t)(0x80 | reg);
    uint8_t val = 0;
    cs_low();
    spi_write_blocking(spi0, &cmd, 1);
    spi_read_blocking(spi0, 0, &val, 1);
    cs_high();
    return val;
}

static void read_raw(uint8_t *buf, int n) {
    uint8_t cmd = (uint8_t)(0x28 | 0xC0);
    cs_low();
    spi_write_blocking(spi0, &cmd, 1);
    spi_read_blocking(spi0, 0, buf, (size_t)n);
    cs_high();
}

int accel_x_counts(void) {
    uint8_t b[2];
    read_raw(b, 2);
    return s16_count(b[0], b[1]);
}

void accel_xyz_counts(int *x, int *y, int *z) {
    uint8_t b[6];
    read_raw(b, 6);
    *x = s16_count(b[0], b[1]);
    *y = s16_count(b[2], b[3]);
    *z = s16_count(b[4], b[5]);
}

int accel_axis_counts(int axis) {
    int x, y, z;
    accel_xyz_counts(&x, &y, &z);
    if (axis == 1) return y;
    if (axis == 2) return z;
    return x;
}

void stay_awake_init(void) {
    gpio_init(PIN_STAY);
    gpio_set_dir(PIN_STAY, GPIO_OUT);
    gpio_put(PIN_STAY, 1);
}

void stay_awake_set(int on) { gpio_put(PIN_STAY, on ? 1 : 0); }

void accel_init(void) {
    spi_init(spi0, 1000 * 1000);
    spi_set_format(spi0, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(PIN_MISO, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
    gpio_init(PIN_CS);
    gpio_set_dir(PIN_CS, GPIO_OUT);
    gpio_put(PIN_CS, 1);
    gpio_init(PIN_INT1);
    gpio_set_dir(PIN_INT1, GPIO_IN);
    gpio_disable_pulls(PIN_INT1);
    /* With no cells fitted the chip is powered through the SPI pins, so it can
     * take a while to answer. Writes before it answers are lost. */
    for (int i = 0; i < 100 && accel_read(0x0F) != 0x11; i++) sleep_ms(2);
    accel_run_mode();
}

int accel_who(void) { return accel_read(0x0F); }

int accel_drdy(void) { return (accel_read(0x27) & 0x08) != 0; }

int accel_run_mode_ok(void) {
    return accel_read(0x20) == 0x77 && accel_read(0x21) == 0x01 && accel_read(0x23) == (0x88 | (3 << 4));
}

int accel_wake_ok(int threshold, int low_power, int *bad_reg) {
    if (threshold < 1) threshold = 1;
    if (threshold > 127) threshold = 127;
    const struct { uint8_t reg, val; } want[] = {
        { 0x0F, 0x11 },
        { 0x20, low_power ? 0x4F : 0x77 },
        { 0x21, 0x01 },
        { 0x22, low_power ? 0x00 : 0x40 },
        { 0x23, low_power ? (0x80 | (3 << 4)) : (0x88 | (3 << 4)) },
        { 0x24, 0x0A },
        { 0x25, 0x42 },
        { 0x30, 0x2A },
        { 0x32, (uint8_t)threshold },
        { 0x33, low_power ? 0 : 1 },
    };
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
        if (accel_read(want[i].reg) != want[i].val) {
            if (bad_reg) *bad_reg = want[i].reg;
            return 0;
        }
    }
    return 1;
}

int accel_int1_high(void) { return gpio_get(PIN_INT1) ? 1 : 0; }

void accel_pins_idle(void) {
    /* gpio_init() makes a pin an input first. On CS that is a low chip-select
     * while MOSI and SCK are also moving, which writes garbage into the
     * accelerometer and kills the wake interrupt. Leave the SPI pins alone. */
    gpio_put(PIN_CS, 1);
    gpio_set_dir(PIN_CS, GPIO_OUT);
}

void accel_dump(char *out) {
    static const uint8_t regs[] = {0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x30, 0x31, 0x32, 0x33};
    for (unsigned i = 0; i < sizeof regs; i++) {
        sprintf(out, "%02x", accel_read(regs[i]));
        out += 2;
    }
}

int accel_run_mode(void) {
    for (int i = 0; i < 3; i++) {
        accel_write(0x20, 0x77);
        accel_write(0x21, 0x01); /* a stray write can set the data high-pass, which removes gravity */
        accel_write(0x23, 0x88 | (3 << 4));
        if (accel_run_mode_ok()) return 1;
        sleep_ms(2);
        if (i == 1) {
            /* Writes are not taking. Reload the chip from its own memory and start clean. */
            accel_write(0x24, 0x80);
            sleep_ms(10);
            accel_write(0x24, 0x00);
        }
    }
    return 0;
}

void accel_wake_config(int threshold, int low_power) {
    if (threshold < 1) threshold = 1;
    if (threshold > 127) threshold = 127;
    accel_write(0x21, 0x01);                 /* high-pass into the interrupt comparator */
    accel_write(0x24, 0x0A);                 /* latch INT1 and INT2 until the source is read */
    accel_write(0x32, (uint8_t)threshold);
    accel_write(0x33, low_power ? 0 : 1);
    accel_write(0x30, 0x2A);                 /* X or Y or Z high */
    /* INT1 idles high when active-low. Through R11 that feeds the unpowered chip. */
    accel_write(0x22, low_power ? 0x00 : 0x40);
    accel_write(0x25, 0x42);                 /* IA1 on INT2, active low */
    if (!low_power) return;
    accel_write(0x1F, 0x00);                 /* temperature off */
    accel_write(0x20, 0x00);                 /* power down so the new rate actually sticks */
    sleep_ms(50);
    accel_write(0x23, 0x80 | (3 << 4));      /* BDU, +/-16 g, high-res off */
    accel_write(0x21, 0x01);
    accel_write(0x32, (uint8_t)threshold);
    accel_write(0x20, 0x4F);                 /* 50 Hz, low-power, X/Y/Z */
}

void accel_ship(void) {
    accel_write(0x20, 0x00);                 /* sensing off; the pin drivers stay powered from the battery */
    sleep_ms(50);
    accel_write(0x30, 0x00);                 /* no interrupt conditions */
    accel_write(0x22, 0x00);
    accel_read(0x31);
    accel_read(0x35);
    accel_write(0x25, 0x02);                 /* active low, nothing routed: idle INT2 is high */
}

void accel_spi_slow(int slow) { spi_set_baudrate(spi0, slow ? 50 * 1000 : 1000 * 1000); }

void accel_park_bus(void) {
    gpio_put(PIN_CS, 1);
    gpio_set_dir(PIN_CS, GPIO_OUT);
    gpio_set_function(PIN_CS, GPIO_FUNC_SIO);
    gpio_put(PIN_SCK, 1);
    gpio_set_dir(PIN_SCK, GPIO_OUT);
    gpio_set_function(PIN_SCK, GPIO_FUNC_SIO);
    gpio_put(PIN_MOSI, 0);
    gpio_set_dir(PIN_MOSI, GPIO_OUT);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SIO);
    gpio_put(PIN_CS, 1);
}

void accel_unpark_bus(void) {
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(PIN_MISO, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_CS, GPIO_FUNC_SIO);
    gpio_set_dir(PIN_CS, GPIO_OUT);
    gpio_put(PIN_CS, 1);
}
