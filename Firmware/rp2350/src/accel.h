#pragma once
#include <stdint.h>

void stay_awake_init(void);
void stay_awake_set(int on);

void accel_init(void);
int accel_who(void);
/* A new X/Y/Z sample is waiting. Reading the axes clears it. */
int accel_drdy(void);
void accel_write(uint8_t reg, uint8_t val);
uint8_t accel_read(uint8_t reg);
int accel_x_counts(void);
void accel_xyz_counts(int *x, int *y, int *z);
/* axis 0/1/2 = x/y/z, raw counts, no sign applied. */
int accel_axis_counts(int axis);
/* Hold CS high. Do not gpio_init the SPI pins: that glitches CS. */
void accel_pins_idle(void);
/* Freeze SCK and MOSI with CS high so a dying rail cannot clock a new mode in. */
void accel_park_bus(void);
/* Drop the SPI clock to 50 kHz for the wake setup, or put it back to 1 MHz. */
void accel_spi_slow(int slow);
void accel_unpark_bus(void);
/* 400 Hz high-res, the mode used while the wand is drawing. Reads it back and
 * writes again up to 3 times. 0 means the chip never took it. */
int accel_run_mode(void);
/* Motion interrupt on INT2, active low. low_power also drops to 50 Hz and leaves INT1 undriven. */
void accel_wake_config(int threshold, int low_power);
/* Read back what accel_run_mode and accel_wake_config wrote. 0 means the chip
 * did not take it, so it could be asleep with no wake. bad_reg names the first miss. */
int accel_run_mode_ok(void);
/* Registers 0x1F-0x25 and 0x30-0x33 as hex, for the log. out needs 24 bytes. */
void accel_dump(char *out);
int accel_wake_ok(int threshold, int low_power, int *bad_reg);
/* Sensing off, INT2 held at its idle high so the battery rail stays off. */
void accel_ship(void);
int accel_int1_high(void);
