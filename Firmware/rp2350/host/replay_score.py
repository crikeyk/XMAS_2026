#!/usr/bin/env python3
"""Score host_replay against the captured swings.

Blur is how many columns a given letter wanders, across every pass of both
directions. Under 1 is sharp. The right-left figure is the gap between the two
directions of the same letter.
"""
import bisect
import csv
import math
import os
import pathlib
import statistics
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[2]
CAPS = REPO / "Firmware/debug/captures"
BIN = HERE / "host_replay"
MESSAGE = HERE.parent / "seed/message.txt"
NCOL = 29


def load(path):
    rows = []
    with open(path) as f:
        f.readline()
        for row in csv.DictReader(f):
            rows.append((int(row["t_ms"]) / 1000.0, int(row["a_mg"]) / 1000.0))
    return rows


def interp(xs, ys, x):
    k = bisect.bisect_right(xs, x)
    if k <= 0:
        return ys[0]
    if k >= len(xs):
        return ys[-1]
    span = xs[k] - xs[k - 1]
    f = (x - xs[k - 1]) / span if span else 0
    return ys[k - 1] + f * (ys[k] - ys[k - 1])


def stroke(rows, ts, t0, t1, forward):
    half = t1 - t0
    i0 = bisect.bisect_left(ts, t0)
    i1 = bisect.bisect_right(ts, t1)
    seg = rows[i0:i1]
    if len(seg) < 8:
        return None
    tt = [t0] + [s[0] for s in seg] + [t1]
    aa = [seg[0][1]] + [s[1] for s in seg] + [seg[-1][1]]
    v = [0.0]
    for k in range(1, len(tt)):
        v.append(v[-1] + 0.5 * (aa[k] + aa[k - 1]) * (tt[k] - tt[k - 1]))
    mean = v[-1] / half
    v = [vv - mean * (tt[k] - t0) for k, vv in enumerate(v)]
    x = [0.0]
    for k in range(1, len(tt)):
        x.append(x[-1] + 0.5 * (v[k] + v[k - 1]) * (tt[k] - tt[k - 1]))
    dist = x[-1]
    if forward and dist <= 1e-9:
        return None
    if not forward and dist >= -1e-9:
        return None
    u = [xx / dist for xx in x]
    return {"t0": t0, "t1": t1, "dir": 1 if forward else -1, "tt": tt, "u": u}


def peaks(rows):
    out = []
    ptrack = 0
    pdir = 0
    pmax = 0.0
    lobe = []
    avg = 0.0
    for now, a in rows:
        arm = max(0.4 * avg, 0.4)
        if ptrack == 0:
            if a > arm and pdir != 1:
                ptrack = 1
            elif a < -arm and pdir != -1:
                ptrack = -1
            if ptrack:
                pmax = a * ptrack
                lobe = [(now, pmax)]
        else:
            v = a * ptrack
            lobe.append((now, v))
            if v > pmax:
                pmax = v
            elif len(lobe) >= 3 and v < pmax * 0.7:
                level = 0.7 * pmax
                weights = [(t, x - level) for t, x in lobe if x > level]
                tc = sum(t * w for t, w in weights) / sum(w for _, w in weights)
                out.append((tc, ptrack))
                pdir = ptrack
                ptrack = 0
                avg = pmax if avg == 0 else avg + 0.5 * (pmax - avg)
    return out


def truths(rows):
    ts = [r[0] for r in rows]
    ev = peaks(rows)
    out = []
    for (t0, s0), (t1, s1) in zip(ev, ev[1:]):
        if s0 == s1 or not (0.05 <= t1 - t0 <= 0.45):
            continue
        s = stroke(rows, ts, t0, t1, s0 > 0)
        if s:
            out.append(s)
    return out


def column_at(changes, t):
    times = [c[0] for c in changes]
    k = bisect.bisect_right(times, t) - 1
    if k < 0:
        return -1
    return changes[k][1]


def true_pos(s, t):
    u = interp(s["tt"], s["u"], t)
    return (-1 + 2 * u) if s["dir"] > 0 else (1 - 2 * u)


def score(rows, changes):
    strokes = truths(rows)
    half = 0.6
    ts_changes = changes
    places = {1: [[] for _ in range(NCOL)], -1: [[] for _ in range(NCOL)]}
    cover = []
    for s in strokes[4:]:
        shown = {}
        t = s["t0"]
        while t < s["t1"]:
            col = column_at(ts_changes, t)
            if col >= 0:
                shown.setdefault(col, []).append(true_pos(s, t))
            t += 0.0005
        cover.append(len(shown) / NCOL)
        for col, vals in shown.items():
            places[s["dir"]][col].append(sum(vals) / len(vals))
    means = []
    for col in range(NCOL):
        vals = places[1][col] + places[-1][col]
        if vals:
            means.append((col, sum(vals) / len(vals)))
    if len(means) < 10:
        return None
    span = abs(means[-1][1] - means[0][1]) / (means[-1][0] - means[0][0])
    if span < 1e-6:
        return None
    blur = []
    gap = []
    within = []
    for col in range(NCOL):
        both = places[1][col] + places[-1][col]
        if len(both) > 3:
            blur.append(statistics.pstdev(both) / span)
        for d in (1, -1):
            if len(places[d][col]) > 2:
                within.append(statistics.pstdev(places[d][col]) / span)
        if len(places[1][col]) > 2 and len(places[-1][col]) > 2:
            gap.append((statistics.mean(places[1][col]) - statistics.mean(places[-1][col])) / span)
    word = half  # position fraction the word should occupy
    width = span * NCOL / 2.0
    return {
        "blur": statistics.mean(blur) if blur else math.nan,
        "within": statistics.mean(within) if within else math.nan,
        "gap": statistics.mean(gap) if gap else math.nan,
        "cover": statistics.mean(cover) if cover else 0,
        "width": width / word if word else 0,
    }


def replay(csv_path, handover, project, shift):
    cmd = [str(BIN), str(MESSAGE), str(csv_path), str(handover), str(project)]
    if shift is not None:
        cmd.append(str(shift))
    out = subprocess.check_output(cmd, text=True)
    changes = []
    for line in out.splitlines():
        if line.startswith("C "):
            _, ts, col = line.split()
            changes.append((float(ts), int(col)))
    return changes


def main():
    handover = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    project = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    shift = float(sys.argv[3]) if len(sys.argv) > 3 else None
    names = {0: "snap", 1: "freeze", 2: "slew"}
    print(names.get(handover, str(handover)), "project", project, "shift", "seed" if shift is None else shift)
    print(f"{'take':>4} {'blur':>6} {'one':>6} {'R-L':>7} {'cover':>7} {'width':>7}")
    acc = []
    for n, i in enumerate(range(1, 20, 2), 1):
        path = CAPS / f"swing_{i:02d}.csv"
        rows = load(path)
        got = score(rows, replay(path, handover, project, shift))
        if not got:
            print(f"{n:4}  no score")
            continue
        acc.append(got)
        print(f"{n:4} {got['blur']:6.1f} {got['within']:6.1f} {got['gap']:+7.1f} {got['cover']*100:6.0f}% {got['width']*100:6.0f}%")
    if acc:
        print(
            f"mean blur {statistics.mean(g['blur'] for g in acc):.1f}  "
            f"within {statistics.mean(g['within'] for g in acc):.1f}  "
            f"|R-L| {statistics.mean(abs(g['gap']) for g in acc):.1f}  "
            f"cover {100*statistics.mean(g['cover'] for g in acc):.0f}%"
        )


if __name__ == "__main__":
    main()
