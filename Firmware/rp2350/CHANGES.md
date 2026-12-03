# Firmware versions

The number in `VERSION` is the build. Bump it before building a firmware you want to tell apart from the last one. A cane shows that number in three places:

- the first line of `settings.txt`, `# Firmware N`
- the boot line, `POV> fw 1`
- `flashed.log`, written by `tools/flash_bootsel_watch.py` as `time  serial  fw 1  <uf2 sha256>`

`flashed.log` is local and is not committed. It is the list of which device got which build.

## 16

2026-12-03. `log.txt` on the drive now records things that went wrong, so a cane that misbehaved on battery can be read afterwards. Each line is `fw N +Ts message`, T being seconds since that boot. It records a restart by the watchdog (stalled loop) or after three failed sleeps, the accelerometer not answering at boot, the accelerometer leaving run mode (the first three per boot), and each refused sleep. It is only written with no PC attached, because a write behind a mounted PC can corrupt the drive, so nothing is recorded while plugged in. It keeps the last 30 lines. A boot no longer deletes `log.txt`. The file is for people only: deleting it or writing junk into it is harmless and the cane makes a new one. Otherwise the same as 15.

## 15

2026-12-03. A cane whose settings had an error (the blinking fault screen) did not enumerate on USB when it was powered up or reset: Windows said "USB device not recognized" and the drive could not be reached to fix the file. The fault loop slept 50 ms between USB services, which is too slow for enumeration. It now sleeps 1 ms. Found on hardware by setting `SLEEP_S = abc` and rebooting. Otherwise the same as 14, which was tested on a USB-powered cane: the run-mode check recovers a knocked CTRL1 within a second, the watchdog resets a stalled loop after about 8 s, three failed sleep arms reboot it, and the bootsel file works, including from fault mode. Sleeping on battery is not tested.

## 14

2026-12-03. A cane that woke and then sat blinking, never swinging and never sleeping, now recovers. Nothing used to check that the accelerometer was still in run mode, so a lost write left it with no samples until the battery was pulled. The main loop now checks once a second while no swing is locked, puts the chip back and logs `accelerometer left run mode`. `accel_run_mode` reads its writes back and retries. A hardware watchdog (8 s) reboots a stalled loop, and three failed sleep arms in a row on battery reboot the cane. USB-powered canes are not rebooted, because the rail never dropping is normal there. Put a file called `bootsel` (or `bootsel.txt`, any content) on the drive and the cane deletes it and enters the USB bootloader after the PC finishes writing, so no button is needed. Do not use 14: a settings error stops it enumerating on USB (fixed in 15).

## 13

2026-12-03. Text and the swing timing. The firmware reads the accelerometer when the chip says a new sample is ready, instead of on a 2.5 ms timer. The chip makes a sample every 2.5 ms, so the timer beat against it and each sample was stamped up to 2.5 ms late by a wandering amount, which blurs the letters. Timing stays on the clock if the ready flag never shows, and the boot log says which. The average delay the old read added is kept, so `SHIFT_MS` should still be right. Text now draws `" ; % & # $ @ < > [ ] | ^ \`, which used to be blank. Curly quotes and long dashes pasted from a word processor become `'`, `"` and `-` instead of three blank cells, and any other character outside plain ASCII draws as one `?`.

## 12

2026-12-03. The cane no longer powers down unless the accelerometer is armed to wake it. Before it drops the battery rail it reads back every wake register, twice, and tries again up to three times. If the chip still has not taken the setting it stays awake and says so in the log. Firmware 11 and earlier only printed the registers, and a log showed the chip in power-down (`ctrl1=0x00`) just before the rail was released, which would leave a cane on battery that nothing could wake. Boot now waits for the accelerometer to answer before it configures it. On USB power with no cells the first configuration was lost, and the boot log said `who=0x00`.

## 11

2026-12-03. The drive is 1 MB and ends where the chip ends. Firmware 10 and earlier built a 3 MB drive on a 2 MB RP2354, and a write past 1 MB wrapped around the end of the flash onto the program and bricked the cane. The flash size is now set once in `CMakeLists.txt`, the linker uses it, and the drive size comes from it. A drive built by an older firmware is rebuilt on first boot, and `settings.txt`, `message.txt` and `image.bmp` are kept.

## 10

2026-12-03. The LED fade for rain, twinkle and burst keeps USB serviced between its 2 ms steps. Firmware 9 blocked for 16 ms per frame, and a cane in one of those modes never enumerated, so the drive did not appear. Ball, liquid and text were not affected.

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
