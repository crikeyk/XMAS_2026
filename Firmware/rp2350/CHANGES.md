# Firmware versions

The number in `VERSION` is the build. Bump it before building a firmware you want to tell apart from the last one. A cane shows that number in three places:

- the first line of `settings.txt`, `# Firmware N`
- the boot line, `POV> fw 1`
- `flashed.log`, written by `tools/flash_bootsel_watch.py` as `time  serial  fw 1  <uf2 sha256>`

`flashed.log` is local and is not committed. It is the list of which device got which build.

## 9

2026-12-03. `GRAVITY = 1` pulls five times as hard as it did in firmware 8. The ball base is 900 LED/s² per g and the liquid base is 390. The setting still defaults to 1.

## 8

2026-12-03. `settings.txt` has `GRAVITY` beside `BOUNCE`, and `VISCOSITY` for the liquid. Both default to 1, which is the firmware 7 speed. Gravity pulls the ball and the liquid. A higher viscosity pours more slowly.

## 7

2026-12-03. Ball and liquid are both about half as fast again. Ball acceleration is 180 LED/s² per g. Liquid acceleration is 78 LED/s² per g.

## 6

2026-12-03. The ball is one light. The extra light was a motion smear that came on whenever it moved faster than 2.5 lights a second, which is almost always at the new speed. Liquid follows a tilt: a level cane still settles, but a tipped cane keeps the speed it builds instead of clearing it on every time step.

## 5

2026-12-03. The settings file is the only one a person edits. Advanced settings, stretch, and `version.txt` are gone. The firmware number is the first line of `settings.txt`. `SIGN` is now `FLIP_HORIZONTAL` (`yes` or `no`). The ball accelerates at 120 LED/s² per g, so a tilt crosses the candycane in about half a second. The drive keeps `settings.txt`, `message.txt` and `image.bmp`.

## 4

2026-12-03. Bare metal is the firmware from here. Ball and liquid step in real time. A boot deletes every file except settings, advanced, message, image and version. `advanced.txt` starts with the firmware number.

## 3

2026-12-03. Same program as 2. The seed `SIGN` is 1, so the cane follows the forwards swing (`AXIS = -x`). Version 2 shipped `SIGN = -1`, and that drew the word backwards on both CircuitPython and bare metal.

`3CP` is this same program running under CircuitPython. It prints `POV> fw 3CP` and its `version.txt` says `3CP`. It is not a separate bare-metal build.

## 2

2026-12-03. Same program as 1. The seed `SIGN` is -1. Firmware 1 shipped `SIGN = 1`. On the canes, `SIGN = -1` drew the word backwards; version 3 puts `SIGN` back to 1.

`2CP` is this same program running under CircuitPython. It prints `POV> fw 2CP` and its `version.txt` says `2CP`. It is not a separate bare-metal build.

## 1

2026-12-02. Text uses one shared clock (KP 0.32, KW 0.45, KI 0.08). When the clock loses the wave it takes the measured gap as the pace for both directions. A half-swing up to 1.2 s can lock. Tilt is removed at 1.5/s during a swing and at 3/s while the cane is still. Bounce is an energy fraction from 0 to 1, and the seed default is 0.6.
