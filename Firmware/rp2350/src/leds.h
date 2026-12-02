#pragma once
#include <stdint.h>

void leds_init(void);
void leds_put(uint32_t mask);
void leds_fade(const float levels[20]);
/* All LEDs off. Bit 0 is the top LED (accelerometer end). */
void leds_park(void);
