#!/usr/bin/env python3
"""Flash pov_wand.uf2 onto every RP2350/RP2354 that shows up in BOOTSEL,
then leave only the seed files on its drive.

The boot ROM enumerates as USB 2e8a:000f and a volume named RP2350, including
on the RP2354. A board already running the wand (2e8a:0191, CANDYCANE) gets an
empty file called bootsel written to its drive, which firmware 14 and later
answer by rebooting into the bootloader. Older firmware ignores the file and
needs BOOTSEL held. A board this script just programmed is not kicked again.
Each appearance is programmed once; unplug and plug again to program it again.
After the candycane reboots, the drive is reduced to settings.txt,
message.txt and image.bmp, copied from Firmware/rp2350/seed. The firmware
number is the first line of settings.txt, taken from Firmware/rp2350/VERSION.
Each finished board is appended to Firmware/rp2350/flashed.log.
"""

import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys
import threading
import time

_REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
UF2 = os.path.join(_REPO, "Firmware", "rp2350", "build", "pov_wand.uf2")
if not os.path.exists(UF2):
    UF2 = os.path.join(_REPO, "Firmware", "rp2350", "release", "pov_wand.uf2")
SEED = os.path.join(_REPO, "Firmware", "rp2350", "seed")
VERSION_FILE = os.path.join(_REPO, "Firmware", "rp2350", "VERSION")
FLASH_LOG = os.path.join(_REPO, "Firmware", "rp2350", "flashed.log")
KEEP = ("settings.txt", "message.txt", "image.bmp")
BY_ID = "/dev/disk/by-id/usb-RPI_RP2350_*-part1"
WAND_VID_PID = ("2e8a", "0191")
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


def found_mount(dev):
    probe = subprocess.run(
        ["findmnt", "-n", "-o", "TARGET", "--source", dev],
        capture_output=True,
        text=True,
    )
    lines = [line.strip() for line in probe.stdout.splitlines() if line.strip()]
    return lines[0] if lines else None


def mount_path_from_udisks(text):
    """udisks quotes the path with backticks when the volume was already mounted."""
    match = re.search(r" at [`'\"]*(/[^`'\"\n]+)", text)
    if not match:
        return None
    return match.group(1).rstrip(".")


def filesystem_ready(dev):
    probe = subprocess.run(
        ["lsblk", "-dn", "-o", "FSTYPE", dev],
        capture_output=True,
        text=True,
    )
    return probe.stdout.strip() == "vfat"


def mountpoint(dev):
    """Mount dev and return its mount directory.

    The candycane disk node appears before udisks knows it has a filesystem.
    Asking for a mount in that gap either blocks with no output or fails at once.
    Wait until the kernel can see the FAT volume, then ask once and trust findmnt
    afterwards, including when the mount call itself times out.
    """
    deadline = time.time() + 30
    last = "the drive did not mount"
    announced = False
    while time.time() < deadline:
        target = found_mount(dev)
        if target:
            return target
        if not filesystem_ready(dev):
            time.sleep(0.25)
            continue
        if not announced:
            print(f"{time.strftime('%H:%M:%S')}  mounting {dev}", flush=True)
            announced = True
            subprocess.run(
                ["udevadm", "settle", "--timeout=5"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            target = found_mount(dev)
            if target:
                return target
        try:
            mounted = subprocess.run(
                ["udisksctl", "mount", "-b", dev],
                capture_output=True,
                text=True,
                timeout=15,
            )
        except subprocess.TimeoutExpired:
            last = "udisksctl mount timed out"
        else:
            text = (mounted.stdout or "") + (mounted.stderr or "")
            target = mount_path_from_udisks(text)
            if target and os.path.isdir(target):
                return target
            target = found_mount(dev)
            if target:
                return target
            last = " ".join(text.split()) or last
        time.sleep(1)
    target = found_mount(dev)
    if target:
        return target
    raise RuntimeError(last)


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


def stamp_settings(data, version):
    """Put `# Firmware N` on the first line. The rest of the file is kept."""
    text = data.decode("utf-8")
    nl = "\r\n" if "\r\n" in text else "\n"
    want = "# Firmware " + version
    lines = text.splitlines()
    out = []
    seen = False
    for line in lines:
        if line.startswith("# Firmware ") or line == "# Firmware":
            if not seen:
                out.append(want)
                seen = True
            continue
        out.append(line)
    if not seen:
        out.insert(0, want)
    body = nl.join(out)
    if text.endswith(("\n", "\r\n")):
        body += nl
    return body.encode("utf-8")


def load_seed():
    version = firmware_version()
    for name in KEEP:
        with open(os.path.join(SEED, name), "rb") as fh:
            data = fh.read()
        if name == "settings.txt":
            data = stamp_settings(data, version)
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
    """Leave only the seed files, with the seed contents, on this candycane."""
    print(f"{time.strftime('%H:%M:%S')}  {serial} waiting for the drive", flush=True)
    dev = wait_for_wand(serial, 30)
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


def running_wands():
    """USB serials of candycanes that are running firmware, not in the bootloader."""
    found = set()
    for base in glob.glob("/sys/bus/usb/devices/*"):
        try:
            with open(os.path.join(base, "idVendor")) as fh:
                vid = fh.read().strip()
            with open(os.path.join(base, "idProduct")) as fh:
                pid = fh.read().strip()
            if (vid, pid) != WAND_VID_PID:
                continue
            with open(os.path.join(base, "serial")) as fh:
                found.add(fh.read().strip())
        except OSError:
            continue
    return found


def kick(serial):
    """Drop a file called bootsel on a running cane. Firmware 14 and later reboot
    into the bootloader once the write settles, so no button is needed."""
    try:
        print(f"{time.strftime('%H:%M:%S')}  {serial} is running, asking it to enter the bootloader", flush=True)
        dev = wait_for_wand(serial, 10)
        if not dev:
            raise RuntimeError("the CANDYCANE drive did not appear")
        target = os.path.realpath(mountpoint(dev))
        if not target.startswith("/run/media/") and not target.startswith("/media/"):
            raise RuntimeError(f"refusing to write to {target}")
        write_file(os.path.join(target, "bootsel"), b"")
        dirfd = os.open(target, os.O_RDONLY)
        try:
            os.fsync(dirfd)
        finally:
            os.close(dirfd)
        print(f"{time.strftime('%H:%M:%S')}  {serial} bootsel written. Firmware 13 and older ignore it: hold BOOTSEL for those.", flush=True)
    except Exception as exc:
        print(f"PROBLEM: {serial}: could not kick it: {exc}", flush=True)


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
    print(f"{stamp}  programmed {serial}, writing the files", flush=True)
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
    missing = [name for name in KEEP if not os.path.isfile(os.path.join(SEED, name))]
    if missing:
        print(f"missing seed files: {', '.join(missing)}", flush=True)
        return 1
    load_seed()
    print(f"watching for RP2350 bootloader. firmware {UF2}  fw {firmware_version()}", flush=True)
    print("plug a board in. one running firmware 14 or later is kicked into the bootloader; otherwise hold BOOTSEL. unplug it when it says ready.", flush=True)
    done = set()
    kicked = set()
    last_seen = {}  # serial -> time, for boards this run already kicked or programmed
    while True:
        try:
            present = boot_devices()
            running = running_wands()
        except Exception as exc:
            print(f"PROBLEM: {exc}", flush=True)
            time.sleep(0.5)
            continue
        here = {serial for serial, _dev in present}
        done -= done - here
        now = time.time()
        # A board is forgotten only after it has been gone a few seconds, because it
        # drops off USB for a moment on every reboot between the two modes.
        for serial in here | running:
            last_seen[serial] = now
        for serial in [s for s, t in last_seen.items() if now - t > 5]:
            del last_seen[serial]
            kicked.discard(serial)
        for serial in running - kicked - here:
            kicked.add(serial)
            threading.Thread(target=kick, args=(serial,), daemon=True).start()
        for serial, dev in present:
            if serial in done:
                continue
            done.add(serial)
            kicked.add(serial)  # the cane it becomes after programming must be left alone
            try:
                program(serial, dev)
            except Exception as exc:
                print(f"PROBLEM: {serial}: {exc}", flush=True)
        time.sleep(0.05)


if __name__ == "__main__":
    sys.exit(main())
