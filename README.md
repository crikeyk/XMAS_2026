# XMAS_2026

Persistence-of-vision candy cane. An RP2354A swings a column of 20 LEDs, timed from an SC7A20 accelerometer. Hold it with the accelerometer end up: that end is LED0, and LED19 is the bottom of the cane.

## What a wand runs

The firmware that ships is the bare-metal program in `Firmware/rp2350/`. Plugged into a computer, the cane shows up as a drive named **CANDYCANE**.

- `message.txt` is the words. One line is large type. Two lines (the seed file is `MERRY` / `XMAS`) are two smaller rows.
- `settings.txt` is the everyday file. `MODE` chooses the show and defaults to `text`. The other shows are `image`, `ball`, `liquid`, `rain`, `twinkle`, `burst`, and `off` (shipping: the accelerometer holds INT2 high, so the microcontroller stays off until the cane is plugged into a computer and the mode is changed). `BOUNCE` is the fraction of bounce energy the ball keeps, from 0 to 1. At 1 it returns to the same height on every bounce. Rain and twinkle run for `PLAY_S` seconds from wake. The other shows sleep after `SLEEP_S` seconds with no motion.
- `advanced.txt` is the tuning. The swing axis is `-x`. The wand learns how long each direction takes and draws each pass at that pace, on one shared clock. `SHIFT_MS` starts at 6. Leave it alone unless the picture is wrong.
- `log.txt` is written by the cane, not by you. It lists restarts and chip problems, one line each, and the swing summaries, but only while no computer is attached, so a cane that misbehaved on battery can be read once it is plugged in. It is safe to delete or edit; the cane starts a new one.
- `image.bmp` is the picture used when settings select image mode. Draw in black and save it as a bitmap with the same name.

On battery the cane powers off after about a second with no motion. A shake turns it back on. USB power holds the rail up, so sleep can only be seen with the cable unplugged. The cane does not try to sleep while a PC has it mounted. Before it drops the rail it checks the accelerometer is answering, writes each wake register and reads it straight back, clears the latched motion interrupt and reads everything once more. A miss is logged to `log.txt` with the try, step, register, wanted and got values, and the cane keeps playing instead of sleeping. The micro asserts keep-awake (GP21) before it reconfigures the accelerometer. INT2 is the gate of the battery switch, not a GPIO.

A later UF2 update does not wipe the drive. The filesystem starts 1 MB into the flash. The first boot on a drive that is not already labeled CANDYCANE reformats it and writes the seed files, which replaces a CircuitPython volume.

## Build and flash

The CMake board is `pico2`. The boot ROM identifies itself as an RP2350 even on the RP2354.

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -G Ninja -DPICO_BOARD=pico2 -S Firmware/rp2350 -B Firmware/rp2350/build
cmake --build Firmware/rp2350/build
```

The build number is `Firmware/rp2350/VERSION`. Bump it before a build you want to tell apart from the last one. What changed in each number is `Firmware/rp2350/CHANGES.md`. A cane prints `POV> fw 1` at boot and keeps the same number in `version.txt` on its drive.

Hold BOOTSEL while plugging the cane in, then copy `Firmware/rp2350/build/pov_wand.uf2` onto the `RP2350` drive. To program a pile of boards, run `Firmware/rp2350/tools/flash_bootsel_watch.py`. It copies that UF2 onto every board that enumerates in the bootloader, then leaves `settings.txt`, `advanced.txt`, `message.txt`, `image.bmp` and `version.txt` on the drive. The first four come from `Firmware/rp2350/seed`. Unplug a board when the watcher says it is ready. The next board can be plugged in while the previous one is still being finished. A cane that is already running is left alone. Each board the watcher finishes is appended to `Firmware/rp2350/flashed.log` as the time, the USB serial, the firmware number, and the UF2 hash. That file stays on this machine.

### Building and flashing on this Windows machine (no button)

Everything needed is already in `tools_local/` (gitignored): ARM GCC, CMake, Ninja, pico-sdk, picotool and a Python 3.12. The system has no Python on `PATH`, and `uv` is the only other option. From Git Bash at the repo root:

```sh
T=$PWD/tools_local
export PATH="$T/python:$T/arm/bin:$T/ninja:$T/cmake/cmake-4.5.1-windows-x86_64/bin:$PATH" PICO_SDK_PATH=$T/sdk/pico-sdk
cmake -G Ninja -DPICO_BOARD=pico2 -Dpicotool_DIR=$T/picotool/picotool -S Firmware/rp2350 -B Firmware/rp2350/build   # first time only
cmake --build Firmware/rp2350/build
```

`tools_local/python/python3.exe` is a copy of `python.exe`, because `CMakeLists.txt` calls `python3`. Bump `Firmware/rp2350/VERSION` first if you want to tell builds apart.

To get a running cane into the bootloader without BOOTSEL, create an empty file called `bootsel` (or `bootsel.txt`) on its CANDYCANE drive, for example `touch /d/bootsel`. Firmware 14 and later notice it once the PC has been quiet for 0.5 s, delete it, and reboot into the USB bootloader. The drive turns into the RP2350 one (`INDEX.HTM`, `INFO_UF2.TXT`) within a few seconds. A cane on firmware 13 or earlier needs BOOTSEL held once. Then flash it:

```sh
tools_local/picotool/picotool/picotool.exe load -v -x Firmware/rp2350/build/pov_wand.uf2
```

`load -v -x` verifies and then reboots into the new firmware, and it leaves the drive files alone. The drive letter is whatever Windows assigns. After boot, `settings.txt` on the drive starts with `# Firmware N`, which confirms the build that is running. `tools/flash_bootsel_watch.py` and `flash.sh` only work on Linux. They also find a running cane on firmware 14 or later and write the `bootsel` file to it themselves, so no button is needed. If a cane stops enumerating (USB not recognised), put it in BOOTSEL by hand and read its drive back with `picotool save -r 0x10100000 0x10110000 out.bin`. The FAT starts there, so a bad file can be patched in place and written back with `picotool load -o <sector address> <4096-byte file>`. `release/pov_wand.uf2` is a committed copy that has to be updated by hand.

## Pins

| Function | Connection |
| --- | --- |
| LED0–LED15 | GP0–GP15, anode through 120 Ω, cathode to ground. High is on. |
| LED16–LED18 | GP16–GP18, same drive. |
| LED19 | GP25. |
| Accelerometer SPI | MOSI GP19, MISO GP20, SCK GP22, CS GP24. Mode 3. `WHO_AM_I` is `0x11`. |
| INT1 | GP23, through 10 kΩ. Monitor only. |
| Keep-awake | GP21. High holds the battery rail on. |
| INT2 | Not a GPIO. High turns the battery rail off. Motion drives it low. |

The accelerometer's VDD and VDDIO are on the battery net, not on the switched 3.3 V rail. With no cells fitted, USB still makes the chip answer: SPI mode 3 holds SCK high, and that pin (plus chip-select, through Q1's body diode and the 10 kΩ pull to the battery) feeds the accelerometer through its clamp diodes. That path exists only while the micro is powered. It is not the sleep current.

## CircuitPython

`Firmware/archive/circuitpython/` is the same program running under CircuitPython, kept so a cane that is still on that image can be put back. `RESTORE.txt` there is the procedure. The bare-metal build above is the firmware this tree ships.

## Other firmware in the tree

`Firmware/code.py`, `Firmware/tests/`, `Firmware/ch572/`, `Firmware/ball_gui.py`, and `Firmware/debug/` are earlier experiments from the shift-register proof of concept (16 LEDs, 74HC595s). They are not the cane.

## Board

`PCB/` is the KiCad project. Production outputs are in `PCB/production/`.

The handmade parts live in the private [kicad-library](https://github.com/crikeyk/kicad-library) repo: the `TLV74311PDBVR` symbol and the `BC-8200 AAA Battery clip` footprint. Clone it next to this project so `PCB/sym-lib-table` and `PCB/fp-lib-table` resolve `${KIPRJMOD}/../../kicad-library`.

The other symbols and footprints are the [JLCPCB KiCad library](https://github.com/CDFER/JLCPCB-Kicad-Library), installed through KiCad's Plugin and Content Manager. Use the 2026.08.08 package. The newer 2026.09.21 package is missing the generated parts.

This tree started from [PoV_display_PoC](https://github.com/crikeyk/PoV_display_PoC) at `458e425`.
