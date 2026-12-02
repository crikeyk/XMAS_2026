#!/usr/bin/env python3
"""Flash pov_wand.uf2 onto every RP2350/RP2354 that shows up in BOOTSEL,
then leave only the four seed files on its drive.

The boot ROM enumerates as USB 2e8a:000f and a volume named RP2350, including
on the RP2354. A board already running the wand (2e8a:0191, CANDYCANE) is ignored.
Each appearance is programmed once; unplug and plug again to program it again.
After the wand reboots, the drive is reduced to settings.txt, advanced.txt,
message.txt, image.bmp and version.txt. The first four are copied from
Firmware/rp2350/seed. version.txt is the number in Firmware/rp2350/VERSION.
Each finished board is appended to Firmware/rp2350/flashed.log.
"""

import glob
import hashlib
import os
import shutil
import subprocess
import sys
import threading
import time

_REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
UF2 = os.path.join(_REPO, "Firmware", "rp2350", "build", "pov_wand.uf2")
SEED = os.path.join(_REPO, "Firmware", "rp2350", "seed")
VERSION_FILE = os.path.join(_REPO, "Firmware", "rp2350", "VERSION")
FLASH_LOG = os.path.join(_REPO, "Firmware", "rp2350", "flashed.log")
KEEP = ("settings.txt", "advanced.txt", "message.txt", "image.bmp", "version.txt")
BY_ID = "/dev/disk/by-id/usb-RPI_RP2350_*-part1"
SEED_DATA = {}
SEED_HASH = {}
_count_lock = threading.Lock()
_count = 0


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
    deadline = time.time() + 8
    last = "mount failed"
    while True:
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
        last = text.strip() or last
        if time.time() >= deadline:
            raise RuntimeError(last)
        time.sleep(0.25)


def wait_until_gone(dev, seconds):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if not os.path.exists(dev):
            return True
        time.sleep(0.05)
    return not os.path.exists(dev)


def wand_dev(serial):
    """Match the USB serial. The filesystem label and lsblk serial stay blank until later."""
    for link in sorted(glob.glob(f"/dev/disk/by-id/usb-*{serial}*")):
        name = os.path.basename(link)
        if "RP2350" in name or name.endswith("-part1"):
            continue
        dev = os.path.realpath(link)
        if os.path.exists(dev):
            return dev
    for serial_path in glob.glob("/sys/bus/usb/devices/*/serial"):
        try:
            with open(serial_path) as fh:
                if fh.read().strip() != serial:
                    continue
        except OSError:
            continue
        usb = os.path.dirname(serial_path)
        blocks = glob.glob(usb + "/*/host*/target*/*/block/*")
        if not blocks:
            continue
        dev = "/dev/" + os.path.basename(blocks[0])
        if os.path.exists(dev):
            return dev
    return None


def wait_for_wand(serial, seconds):
    deadline = time.time() + seconds
    while time.time() < deadline:
        dev = wand_dev(serial)
        if dev:
            return dev
        time.sleep(0.05)
    return None


def firmware_version():
    with open(VERSION_FILE) as fh:
        return fh.read().strip()


def load_seed():
    for name in KEEP:
        if name == "version.txt":
            data = (firmware_version() + "\n").encode()
        else:
            with open(os.path.join(SEED, name), "rb") as fh:
                data = fh.read()
        SEED_DATA[name] = data
        SEED_HASH[name] = hashlib.sha256(data).hexdigest()


def write_file(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644)
    try:
        os.write(fd, data)
        os.fsync(fd)
    finally:
        os.close(fd)


def file_hash(path):
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


def reset_drive(serial):
    """Leave only the four seed files, with the seed contents, on this wand."""
    dev = wait_for_wand(serial, 20)
    if not dev:
        raise RuntimeError("the CANDYCANE drive did not appear")
    target = os.path.realpath(mountpoint(dev))
    if not target.startswith("/run/media/") and not target.startswith("/media/"):
        raise RuntimeError(f"refusing to clean {target}")
    for name in os.listdir(target):
        if name in KEEP:
            continue
        path = os.path.join(target, name)
        if os.path.islink(path) or not os.path.isdir(path):
            os.remove(path)
        else:
            shutil.rmtree(path)
    for name in KEEP:
        write_file(os.path.join(target, name), SEED_DATA[name])
    dirfd = os.open(target, os.O_RDONLY)
    try:
        os.fsync(dirfd)
    finally:
        os.close(dirfd)
    names = sorted(os.listdir(target))
    if names != sorted(KEEP):
        raise RuntimeError(f"drive has {names}")
    for name in KEEP:
        if file_hash(os.path.join(target, name)) != SEED_HASH[name]:
            raise RuntimeError(f"{name} does not match the seed")
    with _count_lock:
        global _count
        _count += 1
        done = _count
    version = firmware_version()
    when = time.strftime("%Y-%m-%d %H:%M:%S")
    with open(FLASH_LOG, "a") as fh:
        fh.write(f"{when}  {serial}  fw {version}  {file_hash(UF2)}\n")
        fh.flush()
    print(f"{time.strftime('%H:%M:%S')}  {serial} fw {version} ready, unplug it  total {done}", flush=True)
    subprocess.Popen(
        ["udisksctl", "unmount", "-b", dev],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )


def program(serial, dev):
    load_seed()
    stamp = time.strftime("%H:%M:%S")
    print(f"{stamp}  found {serial} on {dev}", flush=True)
    target = mountpoint(dev)
    dest = os.path.join(target, "pov_wand.uf2")
    shutil.copyfile(UF2, dest)
    try:
        fd = os.open(dest, os.O_RDONLY)
        os.fsync(fd)
        os.close(fd)
        dirfd = os.open(target, os.O_RDONLY)
        os.fsync(dirfd)
        os.close(dirfd)
    except OSError:
        pass
    if not wait_until_gone(dev, 8):
        print(f"{stamp}  PROBLEM: {serial} stayed in the bootloader", flush=True)
        return False
    print(f"{stamp}  programmed {serial}, writing the four files", flush=True)
    threading.Thread(target=_finish, args=(serial,), daemon=True).start()
    return True


def _finish(serial):
    try:
        reset_drive(serial)
    except Exception as exc:
        print(f"PROBLEM: {serial}: {exc}", flush=True)


def main():
    if not os.path.isfile(UF2):
        print(f"missing firmware: {UF2}", flush=True)
        return 1
    missing = [name for name in KEEP if name != "version.txt" and not os.path.isfile(os.path.join(SEED, name))]
    if missing:
        print(f"missing seed files: {', '.join(missing)}", flush=True)
        return 1
    load_seed()
    print(f"watching for RP2350 bootloader. firmware {UF2}  fw {firmware_version()}", flush=True)
    print("hold BOOTSEL and plug a board in. unplug it when it says ready.", flush=True)
    done = set()
    while True:
        try:
            present = boot_devices()
        except Exception as exc:
            print(f"PROBLEM: {exc}", flush=True)
            time.sleep(0.5)
            continue
        here = {serial for serial, _dev in present}
        done -= done - here
        for serial, dev in present:
            if serial in done:
                continue
            done.add(serial)
            try:
                program(serial, dev)
            except Exception as exc:
                print(f"PROBLEM: {serial}: {exc}", flush=True)
        time.sleep(0.05)


if __name__ == "__main__":
    sys.exit(main())
