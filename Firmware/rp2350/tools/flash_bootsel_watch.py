#!/usr/bin/env python3
"""Copy pov_wand.uf2 onto every RP2350/RP2354 that shows up in BOOTSEL.

The boot ROM enumerates as USB 2e8a:000f and a volume named RP2350, including
on the RP2354. A board already running the wand (2e8a:0191, CANDYCANE) is ignored.
Each appearance is programmed once; unplug and plug again to program it again.
"""

import glob
import os
import shutil
import subprocess
import sys
import time

_REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
UF2 = os.path.join(_REPO, "Firmware", "rp2350", "build", "pov_wand.uf2")
BY_ID = "/dev/disk/by-id/usb-RPI_RP2350_*-part1"


def boot_devices():
    found = []
    for link in sorted(glob.glob(BY_ID)):
        name = os.path.basename(link)
        # usb-RPI_RP2350_<serial>-0:0-part1
        serial = name[len("usb-RPI_RP2350_") :].split("-", 1)[0]
        dev = os.path.realpath(link)
        if serial and os.path.exists(dev):
            found.append((serial, dev))
    return found


def mountpoint(dev):
    probe = subprocess.run(
        ["findmnt", "-n", "-o", "TARGET", "--source", dev],
        capture_output=True,
        text=True,
    )
    target = probe.stdout.strip().splitlines()
    if target and target[0]:
        return target[0]
    mounted = subprocess.run(
        ["udisksctl", "mount", "-b", dev],
        capture_output=True,
        text=True,
    )
    text = (mounted.stdout or "") + (mounted.stderr or "")
    for line in text.splitlines():
        if " at " in line:
            return line.split(" at ", 1)[1].strip().rstrip(".")
    raise RuntimeError(text.strip() or "mount failed")


def wait_until_gone(dev, seconds):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if not os.path.exists(dev):
            return True
        time.sleep(0.2)
    return not os.path.exists(dev)


def program(serial, dev):
    stamp = time.strftime("%H:%M:%S")
    print(f"{stamp}  found {serial} on {dev}", flush=True)
    target = mountpoint(dev)
    dest = os.path.join(target, "pov_wand.uf2")
    shutil.copyfile(UF2, dest)
    try:
        fd = os.open(dest, os.O_RDONLY)
        os.fsync(fd)
        os.close(fd)
    except OSError:
        pass
    os.sync()
    if wait_until_gone(dev, 8):
        print(f"{stamp}  programmed {serial}", flush=True)
        return True
    print(f"{stamp}  PROBLEM: {serial} stayed in the bootloader", flush=True)
    return False


def main():
    if not os.path.isfile(UF2):
        print(f"missing firmware: {UF2}", flush=True)
        return 1
    print(f"watching for RP2350 bootloader. firmware {UF2}", flush=True)
    done = set()
    count = 0
    while True:
        try:
            present = boot_devices()
        except Exception as exc:
            print(f"PROBLEM: {exc}", flush=True)
            time.sleep(1)
            continue
        here = {serial for serial, _dev in present}
        done -= done - here
        for serial, dev in present:
            if serial in done:
                continue
            done.add(serial)
            try:
                if program(serial, dev):
                    count += 1
                    print(f"total {count}", flush=True)
            except Exception as exc:
                print(f"PROBLEM: {serial}: {exc}", flush=True)
        time.sleep(0.3)


if __name__ == "__main__":
    sys.exit(main())
