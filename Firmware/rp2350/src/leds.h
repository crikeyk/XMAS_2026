#pragma once
#include <stdint.h>

void leds_init(void);
void leds_put(uint32_t mask);
/* All LEDs off. Bit 0 is the top LED (accelerometer end). */
void leds_park(void);
