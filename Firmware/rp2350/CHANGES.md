# Firmware versions

The number in `VERSION` is the build. Bump it before building a firmware you want to tell apart from the last one. A cane shows that number in three places:

- the first line of `settings.txt`, `# Firmware N`
- the boot line, `POV> fw 1`
- `flashed.log`, written by `tools/flash_bootsel_watch.py` as `time  serial  fw 1  <uf2 sha256>`

`flashed.log` is local and is not committed. It is the list of which device got which build.

## 31

2026-12-03. A longer `log.txt` for a day of use on battery. It keeps the last 59 lines (was 29) and holds 6 KB. Each swing line now ends with `locks=` (how many times the tracker locked) and `gaveup=` (how many locks timed out). The first line after every boot says whether gravity was measured, so a wake in the middle of a swing shows up. Together with the `stall` lines from 27 (the worst gap between loop passes while locked, only if over 12 ms) this is enough to tell a stalled loop from a tracker restart. Otherwise the same as 30.

## 30

2026-12-03. The text scrambled for a moment now and then in the middle of a swing and recovered. Traces of a swung cane (a hand wave, not a steady swing) showed the swing speeds up and slows down by 5 to 10% per half-swing and the two directions are unequal, so the tracker's phase error passed its limit twice in a row and it restarted from the last peak. The tracker now follows speed changes faster: `KP` 0.32 to 0.5, `KW` 0.45 to 0.9, `DIR_ALPHA` 0.4 to 0.8. Replaying three recorded traces through a Python copy of the tracker (which matched the cane's own accept/reject decisions on 209 of 212 events) gave 26 restarts with fw 29's settings, 9 with these, at the same timing error (18 ms rms). Otherwise the same as 29.

## 29

2026-12-03. Text scrambled for the first moments of every swing. A trace of a swung cane showed the tracker locking on the first gap between peaks, which after a pause is mostly the pause: the first lock was 4 to 8 times too slow on most acquisitions, and it drew at the wrong speed for 2 to 4 peaks until it corrected. It now waits for a second gap within 40% of the first before it locks and draws, which costs about one peak (around 100 ms). Otherwise the same as 27.

## 27

2026-12-03. Text that scattered or froze for a moment on battery. A refused sleep (the cane was still moving) no longer wipes the swing tracker, so the text does not have to re-lock. Log lines queued for `log.txt` are no longer written while a swing is locked: the flash write froze the LEDs on one column for a moment. A boot in the middle of a swing (the shake that woke it) used to take the nominal gravity scale and a made-up resting offset; it now uses no offset and measures gravity again once the cane is still. Logging, temporary: after each swing, `log.txt` gets `stall loop=Nms usb=N ev=N spi=N`, the worst gap between passes of the main loop while locked, and how much of it was USB, the log write and the accelerometer read. Only written if the worst gap was over 12 ms. Otherwise the same as 26.

## 26

2026-12-03. Ball and liquid only sleep once they have stopped as well as the cane. After `sleep_s` without cane motion it also waits until the lit LEDs move slower than 0.5 LED/s for `sleep_s`. If they never settle (`bounce` of 1 or more, or a slow drift on a level cane) it sleeps 10 s after the last cane motion (or `sleep_s`, if that is longer). Other modes are unchanged. Otherwise the same as 25.

## 25

2026-12-03. The cane no longer lights every LED during the 2 s rail release. It was meant to load the rail so it collapsed faster, but it showed as a flash before the cane went dark and looked like a bug. The LEDs stay off. If a cane on battery is seen staying on after a good arm (`rail held after release` in `log.txt`), put it back. Otherwise the same as 24.

## 24

2026-12-03. The sleep handler is rewritten against the SC7A20 datasheet. Nothing releases the battery rail until each step has been read back correctly: WHO_AM_I answers (it waits up to 500 ms for a chip that has gone silent), power-down, each wake register written and read straight back, then 50 Hz low-power sensing on, then the latched motion interrupt cleared, then a full readback. A chip fault restarts the sequence (up to 20 tries, 6 s); a motion interrupt that will not clear means the cane is moving, so it gives up and keeps playing. `log.txt` gets the outcome whenever anything missed or the chip was silent: `silent Nms` and one `try/step/register/wanted/got` entry per miss (steps: i chip silent, w write, a motion still latched, f final readback). The first eight per boot are kept. Otherwise the same as 23.

## 23

2026-12-03. Sleep arming retries up to 20 times (was 3), since the accelerometer's silent spells last about a second or more. When it finally verifies after more than one try, `log.txt` gets how many tries it took and the register=value read back on each failed one (`a` marks a failure while arming), written before the rail is released. All LEDs light for the 2 s rail release, so the load is as high as it can be and the rail has the best chance of collapsing. Otherwise the same as 22.

## 22

2026-12-03. The cane does not try to sleep while a PC is attached (USB enumerated and not suspended). The USB rail never drops, so the attempt only blacked the LEDs out and then relit them. Charger-only USB with no host still tries, since the port has no VBUS pin to tell it apart. Otherwise the same as 21.

## 21

2026-12-03. `log.txt` from fw 20 showed CTRL2 (0x21) stuck at 0x0a and CTRL3 (0x22) reading 0x42, with the chip's CTRL1 falling to 0x00 and `accel_run_mode` unable to put it back. Those two values are what firmware writes to 0x24 and 0x25, so register writes may be landing at the wrong address. That also explains a ball that comes back stationary after a refused sleep: 0x0a sets the data high-pass bit and gravity vanishes. The "left run mode" log line now dumps registers 0x1F-0x25 and 0x30-0x33 in hex (11 bytes), and a restore that fails twice reloads the chip from its own memory (CTRL5 BOOT) and tries again. Cause not found yet.

## 20

2026-12-03. The sleep setup runs with the SPI clock at 50 kHz instead of 1 MHz (the normal clock returns when it finishes or refuses). `log.txt` from fw 18 showed CTRL2 reading back as 0x0a and 0x02 instead of 0x01 during the sleep arm, which looks like noise on the bus; the cane was being held, and a slower clock gives it much more margin. Otherwise the same as 19.

## 19

2026-12-03. A cane that had refused a sleep came back with the ball moving at about 1% speed. Suspected cause, not confirmed: the accelerometer's CTRL2 (0x21) was corrupted. The data high-pass bit removes gravity, so the ball barely moves. Nothing checked that register after a refused sleep. Run mode now writes and checks CTRL2, so the once-a-second check repairs it, and the log line shows `c1 c2 c4`. Otherwise the same as 18.

## 18

2026-12-03. `log.txt` from a cane that kept relighting after its sleep timeout showed the real cause is refused sleeps (`wake not armed`, `interrupt latched`), not the rail holding (see 17). Each refused sleep now logs what it saw: the accelerometer register and the value it read back, or the interrupt source. Otherwise the same as 17.

## 17

2026-12-03. Sleep on battery: the cane turned off after the timeout, came straight back on, and then never slept again. The rail was released for only 150 ms, which can be shorter than the rail takes to fall with the LEDs off, so the cane re-latched itself. The release now lasts 2 s. If the rail still holds with no PC attached, `log.txt` gets `rail held after release, no PC` with the accelerometer interrupt source and the motion level (the first three per boot). Not yet tested on battery.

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
