#include "leds.h"

#include "usb_app.h"

#include "hardware/gpio.h"
#include "pico/stdlib.h"

/* LED0 is the top, at the accelerometer end. Anode to the GPIO, cathode to ground.
 * High = on. GP19/20/22/24 are the accelerometer SPI bus, so LED19 is GP25. */
static const uint8_t led_gp[20] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 25
};

static uint32_t shown;

void leds_init(void) {
    shown = 0;
    for (int i = 0; i < 20; i++) {
        gpio_init(led_gp[i]);
        gpio_set_dir(led_gp[i], GPIO_OUT);
        gpio_put(led_gp[i], 0);
    }
}

void leds_put(uint32_t mask) {
    uint32_t dif = mask ^ shown;
    for (int i = 0; i < 20; i++) {
        if (dif & (1u << i))
            gpio_put(led_gp[i], (mask & (1u << i)) ? 1 : 0);
    }
    shown = mask & ((1u << 20) - 1u);
}

void leds_fade(const float levels[20]) {
    /* Pairs of these LEDs share a PWM slice, so the fade is stepped in software.
     * The fade takes 16 ms, so keep USB serviced between steps or the host
     * times out during enumeration. */
    for (int step = 0; step < 8; step++) {
        float thr = step * 0.125f;
        uint32_t mask = 0;
        for (int i = 0; i < 20; i++) {
            if (levels[i] > thr) mask |= 1u << i;
        }
        leds_put(mask);
        usb_task();
        sleep_us(2000);
    }
}

void leds_park(void) {
    leds_put(0);
}
