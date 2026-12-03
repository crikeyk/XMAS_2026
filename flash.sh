#!/bin/bash
# Wait for a candycane in boot mode, flash the built firmware, and leave
# only settings.txt, message.txt and image.bmp on the drive.
# The firmware number is the first line of settings.txt.
set -euo pipefail
cd "$(dirname "$0")"

version=$(tr -d '[:space:]' < Firmware/rp2350/VERSION)
uf2=Firmware/rp2350/build/pov_wand.uf2
[[ -f "$uf2" ]] || uf2=Firmware/rp2350/release/pov_wand.uf2
if [[ ! -f "$uf2" ]]; then
    echo "missing $uf2" >&2
    echo "build the firmware before running this" >&2
    exit 1
fi

echo "Flashing firmware ${version}."
echo "Plug a candycane in. One running firmware 14 or later is kicked into boot mode."
echo "An older one needs BOOTSEL held while plugging in. Unplug it when it says ready."
echo "It keeps waiting for the next one. Ctrl+C stops it."
exec python3 -u Firmware/rp2350/tools/flash_bootsel_watch.py
