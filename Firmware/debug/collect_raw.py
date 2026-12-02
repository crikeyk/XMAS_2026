#!/usr/bin/env python3
"""Read POV> RAW dumps from the wand and write one CSV per swing session."""

import glob
import os
import sys
import termios
import time

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
OUT = os.path.join(os.path.dirname(__file__), "captures")


def save(header, samples, events, words):
    os.makedirs(OUT, exist_ok=True)
    nums = []
    for path in glob.glob(os.path.join(OUT, "swing_[0-9][0-9].csv")):
        base = os.path.basename(path)
        try:
            nums.append(int(base[6:8]))
        except ValueError:
            pass
    n = max(nums) + 1 if nums else 1
    path = os.path.join(OUT, "swing_%02d.csv" % n)
    with open(path, "w") as f:
        f.write("# " + header + "\n")
        f.write("t_ms,x,y,z,a_mg\n")
        for row in samples:
            f.write(",".join(str(v) for v in row) + "\n")
    epath = os.path.join(OUT, "swing_%02d_events.csv" % n)
    with open(epath, "w") as f:
        f.write("t_ms,ev,accept\n")
        for row in events:
            f.write(",".join(str(v) for v in row) + "\n")
    wpath = os.path.join(OUT, "swing_%02d_words.csv" % n)
    with open(wpath, "w") as f:
        f.write("t_on_ms,t_off_ms,plan0_ms,plan1_ms,dir,T_ms,cols,late_ms\n")
        for row in words:
            f.write(",".join(str(v) for v in row) + "\n")
    print("saved capture %d samples=%d events=%d words=%d -> %s" % (
        n, len(samples), len(events), len(words), path), flush=True)
    for row in words:
        print("  word on=%d off=%d plan=%d..%d dir=%d T=%d cols=%d late=%dms" % tuple(row), flush=True)


def groups(nums, size):
    return [nums[i:i + size] for i in range(0, len(nums), size)]


def open_port():
    fd = os.open(PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0
    attrs[2] |= termios.CLOCAL | termios.CREAD
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return fd


def main():
    fd = None
    print("listening on %s" % PORT, flush=True)
    buf = ""
    header = None
    samples = []
    events = []
    words = []
    while True:
        if fd is None:
            try:
                fd = open_port()
                print("port open", flush=True)
            except OSError:
                time.sleep(0.2)
                continue
        try:
            chunk = os.read(fd, 65536)
        except BlockingIOError:
            chunk = b""
        except OSError:
            os.close(fd)
            fd = None
            print("port closed, waiting", flush=True)
            continue
        if chunk == b"" and fd is not None:
            # A disconnected CDC device can report a zero-length read.
            try:
                os.stat(PORT)
            except OSError:
                os.close(fd)
                fd = None
                print("port closed, waiting", flush=True)
                continue
        if chunk:
            buf += chunk.decode("utf-8", "replace")
            while "\n" in buf:
                line, buf = buf.split("\n", 1)
                line = line.strip()
                if line.startswith("POV> RAW v1"):
                    header = line
                    samples = []
                    events = []
                    words = []
                    print(line, flush=True)
                elif line.startswith("D,") and header:
                    nums = [int(p) for p in line[2:].split(",") if p != ""]
                    samples.extend(groups(nums, 5))
                elif line.startswith("E,") and header:
                    nums = [int(p) for p in line[2:].split(",") if p != ""]
                    events.extend(groups(nums, 3))
                elif line.startswith("W,") and header:
                    nums = [int(p) for p in line[2:].split(",") if p != ""]
                    words.extend(groups(nums, 8))
                elif line.startswith("POV> RAW END") and header:
                    save(header, samples, events, words)
                    header = None
                elif line.startswith("POV>"):
                    print(line, flush=True)
        else:
            time.sleep(0.02)


if __name__ == "__main__":
    main()
