# Firmware versions

The number in `VERSION` is the build. Bump it before building a firmware you want to tell apart from the last one. A cane shows that number in three places:

- `version.txt` on the CANDYCANE drive
- the boot line, `POV> fw 1`
- `flashed.log`, written by `tools/flash_bootsel_watch.py` as `time  serial  fw 1  <uf2 sha256>`

`flashed.log` is local and is not committed. It is the list of which device got which build.

## 3

2026-12-03. Same program as 2. The seed `SIGN` is 1, so the cane follows the forwards swing (`AXIS = -x`). Version 2 shipped `SIGN = -1`, and that drew the word backwards on both CircuitPython and bare metal.

`3CP` is this same program running under CircuitPython. It prints `POV> fw 3CP` and its `version.txt` says `3CP`. It is not a separate bare-metal build.

## 2

2026-12-03. Same program as 1. The seed `SIGN` is -1. Firmware 1 shipped `SIGN = 1`. On the canes, `SIGN = -1` drew the word backwards; version 3 puts `SIGN` back to 1.

`2CP` is this same program running under CircuitPython. It prints `POV> fw 2CP` and its `version.txt` says `2CP`. It is not a separate bare-metal build.

## 1

2026-12-02. Text uses one shared clock (KP 0.32, KW 0.45, KI 0.08). When the clock loses the wave it takes the measured gap as the pace for both directions. A half-swing up to 1.2 s can lock. Tilt is removed at 1.5/s during a swing and at 3/s while the cane is still. Bounce is an energy fraction from 0 to 1, and the seed default is 0.6.
