"""20-LED strip for the XMAS_2026 wand (CircuitPython).

Logical index 0 is the top LED (the accelerometer end) and 19 is the bottom.
Each LED is a GPIO sourcing the anode through 120 ohms, cathode to ground,
so HIGH = on.

  LED0..LED15  GP0..GP15
  LED16..LED18 GP16..GP18
  LED19        GP25

The accelerometer SPI bus (GP19 MOSI, GP20 MISO, GP22 SCK, GP24 CS) is not
shared with these pins.
"""
import board
import digitalio

_OUT = digitalio.Direction.OUTPUT

# LED i -> GPIO. LED0 is the top of the wand.
_LED_GP = tuple(list(range(16)) + [16, 17, 18, 25])


def _out(gp, value):
    d = digitalio.DigitalInOut(getattr(board, "GP%d" % gp))
    d.direction = _OUT
    d.value = value
    return d


class Leds:
    def __init__(self, method="gpio"):
        self.method = method
        self._state = 0
        self._pins = [_out(gp, False) for gp in _LED_GP]  # False = off
        self._cath = self._pins  # old name; polarity is now active high
        self.clear()

    def show(self, mask):
        """Light LEDs from a mask: bit i -> LED i (0 = top, 19 = bottom)."""
        self._state = mask & ((1 << 20) - 1)
        for i in range(20):
            self._pins[i].value = bool(self._state & (1 << i))

    def set(self, i, on=True):
        if on:
            self._state |= (1 << i)
        else:
            self._state &= ~(1 << i)
        self.show(self._state)

    def clear(self):
        self.show(0)
