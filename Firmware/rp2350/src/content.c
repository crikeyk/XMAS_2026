#include "content.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void note(Settings *s, const char *msg) {
    s->warnings++;
    if (s->warn) s->warn(msg);
}

void settings_fail(Settings *s, const char *msg) {
    s->warnings++;
    if (s->fault) return;
    s->fault = 1;
    snprintf(s->fault_msg, sizeof s->fault_msg, "%s", msg);
    if (s->warn) s->warn(msg);
}

int mode_swings(WandMode mode) { return mode == MODE_TEXT || mode == MODE_IMAGE; }

const char *mode_name(WandMode mode) {
    switch (mode) {
    case MODE_TEXT: return "text";
    case MODE_IMAGE: return "image";
    case MODE_BALL: return "ball";
    case MODE_LIQUID: return "liquid";
    case MODE_RAIN: return "rain";
    case MODE_TWINKLE: return "twinkle";
    case MODE_BURST: return "burst";
    case MODE_OFF: return "off";
    }
    return "text";
}

static int yes(const char *v) {
    return !strcmp(v, "yes") || !strcmp(v, "y") || !strcmp(v, "true") ||
           !strcmp(v, "on") || !strcmp(v, "1");
}

void settings_defaults(Settings *s) {
    void (*warn)(const char *) = s->warn;
    int warnings = s->warnings;
    memset(s, 0, sizeof *s);
    s->warn = warn;
    s->warnings = warnings;
    s->mode = MODE_TEXT;
    s->stretch = 1.0;
    s->lit_dark = 1;
    s->passes = 0;
    s->sign = 1;
    s->axis = 0;
    s->axis_sign = -1;
    s->shift_ms = 6.0;
    s->anchor = ANCHOR_PEAKS;
    s->shape = 1.0;
    s->width = 60.0;
    s->sleep_on = 1;
    s->sleep_s = 1.0;
    s->play_s = 30.0;
    s->bounce = 0.6;
    memcpy(s->sleep_mode, "light", 6);
    s->wake_g = 0.25;
}

void settings_parse(Settings *s, const char *text, const char *filename) {
    char msg[120];
    const char *file = filename && filename[0] ? filename : "settings.txt";
    const char *p = text ? text : "";
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;
    int line_no = 0;
    while (*p) {
        const char *eol = strchr(p, '\n');
        int len = eol ? (int)(eol - p) : (int)strlen(p);
        char buf[160];
        if (len > (int)sizeof buf - 1) len = (int)sizeof buf - 1;
        memcpy(buf, p, (size_t)len);
        buf[len] = 0;
        p = eol ? eol + 1 : p + strlen(p);
        line_no++;
        char *hash = strchr(buf, '#');
        if (hash) *hash = 0;
        char *a = buf;
        while (*a == ' ' || *a == '\t' || *a == '\r' || (unsigned char)*a == 0xEF) a++;
        char *end = a + strlen(a);
        while (end > a && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
        if (!*a) continue;
        char *eq = strchr(a, '=');
        if (!eq) {
            snprintf(msg, sizeof msg, "%s line %d has no '='", file, line_no);
            settings_fail(s, msg);
            return;
        }
        *eq = 0;
        char *key = a;
        char *val = eq + 1;
        while (*key == ' ' || *key == '\t') key++;
        end = key + strlen(key);
        while (end > key && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        while (*val == ' ' || *val == '\t') val++;
        end = val + strlen(val);
        while (end > val && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
        for (char *k = key; *k; k++) *k = (char)toupper((unsigned char)*k);
        for (char *k = key; *k; k++) if (*k == ' ') *k = '_';
        char lv[64];
        snprintf(lv, sizeof lv, "%s", val);
        for (char *k = lv; *k; k++) *k = (char)tolower((unsigned char)*k);
        char *num_end = NULL;
        double num = strtod(val, &num_end);
        int bad = 0;
        const char *why = "bad value";
        if (!strcmp(key, "MODE")) {
            if (!strcmp(lv, "text")) s->mode = MODE_TEXT;
            else if (!strcmp(lv, "image")) s->mode = MODE_IMAGE;
            else if (!strcmp(lv, "ball")) s->mode = MODE_BALL;
            else if (!strcmp(lv, "liquid")) s->mode = MODE_LIQUID;
            else if (!strcmp(lv, "rain")) s->mode = MODE_RAIN;
            else if (!strcmp(lv, "twinkle")) s->mode = MODE_TWINKLE;
            else if (!strcmp(lv, "burst")) s->mode = MODE_BURST;
            else if (!strcmp(lv, "off")) s->mode = MODE_OFF;
            else { bad = 1; why = "use text, image, ball, liquid, rain, twinkle, burst or off"; }
        } else if (!strcmp(key, "STRETCH")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 0.2) num = 0.2;
                if (num > 4.0) num = 4.0;
                s->stretch = num;
            }
        } else if (!strcmp(key, "LIT")) {
            if (!strcmp(lv, "dark")) s->lit_dark = 1;
            else if (!strcmp(lv, "light")) s->lit_dark = 0;
            else { bad = 1; why = "use dark or light"; }
        } else if (!strcmp(key, "PASSES")) {
            if (!strcmp(lv, "both")) s->passes = 0;
            else if (!strcmp(lv, "right")) s->passes = 1;
            else if (!strcmp(lv, "left")) s->passes = -1;
            else { bad = 1; why = "use both, right or left"; }
        } else if (!strcmp(key, "FLIP_VERTICAL")) {
            s->flip = yes(lv);
        } else if (!strcmp(key, "SIGN")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else s->sign = num < 0 ? -1 : 1;
        } else if (!strcmp(key, "AXIS")) {
            const char *ap = lv;
            int sgn = 1;
            if (*ap == '+') ap++;
            else if (*ap == '-') { sgn = -1; ap++; }
            if (ap[0] && !ap[1] && (ap[0] == 'x' || ap[0] == 'y' || ap[0] == 'z')) {
                s->axis = ap[0] - 'x';
                s->axis_sign = sgn;
            } else { bad = 1; why = "use +x -x +y -y +z -z"; }
        } else if (!strcmp(key, "SHIFT_MS")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else s->shift_ms = num;
        } else if (!strcmp(key, "CALIBRATE")) {
            s->calibrate = yes(lv);
        } else if (!strcmp(key, "ANCHOR")) {
            if (!strcmp(lv, "auto")) s->anchor = ANCHOR_AUTO;
            else if (!strcmp(lv, "zero")) s->anchor = ANCHOR_ZERO;
            else if (!strcmp(lv, "peaks")) s->anchor = ANCHOR_PEAKS;
            else { bad = 1; why = "use auto, zero or peaks"; }
        } else if (!strcmp(key, "SHAPE")) {
            if (!strcmp(lv, "auto")) s->shape = -1.0;
            else if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 0) num = 0;
                if (num > 1) num = 1;
                s->shape = num;
            }
        } else if (!strcmp(key, "WIDTH")) {
            char *pct = strchr(val, '%');
            if (pct) *pct = 0;
            num = strtod(val, &num_end);
            if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 20) num = 20;
                if (num > 95) num = 95;
                s->width = num;
            }
        } else if (!strcmp(key, "DEBUG")) {
            s->debug = yes(lv);
        } else if (!strcmp(key, "EDGE_FLASH")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 0) num = 0;
                if (num > 0.2) num = 0.2;
                s->edge_flash = num;
            }
        } else if (!strcmp(key, "SLEEP_S")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else s->sleep_s = num < 0.2 ? 0.2 : num;
        } else if (!strcmp(key, "PLAY_S")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else s->play_s = num < 1.0 ? 1.0 : num;
        } else if (!strcmp(key, "BOUNCE")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 0) num = 0;
                if (num > 1) num = 1;
                s->bounce = num;
            }
        } else if (!strcmp(key, "SLEEP_MODE")) {
            if (strcmp(lv, "light") && strcmp(lv, "deep") && strcmp(lv, "soft")) {
                bad = 1; why = "use light, deep or soft";
            } else {
                snprintf(s->sleep_mode, sizeof s->sleep_mode, "%s", lv);
            }
        } else if (!strcmp(key, "WAKE_G")) {
            if (num_end == val) { bad = 1; why = "not a number"; }
            else {
                if (num < 0.1) num = 0.1;
                if (num > 8.0) num = 8.0;
                s->wake_g = num;
            }
        } else if (!strcmp(key, "INT_TEST")) {
            s->int_test = yes(lv);
        } else {
            snprintf(msg, sizeof msg, "%s line %d: unknown setting '%s'", file, line_no, key);
            settings_fail(s, msg);
            return;
        }
        if (bad) {
            snprintf(msg, sizeof msg, "%s line %d: %s", file, line_no, why);
            settings_fail(s, msg);
            return;
        }
    }
}

/* 5x7 font, bit 0 = top row. Same glyphs as the v8 program. */
static int glyph(char ch, uint8_t out[5]) {
    static const struct { char ch; uint8_t c[5]; } font[] = {
        {' ', {0, 0, 0, 0, 0}},
        {'!', {0, 0, 0x5F, 0, 0}},
        {'-', {8, 8, 8, 8, 8}},
        {'.', {0, 0x60, 0x60, 0, 0}},
        {'?', {0x02, 0x01, 0x51, 0x09, 0x06}},
        {',', {0, 0x50, 0x30, 0, 0}},
        {':', {0, 0x36, 0x36, 0, 0}},
        {'\'', {0, 0x05, 0x03, 0, 0}},
        {'(', {0, 0x1C, 0x22, 0x41, 0}},
        {')', {0, 0x41, 0x22, 0x1C, 0}},
        {'+', {8, 8, 0x3E, 8, 8}},
        {'/', {0x20, 0x10, 8, 4, 2}},
        {'=', {0x14, 0x14, 0x14, 0x14, 0x14}},
        {'*', {0x14, 8, 0x3E, 8, 0x14}},
        {'_', {0x40, 0x40, 0x40, 0x40, 0x40}},
        {'~', {0x0C, 0x1E, 0x3C, 0x1E, 0x0C}},
        {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}}, {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
        {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}}, {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
        {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}}, {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
        {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}}, {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
        {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}}, {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
        {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}}, {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
        {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}}, {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
        {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}}, {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
        {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}}, {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
        {'S', {0x46, 0x49, 0x49, 0x49, 0x31}}, {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
        {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}}, {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
        {'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}}, {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
        {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}}, {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
        {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}}, {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
        {'2', {0x42, 0x61, 0x51, 0x49, 0x46}}, {'3', {0x21, 0x41, 0x45, 0x4B, 0x31}},
        {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}}, {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
        {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}}, {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
        {'8', {0x36, 0x49, 0x49, 0x49, 0x36}}, {'9', {0x06, 0x49, 0x49, 0x29, 0x1E}},
    };
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    for (unsigned i = 0; i < sizeof font / sizeof font[0]; i++) {
        if (font[i].ch == ch) {
            memcpy(out, font[i].c, 5);
            return 1;
        }
    }
    memcpy(out, font[0].c, 5);
    return 0;
}

static int line_columns(const char *txt, uint8_t *cols, int cap) {
    int n = 0;
    for (const char *p = txt; *p; p++) {
        uint8_t g[5];
        glyph(*p, g);
        for (int i = 0; i < 5; i++) {
            if (n < cap) cols[n++] = g[i];
        }
        if (n < cap) cols[n++] = 0;
    }
    if (n) n--;
    return n;
}

static uint32_t rev20(uint32_t m) {
    uint32_t r = 0;
    for (int i = 0; i < 20; i++) if (m & (1u << i)) r |= 1u << (19 - i);
    return r;
}

static int build_text(Settings *s, const char *raw, uint32_t *masks, int cap) {
    char buf[1024];
    if (!raw) raw = "";
    snprintf(buf, sizeof buf, "%s", raw);
    if ((unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
        memmove(buf, buf + 3, strlen(buf + 3) + 1);
    for (char *p = buf; *p; p++) if (*p == '\r') *p = '\n';
    char lines[2][160];
    int nlines = 0;
    int extra = 0;
    char *save = buf;
    while (*save && nlines < 2) {
        char *nl = strchr(save, '\n');
        if (nl) *nl = 0;
        char *a = save;
        while (*a == ' ' || *a == '\t') a++;
        char *e = a + strlen(a);
        while (e > a && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        if (*a) {
            snprintf(lines[nlines], sizeof lines[nlines], "%s", a);
            nlines++;
        }
        if (!nl) break;
        save = nl + 1;
        if (nlines == 2 && *save) {
            /* more non-empty lines? */
            char *q = save;
            while (*q) {
                if (*q != '\n' && *q != ' ' && *q != '\t') { extra = 1; break; }
                q++;
            }
            break;
        }
    }
    if (extra) {
        char msg[80];
        snprintf(msg, sizeof msg, "message.txt has extra lines; only the first 2 are shown");
        note(s, msg);
    }
    if (!nlines) snprintf(lines[nlines++], 16, "HELLO");

    uint8_t colb[2][COL_CAP];
    int cn[2] = {0, 0};
    int width = 0;
    for (int i = 0; i < nlines; i++) {
        cn[i] = line_columns(lines[i], colb[i], COL_CAP);
        if (cn[i] > width) width = cn[i];
    }
    if (width > cap) width = cap;
    if (width < 1) width = 1;
    for (int i = 0; i < width; i++) masks[i] = 0;
    for (int li = 0; li < nlines; li++) {
        int off = (width - cn[li]) / 2;
        if (off < 0) off = 0;
        for (int i = 0; i < cn[li] && off + i < width; i++) {
            uint32_t m = 0;
            uint8_t b = colb[li][i];
            for (int r = 0; r < 7; r++) {
                if ((b >> r) & 1) {
                    if (nlines == 1) m |= 3u << (3 + 2 * r);          /* two LEDs per row, centred */
                    else if (li == 0) m |= 1u << r;                   /* top line, LED0 is the top */
                    else m |= 1u << (13 + r);                         /* bottom line, LEDs 13..19 */
                }
            }
            masks[off + i] |= m;
        }
    }
    return width;
}

static int rd_u16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static int rd_u32(const uint8_t *p) { return (int)(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24)); }
static int rd_s32(const uint8_t *p) { return rd_u32(p); }

static int load_bmp(Settings *s, const uint8_t *bmp, int len, uint32_t *cols, int cap) {
    if (!bmp || len < 54 || bmp[0] != 'B' || bmp[1] != 'M') {
        settings_fail(s, "image.bmp: not a .bmp file");
        return -1;
    }
    int data_off = rd_u32(bmp + 10);
    int dib = rd_u32(bmp + 14);
    int w = rd_s32(bmp + 18);
    int h = rd_s32(bmp + 22);
    int bpp = rd_u16(bmp + 28);
    int comp = rd_u32(bmp + 30);
    int ncol = rd_u32(bmp + 46);
    if ((comp != 0 && comp != 3) || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)) {
        settings_fail(s, "image.bmp: unsupported bmp type (save as Monochrome or 24-bit Bitmap)");
        return -1;
    }
    int top_down = h < 0;
    if (h < 0) h = -h;
    if (w < 1 || h < 1) {
        settings_fail(s, "image.bmp: empty picture");
        return -1;
    }
    int pal[256];
    int npal = 0;
    if (bpp <= 8) {
        npal = ncol ? ncol : (1 << bpp);
        if (npal > 256) npal = 256;
        int pal_at = 14 + dib;
        if (pal_at < 0 || pal_at + npal * 4 > len) {
            settings_fail(s, "image.bmp: palette is cut short");
            return -1;
        }
        for (int i = 0; i < npal; i++) {
            int b = bmp[pal_at + 4 * i];
            int g = bmp[pal_at + 4 * i + 1];
            int r = bmp[pal_at + 4 * i + 2];
            pal[i] = (r * 30 + g * 59 + b * 11) / 100;
        }
    }
    int row_bytes = ((w * bpp + 31) / 32) * 4;
    if (row_bytes <= 0 || row_bytes > 8192) {
        settings_fail(s, "image.bmp: picture is too wide");
        return -1;
    }
    int out_h = 20;
    int out_w = (h != out_h) ? (w * out_h + h / 2) / h : w;
    if (out_w < 1) out_w = 1;
    if (out_w > cap) out_w = cap;
    uint8_t row[8192];
    for (int c = 0; c < out_w; c++) cols[c] = 0;
    for (int r = 0; r < out_h; r++) {
        int sy = (int)((r + 0.5) * h / out_h);
        if (sy > h - 1) sy = h - 1;
        int fy = top_down ? sy : (h - 1 - sy);
        int off = data_off + fy * row_bytes;
        if (off < 0 || off + row_bytes > len) {
            settings_fail(s, "image.bmp: picture data is cut short");
            return -1;
        }
        memcpy(row, bmp + off, (size_t)row_bytes);
        for (int c = 0; c < out_w; c++) {
            int x = (int)((c + 0.5) * w / out_w);
            if (x > w - 1) x = w - 1;
            int lum;
            if (bpp == 1) {
                int bit = (row[x >> 3] >> (7 - (x & 7))) & 1;
                lum = npal ? pal[bit] : (bit ? 255 : 0);
            } else if (bpp == 4) {
                int v = row[x >> 1];
                int ix = (x & 1) ? (v & 15) : (v >> 4);
                if (ix >= npal) ix = 0;
                lum = pal[ix];
            } else if (bpp == 8) {
                int ix = row[x];
                if (ix >= npal) ix = 0;
                lum = pal[ix];
            } else {
                int o = x * (bpp >> 3);
                lum = (row[o + 2] * 30 + row[o + 1] * 59 + row[o] * 11) / 100;
            }
            int on = s->lit_dark ? (lum < 128) : (lum >= 128);
            if (on) cols[c] |= 1u << r;   /* row 0 is the top LED */
        }
    }
    return out_w;
}

static void finish_frame(const Settings *s, uint32_t *masks, int n, double pitch, double *half_out) {
    if (s->flip) {
        for (int i = 0; i < n; i++) masks[i] = rev20(masks[i]);
    }
    double half = n * pitch * s->stretch / 2.0;
    double limit = s->width / 100.0;
    if (half > limit) half = limit;
    *half_out = half;
}

void frames_build(Settings *s, const char *message, const uint8_t *bmp, int bmp_len, Frames *out) {
    memset(out, 0, sizeof *out);
    if (s->fault) return;
    if (s->mode == MODE_TEXT) {
        if (!message || !message[0]) {
            settings_fail(s, "message.txt is missing");
            return;
        }
        int n = build_text(s, message, out->cols[0], COL_CAP);
        finish_frame(s, out->cols[0], n, PITCH_TEXT, &out->half[0]);
        out->n[0] = n;
        memcpy(out->name[0], "text", 5);
        out->count = 1;
    } else if (s->mode == MODE_IMAGE) {
        int n = load_bmp(s, bmp, bmp_len, out->cols[0], COL_CAP);
        if (n < 1) {
            if (!s->fault) settings_fail(s, "image.bmp could not be read");
            return;
        }
        finish_frame(s, out->cols[0], n, PITCH_IMG, &out->half[0]);
        out->n[0] = n;
        memcpy(out->name[0], "image", 6);
        out->count = 1;
    }
}
