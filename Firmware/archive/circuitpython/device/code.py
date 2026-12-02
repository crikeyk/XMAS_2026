# PoV wand - code.py   (v9: XMAS_2026 board. 20 LEDs, LED0 = top. Battery sleep cuts the rail.)
# Most people never need to open this file. To change what the wand shows, edit:
#     message.txt   (the words)      settings.txt   (options)      image.bmp   (a picture)
#
# First hardware act is STAY_AWAKE. On battery, INT2 low is the only thing holding
# the rail up until this pin is driven, and clearing the accelerometer latch before
# that drops the power.
import board, digitalio, busio
stay = digitalio.DigitalInOut(board.GP21)   # STAY_AWAKE: high turns Q4 on and holds INT2 low
stay.direction = digitalio.Direction.OUTPUT
stay.value = True

import time, math, struct, gc, random, array
import microcontroller
INT1_PIN = microcontroller.pin.GPIO23    # SC7A20 INT1 (monitor only; INT2 is the power gate, not a GPIO)
from leds import Leds
from accel import Accel

FW = "3CP"          # CircuitPython image of bare-metal firmware 3
N_LED = 20
LED_MASK = (1 << N_LED) - 1
TOP_HALF = (1 << (N_LED // 2)) - 1          # LEDs 0..9, the top half
BOT_HALF = LED_MASK ^ TOP_HALF              # LEDs 10..19, the bottom half

leds = Leds()
acc = Accel()

RANGE_G = 16            # accelerometer range: 2, 4, 8 or 16 (g)
acc._write(0x20, 0x77)  # accel rate 400 Hz. If x stays at 0, delete this line.
acc._write(0x23, 0x88 | ({2: 0, 4: 1, 8: 2, 16: 3}[RANGE_G] << 4))   # block update, high-res, range

# ---------------- options that are NOT in settings.txt (change here if you need to) ----------------
THRESH = 0.4        # g, minimum peak for a swing to count (auto-rises to ~half your real peaks)
KP = 0.32           # phase correction per turn
KW = 0.45           # how fast the pace follows the measured time between turns
KI = 0.08           # extra speed correction from the phase error
E_MAX = 1.2         # radians; events further off than this are ignored
OUT_MAX = 2         # this many odd events in a row = believe the sensor and re-sync
HOLD = 2.5          # half-swings to keep drawing with no valid event before giving up
STOP_S = 1.0        # seconds of no swinging before the run report prints
BIAS_RATE = 1.5     # /s; remove slow gravity/tilt drift without following a brisk swing
DIR_ALPHA = 0.4     # learn each direction; tracking still uses one shared clock
PEAK_DROP = 0.7     # a peak is "over" once the signal falls to 70% of it
MIN_HALF = 0.04     # seconds; fastest half-swing that can set the pace
MAX_HALF = 1.2      # slowest half-swing. A relaxed wave is often past the old 0.6 s cap.
READ_S = 0.0025     # read the accelerometer every 2.5 ms (it updates at 400 Hz)
PITCH_TEXT = 0.055  # width of one text column, as a fraction of the half-swing
PITCH_IMG = 0.075   # width of one picture column

# ---------------- sleep / wake (v9, battery rail) ----------------
# Q3 (PMOS) connects the battery to the micro when its gate (the INT2 net) is low.
# At rest INT2 is driven high, so the rail is off. Motion drives INT2 low and the
# micro boots. Q4, gated by STAY_AWAKE (GP21, active high), pulls that same net low
# so the rail stays up while we clear or reprogram the accelerometer.
# USB feeds the rail through D17, so dropping STAY_AWAKE on USB does not power off.
# INT2 itself is not wired to a GPIO. While the micro is on, INT1 (GP23) shows the
# same interrupt. It is turned off before the rail drops, because an idle active-low
# INT1 sits high and would feed the unpowered chip through R11.
MOTION_G = 0.25     # g, de-biased swing axis beyond this counts as "motion" while awake
SLEEP_RETRY_S = 30.0   # USB holds the rail: don't hammer the sleep attempt

# ---------------- settings.txt (defaults; the file overrides them) ----------------
MODE = "text"       # text | image | ball | liquid | rain | twinkle | burst | off
STRETCH = 1.0       # make everything wider (>1) or narrower (<1)
LIT = "dark"        # image: which pixels light up: dark | light
PASSES = "both"     # both | right | left
FLIP_VERTICAL = False
SIGN = 1            # extra left/right flip, 1 or -1, on top of AXIS
AXIS = "-x"         # swing axis: +x -x +y -y +z -z. See settings.txt.
SHIFT_MS = 6.0      # timing nudge, milliseconds. Positive = draw later in the swing
CALIBRATE = False   # True = three bars, top half one way and bottom half the other
ANCHOR = "peaks"    # auto | zero | peaks   (which swing event keeps time)
WIDTH = 60          # percent of the full swing the display uses (the ends are squashed)
SHAPE = 1.0         # 0 = sine, fast through the middle. 1 = constant speed while the word is drawn
DEBUG = False       # True = print a run report after you stop swinging
EDGE_FLASH = 0.0    # 0 = off. 0.04 = flash every LED at each extreme
SLEEP_S = 1.0       # seconds of no motion before text, image, ball and liquid sleep
PLAY_S = 30.0       # rain and twinkle run this long from wake, then sleep
BOUNCE = 0.6        # ball only. energy kept on a bounce: 0 sticks, 1 returns to the same height
SLEEP_MODE = "light"   # kept so old settings files still load; this board always cuts the rail
WAKE_G = 0.25       # g, how hard a nudge wakes it (steps of 0.128 g at +/-16 g, so 0.13, 0.26, 0.38 ...)
INT_TEST = False    # ignored: INT2 is the power gate, not a pin we can probe from here
ORIENT_LOG = False  # temporary: print x y z and light whichever axis is moving

warnings = 0
fault = None

def fail(msg):
    """A bad file. The main loop flashes every LED until it is fixed."""
    global fault, warnings
    warnings += 1
    if fault is None:
        fault = msg
        print("POV> FAULT: " + msg)

def yes(v):
    return v.strip().lower() in ("yes", "y", "true", "on", "1")

def load_settings():
    global MODE, STRETCH, LIT, PASSES, FLIP_VERTICAL, SIGN, AXIS, SHIFT_MS
    global CALIBRATE, ANCHOR, SHAPE, DEBUG, EDGE_FLASH, WIDTH
    global SLEEP_S, SLEEP_MODE, WAKE_G, INT_TEST, ORIENT_LOG, BOUNCE
    def take(path):
        global MODE, STRETCH, LIT, PASSES, FLIP_VERTICAL, SIGN, AXIS, SHIFT_MS
        global CALIBRATE, ANCHOR, SHAPE, DEBUG, EDGE_FLASH, WIDTH
        global SLEEP_S, PLAY_S, SLEEP_MODE, WAKE_G, INT_TEST, ORIENT_LOG, BOUNCE
        name = path[1:]
        try:
            with open(path) as f:
                lines = f.read().split("\n")
        except OSError:
            fail(name + " is missing")
            return
        except Exception as e:
            fail("%s could not be read (%s). Save it as plain text." % (name, e))
            return
        for n, ln in enumerate(lines):
            ln = ln.replace("﻿", "").split("#", 1)[0].strip()
            if not ln:
                continue
            if "=" not in ln:
                fail("%s line %d has no '='" % (name, n + 1))
                return
            k, v = ln.split("=", 1)
            k = k.strip().upper().replace(" ", "_")
            v = v.strip()
            lv = v.lower()
            try:
                if k == "MODE":
                    if lv not in ("text", "image", "ball", "liquid", "rain", "twinkle", "burst", "off"):
                        raise ValueError("use text, image, ball, liquid, rain, twinkle, burst or off")
                    MODE = lv
                elif k == "STRETCH":
                    STRETCH = max(0.2, min(4.0, float(v)))
                elif k == "LIT":
                    if lv not in ("dark", "light"):
                        raise ValueError("use dark or light")
                    LIT = lv
                elif k == "PASSES":
                    if lv not in ("both", "right", "left"):
                        raise ValueError("use both, right or left")
                    PASSES = lv
                elif k == "FLIP_VERTICAL":
                    FLIP_VERTICAL = yes(v)
                elif k == "SIGN":
                    SIGN = -1 if float(v) < 0 else 1
                elif k == "AXIS":
                    if lv not in ("+x", "-x", "+y", "-y", "+z", "-z", "x", "y", "z"):
                        raise ValueError("use +x, -x, +y, -y, +z or -z")
                    AXIS = lv if lv[0] in "+-" else ("+" + lv)
                elif k == "SHIFT_MS":
                    SHIFT_MS = float(v)
                elif k == "CALIBRATE":
                    CALIBRATE = yes(v)
                elif k == "ANCHOR":
                    if lv not in ("auto", "zero", "peaks"):
                        raise ValueError("use auto, zero or peaks")
                    ANCHOR = lv
                elif k == "SHAPE":
                    SHAPE = -1.0 if lv == "auto" else max(0.0, min(1.0, float(v)))
                elif k == "WIDTH":
                    WIDTH = max(20.0, min(95.0, float(v.replace("%", ""))))
                elif k == "DEBUG":
                    DEBUG = yes(v)
                elif k == "EDGE_FLASH":
                    EDGE_FLASH = max(0.0, min(0.2, float(v)))
                elif k == "SLEEP_S":
                    SLEEP_S = max(0.2, float(v))
                elif k == "PLAY_S":
                    PLAY_S = max(1.0, float(v))
                elif k == "BOUNCE":
                    BOUNCE = max(0.0, min(1.0, float(v)))
                elif k == "SLEEP_MODE":
                    if lv not in ("light", "deep", "soft"):
                        raise ValueError("use light, deep or soft")
                    SLEEP_MODE = lv
                elif k == "WAKE_G":
                    WAKE_G = max(0.1, min(8.0, float(v)))
                elif k == "INT_TEST":
                    INT_TEST = yes(v)
                elif k == "ORIENT_LOG":
                    ORIENT_LOG = yes(v)
                else:
                    raise ValueError("unknown setting '%s'" % k)
            except ValueError as e:
                fail("%s line %d: %s" % (name, n + 1, e))
                return
    take("/settings.txt")
    take("/advanced.txt")

load_settings()
SWING = MODE in ("text", "image")
TRACE = DEBUG
PASS_DIR = 1 if PASSES == "right" else (-1 if PASSES == "left" else 0)
AXIS_SIGN = -1 if AXIS[0] == "-" else 1
AXIS_NAME = AXIS[-1]

# ---------------- font: 5x7, bit0 = top row ----------------
FONT = {
 " ":(0,0,0,0,0),"!":(0,0,0x5F,0,0),"-":(8,8,8,8,8),".":(0,0x60,0x60,0,0),
 "?":(0x02,0x01,0x51,0x09,0x06),",":(0,0x50,0x30,0,0),":":(0,0x36,0x36,0,0),
 "'":(0,0x05,0x03,0,0),"(":(0,0x1C,0x22,0x41,0),")":(0,0x41,0x22,0x1C,0),
 "+":(8,8,0x3E,8,8),"/":(0x20,0x10,8,4,2),"=":(0x14,0x14,0x14,0x14,0x14),
 "*":(0x14,8,0x3E,8,0x14),"_":(0x40,0x40,0x40,0x40,0x40),
 "~":(0x0C,0x1E,0x3C,0x1E,0x0C),
 "A":(0x7E,0x11,0x11,0x11,0x7E),"B":(0x7F,0x49,0x49,0x49,0x36),"C":(0x3E,0x41,0x41,0x41,0x22),
 "D":(0x7F,0x41,0x41,0x22,0x1C),"E":(0x7F,0x49,0x49,0x49,0x41),"F":(0x7F,0x09,0x09,0x09,0x01),
 "G":(0x3E,0x41,0x49,0x49,0x7A),"H":(0x7F,0x08,0x08,0x08,0x7F),"I":(0x00,0x41,0x7F,0x41,0x00),
 "J":(0x20,0x40,0x41,0x3F,0x01),"K":(0x7F,0x08,0x14,0x22,0x41),"L":(0x7F,0x40,0x40,0x40,0x40),
 "M":(0x7F,0x02,0x0C,0x02,0x7F),"N":(0x7F,0x04,0x08,0x10,0x7F),"O":(0x3E,0x41,0x41,0x41,0x3E),
 "P":(0x7F,0x09,0x09,0x09,0x06),"Q":(0x3E,0x41,0x51,0x21,0x5E),"R":(0x7F,0x09,0x19,0x29,0x46),
 "S":(0x46,0x49,0x49,0x49,0x31),"T":(0x01,0x01,0x7F,0x01,0x01),"U":(0x3F,0x40,0x40,0x40,0x3F),
 "V":(0x1F,0x20,0x40,0x20,0x1F),"W":(0x3F,0x40,0x38,0x40,0x3F),"X":(0x63,0x14,0x08,0x14,0x63),
 "Y":(0x07,0x08,0x70,0x08,0x07),"Z":(0x61,0x51,0x49,0x45,0x43),
 "0":(0x3E,0x51,0x49,0x45,0x3E),"1":(0x00,0x42,0x7F,0x40,0x00),"2":(0x42,0x61,0x51,0x49,0x46),
 "3":(0x21,0x41,0x45,0x4B,0x31),"4":(0x18,0x14,0x12,0x7F,0x10),"5":(0x27,0x45,0x45,0x45,0x39),
 "6":(0x3C,0x4A,0x49,0x49,0x30),"7":(0x01,0x71,0x09,0x05,0x03),"8":(0x36,0x49,0x49,0x49,0x36),
 "9":(0x06,0x49,0x49,0x29,0x1E),
}

def rev_bits(m, n=N_LED):
    r = 0
    for i in range(n):
        if (m >> i) & 1:
            r |= 1 << (n - 1 - i)
    return r

def line_columns(txt):                   # one line of text -> list of 7-bit font columns
    cols = []
    for ch in txt.upper():
        for b in FONT.get(ch, FONT[" "]):
            cols.append(b)
        cols.append(0)                   # gap between letters
    if cols:
        cols.pop()
    return cols

def build_text_frame(raw):
    raw = raw.replace("﻿", "").replace("\r", "")
    lines = [ln.strip() for ln in raw.split("\n")]
    lines = [ln for ln in lines if ln]
    if len(lines) > 2:
        print("POV> message.txt has %d lines; only the first 2 are shown" % len(lines))
    lines = lines[:2]
    if not lines:
        fail("message.txt is empty")
        lines = [" "]
    cl = [line_columns(ln) for ln in lines]
    width = max(len(c) for c in cl)
    masks = [0] * width
    for li, c in enumerate(cl):
        off = (width - len(c)) // 2      # centre shorter lines
        for i, b in enumerate(c):
            m = 0
            for r in range(7):
                if (b >> r) & 1:
                    if len(cl) == 1:     # one line: each font row is 2 LEDs, centred on the 20
                        m |= 3 << (3 + 2 * r)
                    elif li == 0:        # two lines: top line uses LEDs 0..6 (LED0 is the top)
                        m |= 1 << r
                    else:                # bottom line uses LEDs 13..19
                        m |= 1 << (13 + r)
            masks[off + i] |= m
    return masks, PITCH_TEXT

def load_bmp(path):
    with open(path, "rb") as f:
        hdr = f.read(54)
        if len(hdr) < 54 or hdr[0:2] != b"BM":
            raise ValueError("not a .bmp file")
        data_off = struct.unpack_from("<I", hdr, 10)[0]
        dib = struct.unpack_from("<I", hdr, 14)[0]
        w, h = struct.unpack_from("<ii", hdr, 18)
        bpp = struct.unpack_from("<H", hdr, 28)[0]
        comp = struct.unpack_from("<I", hdr, 30)[0]
        ncol = struct.unpack_from("<I", hdr, 46)[0]
        if comp not in (0, 3) or bpp not in (1, 4, 8, 24, 32):
            raise ValueError("unsupported bmp type (save as Monochrome or 24-bit Bitmap)")
        top_down = h < 0
        h = abs(h)
        if w < 1 or h < 1:
            raise ValueError("empty picture")
        pal = []
        if bpp <= 8:
            n = ncol if ncol else (1 << bpp)
            f.seek(14 + dib)
            praw = f.read(4 * n)
            for i in range(n):
                b_, g_, r_ = praw[4 * i], praw[4 * i + 1], praw[4 * i + 2]
                pal.append((r_ * 30 + g_ * 59 + b_ * 11) // 100)
        row_bytes = ((w * bpp + 31) // 32) * 4
        # sample the picture down/up to one row per LED (keeping its shape)
        out_h = N_LED
        out_w = max(1, (w * out_h + h // 2) // h) if h != out_h else w
        if out_w > 256:
            out_w = 256
        src_x = [min(w - 1, int((c + 0.5) * w / out_w)) for c in range(out_w)]
        cols = [0] * out_w
        for r in range(out_h):
            sy = min(h - 1, int((r + 0.5) * h / out_h))
            fy = sy if top_down else (h - 1 - sy)
            f.seek(data_off + fy * row_bytes)
            row = f.read(row_bytes)
            if len(row) < row_bytes:
                raise ValueError("picture data is cut short")
            for c in range(out_w):
                x = src_x[c]
                if bpp == 1:
                    lum = pal[(row[x >> 3] >> (7 - (x & 7))) & 1] if pal else (255 if (row[x >> 3] >> (7 - (x & 7))) & 1 else 0)
                elif bpp == 4:
                    v = row[x >> 1]
                    lum = pal[(v >> 4) if (x & 1) == 0 else (v & 15)]
                elif bpp == 8:
                    lum = pal[row[x]]
                else:
                    o = x * (bpp >> 3)
                    lum = (row[o + 2] * 30 + row[o + 1] * 59 + row[o] * 11) // 100
                on = (lum < 128) if LIT == "dark" else (lum >= 128)
                if on:
                    cols[c] |= 1 << r              # row 0 is the top LED (0)
        return cols

def build_frames():
    frames = []
    names = []
    if MODE == "text":
        try:
            with open("/message.txt") as f:
                raw = f.read()
        except OSError:
            fail("message.txt is missing")
            raw = " "
        except Exception as e:
            fail("message.txt could not be read (%s). Save it as plain text." % e)
            raw = " "
        masks, pitch = build_text_frame(raw)
        frames.append((masks, pitch))
        names.append("text")
    elif MODE == "image":
        try:
            masks = load_bmp("/image.bmp")
            frames.append((masks, PITCH_IMG))
            names.append("image")
        except Exception as e:
            fail("image.bmp: %s" % e)
            frames.append(([0], PITCH_IMG))
            names.append("image")
    else:
        frames.append(([0], PITCH_TEXT))
        names.append(MODE)
    out = []
    for masks, pitch in frames:
        if FLIP_VERTICAL:
            masks = [rev_bits(m) for m in masks]
        n = len(masks)
        half = n * pitch * STRETCH / 2
        if half > WIDTH / 100.0:
            half = WIDTH / 100.0
        out.append((masks, n, half))
    return out, names

FRAMES, FRAME_NAMES = build_frames()
cur_frame = 0
COLS, N, HALF = FRAMES[0]
print("POV> showing: %s  (%s)" % (", ".join(FRAME_NAMES), ", ".join("%d columns" % fr[1] for fr in FRAMES)))

PI = math.pi
TWO_PI = 2 * math.pi
EDGE_POS = math.cos(PI * EDGE_FLASH)
TARGET = {1: PI / 2, -1: 3 * PI / 2, 2: 0.0, -2: PI}

def wrap(e):                         # wrap an angle into -pi..pi
    while e > PI:
        e -= TWO_PI
    while e < -PI:
        e += TWO_PI
    return e

shape_eff = SHAPE if SHAPE >= 0.0 else 0.0

def swing_pos(ph):                   # -1 = left extreme, +1 = right extreme
    p = -math.cos(ph)
    if shape_eff > 0.02:
        u = ph % TWO_PI
        if u > PI:
            u = TWO_PI - u
        p = (1.0 - shape_eff) * p + shape_eff * (2.0 * u / PI - 1.0)
    return p

# ---------------- fast LED + accel access (uses the lib objects, without their overhead) ----------------
led_pins = leds._pins               # LED i, HIGH = on. bit 0 = top = LED0
shown = 0

def put(mask):                       # only touch the pins that change
    global shown
    dif = mask ^ shown
    i = 0
    while dif:
        if dif & 1:
            led_pins[i].value = bool((mask >> i) & 1)
        dif >>= 1
        i += 1
    shown = mask

def _show_fade(levels):
    """Duty-cycle each LED. Hardware PWM slices are shared by pairs of these pins."""
    global shown
    t_end = time.monotonic() + 0.016
    step = 0
    while time.monotonic() < t_end:
        thr = step * 0.125
        i = 0
        while i < N_LED:
            led_pins[i].value = levels[i] > thr
            i += 1
        step += 1
        if step == 8:
            step = 0
    shown = -1

_spi = acc._spi
_cs = acc._cs
_cmd = bytes([0x28 | 0xC0])          # read OUT_X_L.. with auto-increment
_buf = bytearray(2)
_buf6 = bytearray(6)
G = 0.001                            # g per count; measured from gravity at startup

def _s16(lo, hi):
    v = (hi << 8) | lo
    if v & 0x8000:
        v -= 65536
    return v >> 4                    # 12-bit count

def read_xyz_counts():
    _cs.value = False
    _spi.write(_cmd)
    _spi.readinto(_buf6)
    _cs.value = True
    return _s16(_buf6[0], _buf6[1]), _s16(_buf6[2], _buf6[3]), _s16(_buf6[4], _buf6[5])

def read_x():                        # swing-axis acceleration in g, AXIS sign applied
    c = read_xyz_counts()
    v = c[0] if AXIS_NAME == "x" else (c[1] if AXIS_NAME == "y" else c[2])
    return v * AXIS_SIGN * G

# ---------------- sleep / wake (v9) ----------------
_buf1 = bytearray(1)
WAKE_THS = max(1, min(127, int(WAKE_G * 1000.0 / (8 * RANGE_G) + 0.5)))   # INT1_THS LSB = 8 mg * RANGE_G
WAKE_G_ACTUAL = WAKE_THS * 8 * RANGE_G / 1000.0
last_wake_why = ""

def read_reg(reg):
    _cs.value = False
    _spi.write(bytes([0x80 | reg]))
    _spi.readinto(_buf1)
    _cs.value = True
    return _buf1[0]

def ship_off():
    """Hold INT2 at its idle high so the battery rail stays off.

    INT2 low is what turns the rail on. With no motion interrupt routed, the
    pin stays high and a shake cannot boot the cane. USB power still does.
    """
    put(0)
    stay.value = True
    acc._write(0x20, 0x00)   # accelerometer power-down
    time.sleep(0.05)
    acc._write(0x30, 0x00)   # no interrupt conditions
    acc._write(0x22, 0x00)   # INT1 pin off
    read_reg(0x31)
    read_reg(0x35)
    acc._write(0x25, 0x02)   # active low, nothing routed: idle INT2 is high
    time.sleep(0.02)
    print("POV> mode off. INT2 stays high, so the battery rail stays off until a computer changes the mode.")
    stay.value = False       # Q4 off. Leave it off: high would hold INT2 low and keep the micro on.
    time.sleep(0.15)
    print("POV> still powered, so this is USB. Unplug it and the cane stays off.")

def setup_wake_int(low_power=False):
    """Motion interrupt on INT2, active low, latched.

    Idle (no motion) drives INT2 high, which turns the battery rail off once
    STAY_AWAKE is released. Motion drives INT2 low and holds it there until
    INT1_SOURCE is read, which is what keeps the rail up through boot.
    INT1 is not driven while the rail is off. It is push-pull and shares the
    active-low polarity, so an idle interrupt sits high, and through R11 (10k)
    that high feeds GP23 of the unpowered micro and holds the rail up.
    """
    acc._write(0x21, 0x01)       # CTRL_REG2: high-pass into the INT1 comparator only
    acc._write(0x24, 0x0A)       # CTRL_REG5: latch INT1 and INT2 until the source is read
    acc._write(0x32, WAKE_THS)   # INT1_THS
    acc._write(0x33, 0 if low_power else 1)
    acc._write(0x30, 0x2A)       # INT1_CFG: OR of X-high, Y-high, Z-high
    acc._write(0x22, 0x00 if low_power else 0x40)  # INT1 pin only while we are powered
    acc._write(0x25, 0x42)       # CTRL_REG6: route IA1 to INT2, active low (last, pin goes live configured)
    if low_power:
        # Datasheet low-power current (10 µA at 100 Hz, down to 2 µA at 1 Hz) only applies
        # with high-res off, and this part keeps the old rate unless it is powered down first.
        acc._write(0x1F, 0x00)   # temperature sensor off
        acc._write(0x20, 0x00)   # power down
        time.sleep(0.05)
        acc._write(0x23, 0x80 | ({2: 0, 4: 1, 8: 2, 16: 3}[RANGE_G] << 4))  # BDU, no high-res
        acc._write(0x21, 0x01)   # high-pass again, in case power-down cleared it
        acc._write(0x32, WAKE_THS)
        acc._write(0x20, 0x4F)   # 50 Hz, low-power, X/Y/Z. Interrupt still runs. A few µA above the 10 Hz sleep.

def int_source_idle():
    """True when the motion interrupt is not latched. Reading the source clears it."""
    src = read_reg(0x31)         # INT1_SOURCE
    read_reg(0x35)               # INT2_SOURCE, in case that latch is the one holding the pin
    return (src & 0x40) == 0

def arm_wake():
    """Re-seed the high-pass filter and clear the latch. True when the interrupt is idle."""
    for _ in range(8):
        read_reg(0x26)           # REFERENCE: resets the filter to the current reading
        time.sleep(0.03)
        if int_source_idle():
            time.sleep(0.08)     # the pin blips again about 50 ms after a clear
            if int_source_idle():
                return True
    return False

def park_spi():
    """Freeze the bus before the rail drops.

    Chip-select is gated by the rail. If it falls while the clock still moves,
    the dying micro writes a new mode into the accelerometer and the 50 Hz
    low-power setting is gone by the time the current is measured.
    """
    acc._cs.value = True
    try:
        acc._spi.unlock()
    except Exception:
        pass
    acc._spi.deinit()
    sck = digitalio.DigitalInOut(board.GP22)
    sck.direction = digitalio.Direction.OUTPUT
    sck.value = True             # SPI mode 3 idles the clock high
    mosi = digitalio.DigitalInOut(board.GP19)
    mosi.direction = digitalio.Direction.OUTPUT
    mosi.value = False
    return sck, mosi

def unpark_spi(held):
    global _spi
    for p in held:
        p.deinit()
    acc._spi = busio.SPI(board.GP22, MOSI=board.GP19, MISO=board.GP20)
    while not acc._spi.try_lock():
        pass
    acc._spi.configure(baudrate=1_000_000, polarity=1, phase=1)
    _spi = acc._spi          # read_xyz_counts keeps its own reference

def sleep_now():
    """Release the rail. On battery this does not return: INT2 high removes power.

    On USB the diode holds the rail, so we take STAY_AWAKE back and report that.
    STAY_AWAKE is high around every accelerometer write except the final release.
    """
    global last_wake_why
    put(0)
    stay.value = True
    setup_wake_int(low_power=True)
    time.sleep(0.05)
    if not arm_wake():
        stay.value = True
        print("POV> PROBLEM: motion interrupt still latched; not releasing the rail")
        setup_wake_int(low_power=False)
        acc._write(0x20, 0x77)
        acc._write(0x23, 0x88 | ({2: 0, 4: 1, 8: 2, 16: 3}[RANGE_G] << 4))
        return False
    c1, c4 = read_reg(0x20), read_reg(0x23)
    print("POV> sleep accel ctrl1=0x%02x ctrl4=0x%02x (50 Hz low-power is 0x4f, high-res off)" % (c1, c4))
    print("POV> releasing stay-awake. On battery the rail drops (INT2 high). Wake = motion, INT2 low, threshold %.3f g"
          % WAKE_G_ACTUAL)
    held = park_spi()
    stay.value = False           # Q4 off. INT2 high turns Q3 off. USB keeps us running.
    time.sleep(0.15)
    stay.value = True            # still here, so USB is holding the rail. Grab it before any more SPI.
    unpark_spi(held)
    last_wake_why = "USB held the rail"
    setup_wake_int(low_power=False)
    acc._write(0x20, 0x77)
    acc._write(0x23, 0x88 | ({2: 0, 4: 1, 8: 2, 16: 3}[RANGE_G] << 4))
    print("POV> still powered, so this is USB. Stay-awake is high again. Battery sleep was not tested.")
    return False

# ---------------- run statistics (printed as a report when you stop swinging) ----------------
Ts = []; peaks = []; errs = []
n_locks = n_loops = n_cols = n_skips = 0
n_out = n_reacq = n_odd = n_to = n_g1 = n_g2 = 0
first_lock_ms = None
t_locked = max_gap = xmax = pk = avg_pk = 0.0
sess_t0 = 0.0
TR_N = 600
tr_t = [0] * TR_N
tr_x = [0] * TR_N
tr_i = tr_n = 0
ev_log = []

def reset_stats():
    global Ts, peaks, errs, n_locks, n_loops, n_cols, n_skips
    global n_out, n_reacq, n_odd, n_to, n_g1, n_g2
    global first_lock_ms, t_locked, max_gap, xmax, pk, avg_pk, tr_i, tr_n, ev_log
    tr_i = tr_n = 0
    ev_log = []
    Ts = []; peaks = []; errs = []
    n_locks = n_loops = n_cols = n_skips = 0
    n_out = n_reacq = n_odd = n_to = n_g1 = n_g2 = 0
    first_lock_ms = None
    t_locked = max_gap = xmax = pk = avg_pk = 0.0

def report(now, bias):
    n = len(Ts)
    print("POV> fw " + FW)
    print("POV> ===== run report v8: copy everything from here =====")
    print("POV> show=%s cols=%d ANCHOR=%s SHAPE=%.1f(now %.2f) SIGN=%d SHIFT=%.1fms CAL=%d PASSES=%s STRETCH=%.2f WIDTH=%d%% RANGE=%dg %.2fmg/count KP=%.2f KW=%.2f KI=%.2f"
          % (",".join(FRAME_NAMES), N, ANCHOR, SHAPE, shape_eff, SIGN, SHIFT_MS, CALIBRATE, PASSES, STRETCH, WIDTH, RANGE_G, G * 1000, KP, KW, KI))
    if ANCHOR == "auto":
        print("POV> swing sharpness (crest) = %.2f -> using %s" % (crest_avg, "PEAKS" if peaky else "ZERO CROSSINGS"))
    print("POV> uptime=%.0fs (clock resolution ~%.2f ms)  bias=%+.3f g  max|x|=%.2f g%s"
          % (now, now / 4194.3, bias, xmax, "  ** CLIPPING **" if xmax > 0.95 * 2047 * G else ""))
    if n:
        mean = sum(Ts) / n
        sd = math.sqrt(sum((t - mean) ** 2 for t in Ts) / n)
        col_ms = 2 * HALF / N * mean / PI
        print("POV> swing events=%d  tracked half-swing=%.1f ms (about %.1f Hz)  min=%.1f max=%.1f sd=%.1f ms"
              % (n, mean, 500.0 / mean, min(Ts), max(Ts), sd))
        print("POV> one column lasts ~%.2f ms at the swing centre" % col_ms)
        if errs:
            rms = math.sqrt(sum(e * e for e in errs) / len(errs))
            print("POV> timing surprise per event: rms=%.1f ms = about %.1f columns (this is the blur limit)"
                  % (rms, rms / col_ms))
    if peaks:
        print("POV> swing peak |a|: mean=%.2f g  min=%.2f g  arm level now=%.2f g"
              % (sum(peaks) / len(peaks), min(peaks), max(THRESH, 0.5 * avg_pk)))
    if first_lock_ms is not None:
        print("POV> locked after %.0f ms (first event -> display on)" % first_lock_ms)
    print("POV> locks=%d  re-acquired=%d  gave up (holdover)=%d | ignored: outliers=%d too-close=%d"
          % (n_locks, n_reacq, n_to, n_out, n_odd))
    if n_loops and t_locked > 0:
        print("POV> loop: %.0f loops/s, avg %.2f ms, worst gap %.1f ms, gaps >1ms=%d >2ms=%d (of %d)"
              % (n_loops / t_locked, 1000 * t_locked / n_loops, max_gap * 1000, n_g1, n_g2, n_loops))
    tot = n_cols + n_skips
    if tot:
        print("POV> columns shown=%d skipped=%d (%.0f%% missed)" % (n_cols, n_skips, 100.0 * n_skips / tot))
    if TRACE and tr_n:
        cnt_ = tr_n if tr_n < TR_N else TR_N
        st_ = 0 if tr_n < TR_N else tr_i
        print("POV> trace samples as t_ms:x_milli_g (time = ms on the board clock), %d samples" % cnt_)
        line = "POV> S"
        for k in range(cnt_):
            j = (st_ + k) % TR_N
            line += " %d:%d" % (tr_t[j], tr_x[j])
            if k % 14 == 13:
                print(line)
                line = "POV> S"
        if len(line) > 6:
            print(line)
        print("POV> events as t_ms:code(+1/-1 centre right/left, +2/-2 left/right extreme):used(1/0)")
        print("POV> C " + " ".join("%d:%d:%d" % ev for ev in ev_log))
    print("POV> ===== end of report =====")

def save_log(now):
    """One line per swing, written only after the picture has stopped. Nothing is printed here."""
    n = len(Ts)
    if n < 2:
        return
    mean = sum(Ts) / n
    sd = math.sqrt(sum((t - mean) ** 2 for t in Ts) / n)
    rms = math.sqrt(sum(e * e for e in errs) / len(errs)) if errs else 0.0
    pk_mean = (sum(peaks) / len(peaks)) if peaks else 0.0
    tot = n_cols + n_skips
    skip = (100.0 * n_skips / tot) if tot else 0.0
    line = "t=%.0fs half=%.0fms sd=%.0f pace=%.2fHz surprise=%.1fms peak=%.1fg skip=%.0f%% out=%d reacq=%d" % (
        now, mean, sd, 500.0 / mean, rms, pk_mean, skip, n_out, n_reacq)
    try:
        old = ""
        try:
            with open("/log.txt") as f:
                old = f.read()
        except OSError:
            old = ""
        lines = [ln for ln in old.split("\n") if ln]
        lines.append(line)
        if len(lines) > 30:
            lines = lines[-30:]
        with open("/log.txt", "w") as f:
            f.write("\n".join(lines) + "\n")
    except OSError:
        pass

# ---------------- bring-up: talk to the accelerometer, then straight into the words ----------------
def bringup():
    who = read_reg(0x0F)
    cx, cy, cz = read_xyz_counts()
    print("POV> stay-awake high (GP21). accel who=0x%02x %s  counts x=%+d y=%+d z=%+d"
          % (who, "OK" if who in (0x11, 0x33) else "PROBLEM", cx, cy, cz))

bringup()

# ---------------- startup: a short gravity sample sets the scale and the resting swing axis ----------------
NOMINAL = {2: 1.0, 4: 2.0, 8: 4.0, 16: 8.0}[RANGE_G] * 0.001     # high-res mg/count; +/-16 g is 8 (datasheet, measured ~7.7)
t0 = time.monotonic()
sx = sy = sz = 0
sxx = syy = szz = 0
cnt = 0
while time.monotonic() - t0 < 0.04:
    cx, cy, cz = read_xyz_counts()
    sx += cx; sy += cy; sz += cz
    sxx += cx * cx; syy += cy * cy; szz += cz * cz
    cnt += 1
if cnt == 0:
    cnt = 1
mx = sx / cnt; my = sy / cnt; mz = sz / cnt
norm = math.sqrt(mx * mx + my * my + mz * mz)
jitter = math.sqrt(max(0.0, sxx / cnt - mx * mx) + max(0.0, syy / cnt - my * my) + max(0.0, szz / cnt - mz * mz))
G = NOMINAL
scale_note = "nominal"
if norm > 5 and jitter < 0.05 * norm:
    g_meas = 1.0 / norm
    if 0.0003 < g_meas < 0.05:                    # gravity is 1 g, so this is the real scale
        G = g_meas
        scale_note = "measured from gravity"
    else:
        scale_note = "NOMINAL (gravity reading %.0f counts looked wrong)" % norm
elif norm > 5:
    scale_note = "NOMINAL (the board was moving at startup - keep it still after saving)"
rest_counts = mx if AXIS_NAME == "x" else (my if AXIS_NAME == "y" else mz)
bias = SIGN * AXIS_SIGN * rest_counts * G
print("POV> fw %s. axis %s  range +/-%d g, %.2f mg/count (%s). resting swing %+.3f g."
      % (FW, AXIS, RANGE_G, G * 1000, scale_note, bias))
print("POV> gravity counts x=%+.0f y=%+.0f z=%+.0f. Wave it briskly, left and right."
      % (mx, my, mz))
print("POV> mode %s" % MODE)
if MODE == "off":
    print("POV> mode off")
elif not ORIENT_LOG:
    setup_wake_int()
    print("POV> sleep ON: text, image, ball and liquid sleep after %.1f s still. Burst sleeps when the firework ends. Rain and twinkle run %.0f s. On battery, stay-awake drops and INT2 high cuts power; motion drives INT2 low (%.3f g). USB keeps the rail up."
          % (SLEEP_S, PLAY_S, WAKE_G_ACTUAL))

def orient_log():
    """Stream raw x, y, z in g. Top LEDs follow X, middle Y, bottom Z."""
    print("ORIENT> logging raw g. Hold LED0 up, tip the top right, then left, then wave.")
    t0 = time.monotonic()
    mn = [99.0, 99.0, 99.0]
    mxv = [-99.0, -99.0, -99.0]
    ring = []
    best = []
    best_span = 0.0
    next_print = t0
    next_file = t0
    while True:
        cx, cy, cz = read_xyz_counts()
        g = (cx * G, cy * G, cz * G)
        now = time.monotonic()
        for i in range(3):
            if g[i] < mn[i]:
                mn[i] = g[i]
            if g[i] > mxv[i]:
                mxv[i] = g[i]
        ring.append((int((now - t0) * 1000), g[0], g[1], g[2]))
        if len(ring) > 80:
            ring.pop(0)
        span = max(mxv[i] - mn[i] for i in range(3))
        if len(ring) > 10 and span > best_span + 0.05:
            best_span = span
            best = ring[-40:]
        dev = (abs(g[0]), abs(g[1]), abs(g[2]))
        dom = 0
        if dev[1] > dev[dom]:
            dom = 1
        if dev[2] > dev[dom]:
            dom = 2
        level = int(dev[dom] / 0.2)
        if level > 6:
            level = 6
        mask = 0
        start = (0, 7, 14)[dom]
        for k in range(level):
            mask |= 1 << (start + k)
        put(mask)
        if now >= next_print:
            next_print = now + 0.05
            print("O %d %+.3f %+.3f %+.3f" % (int((now - t0) * 1000), g[0], g[1], g[2]))
        if now >= next_file:
            next_file = now + 1.0
            try:
                with open("/orient.txt", "w") as f:
                    f.write("span x %+.2f..%+.2f y %+.2f..%+.2f z %+.2f..%+.2f\n" % (
                        mn[0], mxv[0], mn[1], mxv[1], mn[2], mxv[2]))
                    f.write("now %+.3f %+.3f %+.3f\n" % g)
                    f.write("best\n")
                    for row in (best or ring[-20:]):
                        f.write("%d %+.3f %+.3f %+.3f\n" % row)
            except OSError:
                pass
        time.sleep(0.02)

if ORIENT_LOG:
    orient_log()

t_ref = time.monotonic()

# The "oscillator": phase phi (radians) advances at w rad/s.
#   phase 0 = left extreme, pi/2 = centre moving right, pi = right extreme, 3pi/2 = centre moving left.
# Each swing event nudges phi and w a little (a PI loop) instead of replacing them.
armed = 0            # +1 after a strong +x peak, -1 after a strong -x peak
d = 0                # code of the last accepted event
locked = False
sess_active = False
phi = 0.0
w = PI / 0.15        # rad/s (half-swing of 150 ms to start)
half_dir = [0.15, 0.15]  # measured [leftward, rightward] stroke durations
t_phi = 0.0          # time at which phi was last valid
t_c = 0.0            # time of the last accepted event
out_run = 0          # consecutive outliers
prev_a = 0.0
prev_t = t_rd = prev_now = time.monotonic()
prev_locked = False
last_col = -1
last_mask = -1
raw_on = False
raw_q = []
raw_pre = []
last_motion = time.monotonic()   # last real movement; text and the tilt shows use this
awake_since = last_motion         # rain and twinkle sleep from this, not from motion
sleep_fail_t = -1000.0           # last time a sleep attempt failed or woke instantly
# peak detector state
ptrack = 0; pdir = 0; pmax = 0.0; pt = 0.0; pprev_v = 0.0; pprev_t = 0.0
pnext_v = None; pnext_t = 0.0
acc_a2 = 0.0; acc_n = 0; crest_avg = 0.0; peaky = False
t_last = 0.0; ev_last = 0
# The picture uses a frozen copy of the oscillator for a whole pass. The live
# phi/w keep tracking, and that newer pace is picked up on the next pass.
draw_phi = 0.0
draw_w = w
draw_t = 0.0
pass_frozen = False
pass_dir = 0

def _raw_start(now):
    global raw_on, raw_q
    raw_on = True
    raw_q = list(raw_pre)
    raw_pre.clear()
    print("POV> RAW v1 t0=%d lock=3 unlock=4" % int((now - t_ref) * 1000))


def _raw_flush():
    global raw_q
    if not raw_q:
        return
    print("D," + ",".join("%d,%d,%d,%d,%d" % row for row in raw_q))
    raw_q = []


def _raw_sample(now, x_mg, a_mg):
    item = (int((now - t_ref) * 1000), x_mg, 0, 0, a_mg)
    if raw_on:
        raw_q.append(item)
        if len(raw_q) >= 8:
            _raw_flush()
    else:
        raw_pre.append(item)
        if len(raw_pre) > 80:
            del raw_pre[0]


def _raw_event(now, ev, accept):
    if not raw_on:
        return
    _raw_flush()
    print("E,%d,%d,%d" % (int((now - t_ref) * 1000), ev, 1 if accept else 0))


def _raw_end():
    global raw_on, raw_q
    if not raw_on:
        return
    _raw_flush()
    print("POV> RAW END")
    raw_on = False
    raw_q = []
    raw_pre.clear()


def handle_event(tc, ev):
    """A swing event happened at time tc. ev: +1/-1 = centre moving right/left, +2/-2 = left/right extreme."""
    global sess_active, sess_t0, locked, phi, w, t_phi, t_c, d, out_run, avg_pk, pk, first_lock_ms
    global n_out, n_reacq, n_odd, n_locks, t_last, ev_last
    if not sess_active:
        sess_active = True
        reset_stats()
        sess_t0 = tc
        if DEBUG and not raw_on:
            _raw_start(tc)
    target = TARGET[ev]
    accept = True
    # Events alternate, so the time since the previous one (accepted or not) is exactly half a swing.
    half = tc - t_last
    wm = 0.0
    fin = -1
    hnew = 0.0
    if ev_last != 0 and ev != ev_last and MIN_HALF <= half <= MAX_HALF:
        wm = PI / half
        fin = 0 if ev == 2 else 1
        hnew = half_dir[fin] + DIR_ALPHA * (half - half_dir[fin])
    t_last = tc
    ev_last = ev
    if locked:
        ph = phi + w * (tc - t_phi)          # where the oscillator thought we were
        e0 = wrap(target - ph)               # surprise (radians), measured before adapting
        wn = w
        if wm:
            other = half_dir[1 - fin]
            wc = TWO_PI / (hnew + other)      # full-cycle pace, not either unequal half alone
            if 0.5 * w < wc < 2.0 * w:
                wn = w + KW * (wc - w)
        ph = phi + wn * (tc - t_phi)
        e = wrap(target - ph)
        if e > E_MAX or e < -E_MAX:
            n_out += 1
            out_run += 1
            accept = False
            if out_run >= OUT_MAX:           # a few odd ones in a row: believe the sensor
                phi = target
                t_phi = tc
                t_c = tc
                d = ev
                if wm:
                    # The measured gap is the new pace for both directions. Updating
                    # only one side leaves the other stuck, and the shared clock never
                    # matches the hand again.
                    half_dir[0] = half
                    half_dir[1] = half
                    w = PI / half
                out_run = 0
                n_reacq += 1
        else:
            out_run = 0
            phi = (ph + KP * e) % TWO_PI
            w = wn + KI * e * wn / PI
            if w > PI / MIN_HALF:
                w = PI / MIN_HALF
            elif w < PI / MAX_HALF:
                w = PI / MAX_HALF
            t_phi = tc
            if wm:
                half_dir[fin] = hnew
            if len(Ts) < 400:
                Ts.append(half_dir[fin] * 1000 if fin >= 0 else PI / w * 1000)
                errs.append(e0 / w * 1000)
                peaks.append(pk)
            avg_pk = pk if avg_pk == 0.0 else avg_pk + (pk - avg_pk) * 0.5
    elif d != 0 and ev != d:
        half = tc - t_c
        if half < MIN_HALF:
            n_odd += 1                       # too close to the last event: ripple, ignore it
            accept = False
        elif half < MAX_HALF:
            half_dir[0] = half
            half_dir[1] = half
            w = PI / half                    # both directions start at this measured pace
            phi = target
            t_phi = tc
            locked = True
            out_run = 0
            n_locks += 1
            if first_lock_ms is None:
                first_lock_ms = (tc - sess_t0) * 1000
            avg_pk = pk if avg_pk == 0.0 else avg_pk + (pk - avg_pk) * 0.5
            if DEBUG:
                _raw_event(tc, 3, 1)
    if DEBUG and raw_on:
        _raw_event(tc, ev, accept)
    if TRACE:
        ev_log.append((int((tc - t_ref) * 1000), ev, 1 if accept else 0))
        if len(ev_log) > 40:
            ev_log.pop(0)
    if accept:
        pk = 0.0
        t_c = tc
        d = ev

# ---------------- tilt shows (MODE in settings.txt) ----------------
# LED 0 is the top. +Y points toward that end, so an upright cane reads about
# +1 g on Y and the lights fall toward the higher LED numbers.
LIQ_N = 6
RAIN_N = 7
BURST_N = 3
accel_y = 0.0
toy_t = 0.0
toy_motion = 0.0
lp_x = lp_y = lp_z = 0.0
lp_ready = False
ball_p = 9.5
ball_v = 0.0
ball_apex = 9.5
ball_led = 10
liq_p = array.array("f", [2.0, 5.0, 8.0, 11.0, 14.0, 17.0])
liq_v = array.array("f", [0.0] * LIQ_N)
_liq_ord = list(range(LIQ_N))
rain_on = [0] * RAIN_N
rain_p = array.array("f", [0.0] * RAIN_N)
rain_v = array.array("f", [0.0] * RAIN_N)
rain_next = 0.0
splash_until = 0.0
splash_led = 0
tw_t0 = array.array("f", [0.0] * N_LED)
tw_t1 = array.array("f", [0.0] * N_LED)
tw_next = 0.0
fade_lv = array.array("f", [0.0] * N_LED)
SPARK_N = 10
burst_on = [0] * BURST_N
burst_t0 = [0.0] * BURST_N
burst_spd = array.array("f", [0.0] * (BURST_N * SPARK_N))
burst_life = array.array("f", [0.0] * (BURST_N * SPARK_N))
tap_hot = False
tap_t0 = 0.0
tap_x = tap_y = tap_z = 0.0
tap_peak = 0.0

def _clamp_led(pos):
    i = int(pos + 0.5)
    if i < 0:
        return 0
    if i >= N_LED:
        return N_LED - 1
    return i

def _bounce(p, v, acc, dt):
    v = v + acc * dt
    damp = 1.0 - 1.7 * dt
    if damp < 0.0:
        damp = 0.0
    v = v * damp
    p = p + v * dt
    top = N_LED - 1
    if p < 0.0:
        p = 0.0
        if v < 0.0:
            v = -v * 0.62
    elif p > top:
        p = top
        if v > 0.0:
            v = -v * 0.62
    if abs(v) < 0.2:
        v = 0.0
    return p, v

def _toy_dt(now):
    global toy_t
    dt = now - toy_t
    toy_t = now
    if dt <= 0.0 or dt > 0.05:
        return 0.016
    return dt

def _ball_step(p, v, gy, dt):
    """One light under tilt. gy is g along the cane; positive falls toward LED 19.

    BOUNCE is the fraction of energy kept at a wall. 1 returns to the same
    height on every bounce.
    """
    global ball_apex
    if gy > 0.08:
        gy -= 0.08
    elif gy < -0.08:
        gy += 0.08
    else:
        gy = 0.0
    acc = gy * 2.4
    if acc == 0.0:
        ball_apex = p
    v = v + acc * dt
    p = p + v * dt
    top = N_LED - 1
    if p < 0.0 and v < 0.0:
        dist = ball_apex
        if dist < 0.0:
            dist = 0.0
        if acc < 0.0:
            v = math.sqrt(2.0 * (-acc) * dist * BOUNCE)
            ball_apex = dist * BOUNCE
        else:
            v = -v * math.sqrt(BOUNCE)
        p = 0.0
    elif p > top and v > 0.0:
        dist = top - ball_apex
        if dist < 0.0:
            dist = 0.0
        if acc > 0.0:
            v = -math.sqrt(2.0 * acc * dist * BOUNCE)
            ball_apex = top - dist * BOUNCE
        else:
            v = -v * math.sqrt(BOUNCE)
        p = top
    into = (p <= 0.0 and acc < 0.0) or (p >= top and acc > 0.0)
    if into and abs(v) < 0.12:
        v = 0.0
        ball_apex = p
    return p, v

def _ball_mask():
    i = _clamp_led(ball_p)
    m = 1 << i
    if ball_v > 2.5 and i + 1 < N_LED:
        m |= 1 << (i + 1)
    elif ball_v < -2.5 and i - 1 >= 0:
        m |= 1 << (i - 1)
    return m

def _liquid(acc, dt):
    for i in range(LIQ_N):
        liq_p[i], liq_v[i] = _bounce(liq_p[i], liq_v[i], acc, dt)
    order = _liq_ord
    for i in range(LIQ_N):
        order[i] = i
    for i in range(1, LIQ_N):
        k = order[i]
        j = i
        while j > 0 and liq_p[order[j - 1]] > liq_p[k]:
            order[j] = order[j - 1]
            j -= 1
        order[j] = k
    if acc >= 0.0:
        limit = float(N_LED - 1)
        for n in range(LIQ_N - 1, -1, -1):
            i = order[n]
            if liq_p[i] > limit:
                liq_p[i] = limit
                if liq_v[i] > 0.0:
                    liq_v[i] = -liq_v[i] * 0.45
            limit = liq_p[i] - 1.0
    else:
        limit = 0.0
        for n in range(LIQ_N):
            i = order[n]
            if liq_p[i] < limit:
                liq_p[i] = limit
                if liq_v[i] < 0.0:
                    liq_v[i] = -liq_v[i] * 0.45
            limit = liq_p[i] + 1.0

def _liquid_mask():
    m = 0
    for i in range(LIQ_N):
        m |= 1 << _clamp_led(liq_p[i])
    return m

def _rain_levels(now):
    """Drops travel from the bottom toward the top. Tilt is ignored."""
    global rain_next
    dt = _toy_dt(now)
    span = float(N_LED - 1)
    for i in range(N_LED):
        fade_lv[i] = 0.0
    for i in range(RAIN_N):
        if not rain_on[i]:
            continue
        p = rain_p[i] - rain_v[i] * dt
        if p < 0.0:
            rain_on[i] = 0
            continue
        rain_p[i] = p
        u = 1.0 - (p / span)
        if u < 0.12:
            env = u / 0.12
        elif u > 0.88:
            env = (1.0 - u) / 0.12
        else:
            env = 1.0
        env = env * env * (3.0 - 2.0 * env)
        i0 = int(p)
        frac = p - i0
        if 0 <= i0 < N_LED and env * (1.0 - frac) > fade_lv[i0]:
            fade_lv[i0] = env * (1.0 - frac)
        if 0 <= i0 + 1 < N_LED and env * frac > fade_lv[i0 + 1]:
            fade_lv[i0 + 1] = env * frac
    if now >= rain_next:
        rain_next = now + 1.05 + random.random() * 1.0
        for i in range(RAIN_N):
            if not rain_on[i]:
                rain_on[i] = 1
                rain_p[i] = span
                rain_v[i] = 5.0 * (0.65 + random.random() * 0.7)
                break
    return fade_lv

def _twinkle_levels(now, lively):
    global tw_next
    if now >= tw_next:
        if lively > 1.4:
            tw_next = now + 0.09
            cap = 9
            hold = 0.44 + random.random() * 0.70
        elif lively > 0.35:
            tw_next = now + 0.22
            cap = 5
            hold = 0.70 + random.random() * 1.10
        else:
            tw_next = now + 0.52
            cap = 3
            hold = 1.10 + random.random() * 1.60
        nlit = 0
        for i in range(N_LED):
            if tw_t1[i] > now:
                nlit += 1
        if nlit < cap:
            i = random.randrange(N_LED)
            tw_t0[i] = now
            tw_t1[i] = now + hold
    for i in range(N_LED):
        span = tw_t1[i] - tw_t0[i]
        if span > 0.0 and tw_t0[i] <= now < tw_t1[i]:
            u = (now - tw_t0[i]) / span
            s = math.sin(u * math.pi)
            fade_lv[i] = s * s
        else:
            fade_lv[i] = 0.0
    return fade_lv

def _burst_showing(b, now):
    age = now - burst_t0[b]
    if age < 0.07:
        return True
    base = b * SPARK_N
    for s in range(SPARK_N):
        if age < burst_life[base + s]:
            return True
    return False

def _burst_busy(now):
    live = False
    for b in range(BURST_N):
        if not burst_on[b]:
            continue
        if _burst_showing(b, now):
            live = True
        else:
            burst_on[b] = 0
    return live

def _fire_burst(now):
    slot = 0
    oldest = burst_t0[0]
    for i in range(BURST_N):
        if not burst_on[i]:
            slot = i
            break
        if burst_t0[i] < oldest:
            oldest = burst_t0[i]
            slot = i
    burst_on[slot] = 1
    burst_t0[slot] = now
    base = slot * SPARK_N
    bands = (9.0, 14.0, 19.0, 26.0, 34.0)
    for i in range(5):
        jitter = 0.85 + random.random() * 0.35
        life = 0.42 + random.random() * 0.38
        burst_spd[base + i] = -bands[i] * jitter
        burst_life[base + i] = life
        burst_spd[base + 5 + i] = bands[i] * (0.85 + random.random() * 0.35)
        burst_life[base + 5 + i] = 0.42 + random.random() * 0.38

def _burst_levels(now):
    centre = (N_LED - 1) * 0.5
    for i in range(N_LED):
        fade_lv[i] = 0.0
    for b in range(BURST_N):
        if not burst_on[b]:
            continue
        age = now - burst_t0[b]
        if not _burst_showing(b, now):
            burst_on[b] = 0
            continue
        if age < 0.07:
            core = 1.0 - age / 0.07
            i = 8
            while i <= 11:
                if core > fade_lv[i]:
                    fade_lv[i] = core
                i += 1
        base = b * SPARK_N
        for s in range(SPARK_N):
            life = burst_life[base + s]
            if age >= life:
                continue
            u = age / life
            p = centre + burst_spd[base + s] * age * (1.0 - 0.4 * u)
            bright = (1.0 - u) * (1.0 - u)
            i = int(p + 0.5)
            if i < 0 or i >= N_LED:
                continue
            if bright > fade_lv[i]:
                fade_lv[i] = bright
            behind = i - 1 if burst_spd[base + s] > 0.0 else i + 1
            if 0 <= behind < N_LED and bright * 0.35 > fade_lv[behind]:
                fade_lv[behind] = bright * 0.35
    return fade_lv

def _toy_sense(now, gx, gy, gz):
    """Shake level, and a short shock that counts as a tap in burst mode."""
    global lp_x, lp_y, lp_z, lp_ready, toy_motion, accel_y
    global tap_hot, tap_t0, tap_x, tap_y, tap_z, tap_peak
    accel_y = gy
    if not lp_ready:
        lp_x, lp_y, lp_z = gx, gy, gz
        lp_ready = True
        return
    dt = now - prev_t
    if dt < 0.0:
        dt = 0.0
    elif dt > 0.05:
        dt = 0.05
    k = dt * 3.0
    if k > 1.0:
        k = 1.0
    lp_x += (gx - lp_x) * k
    lp_y += (gy - lp_y) * k
    lp_z += (gz - lp_z) * k
    hx = gx - lp_x
    hy = gy - lp_y
    hz = gz - lp_z
    mag = math.sqrt(hx * hx + hy * hy + hz * hz)
    toy_motion += (mag - toy_motion) * (1.0 if dt * 6.0 > 1.0 else dt * 6.0)
    if MODE != "burst":
        tap_hot = False
        return
    if not tap_hot:
        if mag > 2.4 and now - tap_t0 > 0.22:
            tap_hot = True
            tap_t0 = now
            tap_x, tap_y, tap_z = hx, hy, hz
            tap_peak = mag
        return
    if mag > tap_peak:
        tap_peak = mag
        tap_x, tap_y, tap_z = hx, hy, hz
    age = now - tap_t0
    if mag < 1.1 and age < 0.07:
        _fire_burst(now)
        tap_hot = False
    elif age > 0.07:
        tap_hot = False

def toy_mask(now):
    global ball_p, ball_v
    dt = _toy_dt(now)
    if MODE == "ball":
        ball_p, ball_v = _ball_step(ball_p, ball_v, accel_y, dt)
        return _ball_mask()
    if MODE == "liquid":
        _liquid(accel_y * 52.0, dt)
        return _liquid_mask()
    return 0

awake_since = time.monotonic()
if MODE == "off":
    ship_off()
    while True:
        put(0)
        time.sleep(1.0)
if MODE == "burst":
    _fire_burst(awake_since)          # a boot is a tap that woke the cane

while True:
    now = time.monotonic()
    if fault:
        put(LED_MASK if int(now * 2) % 2 == 0 else 0)
        time.sleep(0.05)
        continue

    # ---------- read the accelerometer and watch for swing events ----------
    if not SWING and now - t_rd >= READ_S:
        cx, cy, cz = read_xyz_counts()
        now = t_rd = time.monotonic()
        _toy_sense(now, cx * G, cy * G, cz * G)
        if MODE not in ("rain", "twinkle") and toy_motion > 0.12:
            last_motion = now
        prev_t = now
    elif now - t_rd >= READ_S:
        xr = read_x()
        now = t_rd = time.monotonic()
        x = xr * SIGN
        if TRACE and sess_active and now - t_c < 0.4:      # stop recording once the swing has ended
            tr_t[tr_i] = int((now - t_ref) * 1000)
            tr_x[tr_i] = int(xr * 1000)
            tr_i = (tr_i + 1) % TR_N
            tr_n += 1
        if sess_active and abs(xr) > xmax:
            xmax = abs(xr)
        rate = BIAS_RATE
        if not sess_active and abs(x - bias) < 0.5 * THRESH:
            rate = 3.0                           # idle: follow tilt changes quickly
        bias += (x - bias) * min(1.0, (now - prev_t) * rate)
        a = x - bias
        if DEBUG:
            if not raw_on and abs(a) > THRESH:
                _raw_start(now)
            _raw_sample(now, int(xr * 1000), int(a * 1000))
        if abs(a) > pk:
            pk = abs(a)
        if abs(a) > MOTION_G:
            last_motion = now                    # any real movement restarts the sleep timer

        arm = 0.4 * avg_pk                       # a peak must reach 40% of the typical peak
        if arm < THRESH:
            arm = THRESH

        run_zero = ANCHOR == "zero" or (ANCHOR == "auto" and not peaky)
        if run_zero:
            # ---- swing centre = acceleration crossing zero after a strong peak ----
            if a > arm:
                armed = 1
            elif a < -arm:
                armed = -1
            cross = 0
            if armed == 1 and a <= 0:
                cross = 1                        # strong +, now through zero: centre, moving RIGHT
                armed = 0
            elif armed == -1 and a >= 0:
                cross = -1                       # centre, moving LEFT
                armed = 0
            if cross:
                den = prev_a - a
                handle_event(prev_t + (now - prev_t) * (prev_a / den if den else 0.0), cross)
        else:
            armed = 0
        if ANCHOR != "zero":
            # ---- swing extremes = the acceleration peaks (+ = left end, - = right end) ----
            acc_a2 += a * a
            acc_n += 1
            if ptrack == 0:
                if a > arm and pdir != 1:
                    ptrack = 1
                elif a < -arm and pdir != -1:
                    ptrack = -1
                if ptrack:
                    pmax = a * ptrack
                    pt = now
                    pprev_v = prev_a * ptrack
                    pprev_t = prev_t
                    pnext_v = None
            else:
                v = a * ptrack
                if v > pmax:
                    pmax = v
                    pt = now
                    pprev_v = prev_a * ptrack
                    pprev_t = prev_t
                    pnext_v = None
                else:
                    if pnext_v is None:
                        pnext_v = v
                        pnext_t = now
                    if v < pmax * PEAK_DROP:
                        tp = pt                  # refine the peak time between samples (parabola)
                        den = pprev_v - 2 * pmax + pnext_v
                        if den < -1e-9:
                            dl = 0.5 * (pprev_v - pnext_v) / den
                            if dl > 0.5:
                                dl = 0.5
                            elif dl < -0.5:
                                dl = -0.5
                            tp = pt + dl * ((pnext_t - pt) if dl > 0 else (pt - pprev_t))
                        ev = 2 * ptrack          # +2 = left extreme, -2 = right extreme
                        pdir = ptrack
                        ptrack = 0
                        if acc_n > 3 and acc_a2 > 0.0:   # how sharp is the swing? (peak / rms of the half-swing)
                            crest = pmax / math.sqrt(acc_a2 / acc_n)
                            crest_avg = crest if crest_avg == 0.0 else crest_avg + (crest - crest_avg) * 0.4
                            if SHAPE < 0.0:
                                shape_eff = min(1.0, max(0.0, (crest_avg - 1.4) / 2.0))
                            if ANCHOR == "auto":
                                if peaky and crest_avg < 1.8:
                                    peaky = False
                                    locked = False; d = 0; armed = 0
                                elif (not peaky) and crest_avg > 2.2:
                                    peaky = True
                                    locked = False; d = 0; armed = 0
                        acc_a2 = 0.0
                        acc_n = 0
                        if ANCHOR == "peaks" or (ANCHOR == "auto" and peaky):
                            handle_event(tp, ev)
        prev_a = a
        prev_t = now

    # ---------- housekeeping ----------
    if locked and now - t_c > HOLD * PI / w:
        if DEBUG:
            _raw_event(now, 4, 0)
        locked = False                           # no valid event for too long: stop drawing
        n_to += 1
        avg_pk = 0.0                             # forget the old amplitude
        pdir = 0; ptrack = 0
    if sess_active and now - t_c > STOP_S:
        if DEBUG:
            if locked:
                _raw_event(now, 4, 0)
            report(now, bias)
            _raw_end()
        sess_active = False
        locked = False
        d = 0
        armed = 0
        avg_pk = 0.0
        pdir = 0; ptrack = 0
    elif raw_on and now - last_motion > STOP_S:
        _raw_end()
    # ---------- sleep when idle ----------
    if MODE == "burst":
        if _burst_busy(now):
            sleep_fail_t = -1000.0
        timed_out = not _burst_busy(now)
    elif MODE in ("rain", "twinkle"):
        timed_out = now - awake_since > PLAY_S
    else:
        timed_out = now - last_motion > SLEEP_S
    if timed_out and now - sleep_fail_t > SLEEP_RETRY_S:
        t_sl = time.monotonic()
        slept = False
        try:
            slept = sleep_now()
        except Exception as e:
            print("POV> PROBLEM: sleep failed (%s: %s)" % (type(e).__name__, e))
        now = time.monotonic()
        if slept and now - t_sl < 0.3:
            print("POV> PROBLEM: woke instantly (%.2f s) by %s. Trigger already active at sleep: check WAKE_G, latch (and polarity for light/deep)"
                  % (now - t_sl, last_wake_why))
            slept = False
        if not slept:
            sleep_fail_t = now
        else:
            print("POV> woke after %.1f s asleep, by %s" % (now - t_sl, last_wake_why))
        # fresh start: forget the swing state, re-seed the resting x from a few quick readings
        if DEBUG:
            _raw_end()
        locked = False; sess_active = False
        d = 0; armed = 0; avg_pk = 0.0; pk = 0.0
        pdir = 0; ptrack = 0; ev_last = 0
        sxr = 0.0
        for _ in range(8):
            sxr += read_x()
            time.sleep(READ_S)
        bias = SIGN * sxr / 8.0
        now = t_rd = prev_t = prev_now = time.monotonic()
        prev_a = 0.0
        last_motion = now
        last_col = -1
        last_mask = -1
        pass_frozen = False
        prev_locked = False

    # ---------- draw ----------
    mask = 0
    col = -1
    faded = False
    if MODE == "twinkle":
        _show_fade(_twinkle_levels(now, toy_motion))
        faded = True
    elif MODE == "burst":
        _show_fade(_burst_levels(now))
        faded = True
    elif MODE == "rain":
        _show_fade(_rain_levels(now))
        faded = True
    elif not SWING:
        mask = toy_mask(now)
    elif locked:
        # The proven single-rate PLL remains the source of phase and lock.
        # Once a word starts, only its drawing speed uses the learned duration
        # for that direction. This cannot start an opposite pass on its own.
        live_ph = phi + w * (now - t_phi + SHIFT_MS / 1000.0)
        if pass_frozen:
            ph = draw_phi + draw_w * (now - draw_t)
        else:
            ph = live_ph
        pos = swing_pos(ph)          # SHAPE 1 = equal time per column across the word
        direction = 1 if math.sin(ph) > 0.0 else -1
        if -HALF <= pos < HALF:
            if not pass_frozen:
                pass_dir = direction
                draw_phi = ph
                draw_w = PI / half_dir[1 if direction > 0 else 0]
                draw_t = now
            pass_frozen = True
        elif pass_frozen and direction != pass_dir:
            pass_frozen = False
            ph = live_ph
            pos = swing_pos(ph)
            direction = 1 if math.sin(ph) > 0.0 else -1
        if CALIBRATE:
            # Three thin bars: left edge of the word, centre, right edge.
            # Moving right lights the top half. Moving left lights the bottom half.
            if abs(pos) < 0.03 or abs(pos - HALF) < 0.03 or abs(pos + HALF) < 0.03:
                mask = TOP_HALF if math.sin(ph) > 0.0 else BOT_HALF
        elif PASS_DIR and math.sin(ph) * PASS_DIR <= 0:
            pass                                 # wrong direction: stay dark
        elif EDGE_FLASH and (pos > EDGE_POS or pos < -EDGE_POS):
            mask = LED_MASK
        elif -HALF <= pos < HALF:
            col = int((pos / HALF + 1) * 0.5 * N)
            mask = COLS[col]
        if prev_locked:                          # loop-speed statistics
            g = now - prev_now
            n_loops += 1
            t_locked += g
            if g > max_gap:
                max_gap = g
            if g > 0.001:
                n_g1 += 1
                if g > 0.002:
                    n_g2 += 1
    else:
        pass_frozen = False
        ph_ = now % 2.0                          # idle heartbeat: the bottom LED blinks (twice if a file had a problem)
        if ph_ < 0.04 or (warnings and 0.2 < ph_ < 0.24):
            mask = 1 << (N_LED - 1)
    if col != last_col:
        if col >= 0:
            n_cols += 1
            if last_col >= 0 and abs(col - last_col) > 1:
                n_skips += abs(col - last_col) - 1
        last_col = col
    if not faded and mask != last_mask:
        put(mask)
        last_mask = mask
    prev_locked = locked
    prev_now = now
