#pragma once
#include <stdint.h>

#define COL_CAP 256
#define PITCH_TEXT 0.055
#define PITCH_IMG  0.075

typedef enum {
    MODE_TEXT = 0,
    MODE_IMAGE,
    MODE_BALL,
    MODE_LIQUID,
    MODE_RAIN,
    MODE_TWINKLE,
    MODE_BURST,
    MODE_OFF
} WandMode;
typedef enum { ANCHOR_AUTO = 0, ANCHOR_ZERO = 1, ANCHOR_PEAKS = 2 } AnchorMode;

typedef struct Settings {
    WandMode mode;
    double stretch;
    int lit_dark;
    int passes;          /* 0 both, 1 right, -1 left */
    int flip;
    int sign;            /* +1 or -1, extra mirror on top of the axis */
    int axis;            /* 0 x, 1 y, 2 z */
    int axis_sign;       /* +1 or -1 */
    double shift_ms;
    int calibrate;
    AnchorMode anchor;
    double shape;        /* 0 sine, 1 constant speed across the word. <0 auto */
    double width;        /* percent */
    int debug;
    double edge_flash;
    int sleep_on;
    double sleep_s;
    double play_s;       /* rain and twinkle, from the moment they wake */
    double bounce;       /* ball only: speed kept when it hits an end */
    double gravity;      /* tilt pull on the ball and the liquid. 1 is normal */
    double viscosity;    /* liquid drag. 1 is normal, higher pours more slowly */
    char sleep_mode[8];
    double wake_g;
    int int_test;
    int fault;           /* a bad settings line: flash every LED and run nothing else */
    char fault_msg[96];
    int warnings;
    void (*warn)(const char *msg);
} Settings;

typedef struct Frames {
    uint32_t cols[2][COL_CAP];
    int n[2];
    double half[2];
    int count;
    char name[2][8];
} Frames;

void settings_defaults(Settings *s);
/* The first bad line faults the cane and stops that file. */
void settings_parse(Settings *s, const char *text, const char *filename);
void settings_fail(Settings *s, const char *msg);
int mode_swings(WandMode mode);
const char *mode_name(WandMode mode);

/* Build the column masks. bmp may be NULL when the picture is not needed. */
void frames_build(Settings *s, const char *message, const uint8_t *bmp, int bmp_len, Frames *out);
