#include "toys.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define LIQ_N 6
#define RAIN_N 7
#define BURST_N 3
#define SPARK_N 10

static uint32_t rng = 1;
static double toy_t, accel_y, toy_motion, toy_speed;
static double lp_x, lp_y, lp_z, prev_t;
static int lp_ready;
static double ball_p = 9.5, ball_v, ball_apex = 9.5;
static double liq_p[LIQ_N] = {2, 5, 8, 11, 14, 17};
static double liq_v[LIQ_N];
static int rain_on[RAIN_N];
static double rain_p[RAIN_N], rain_spd[RAIN_N], rain_next;
static double tw_t0[N_LED], tw_t1[N_LED], tw_next;
static int burst_on[BURST_N];
static double burst_t0[BURST_N];
static double burst_spd[BURST_N * SPARK_N];
static double burst_life[BURST_N * SPARK_N];
static int tap_hot;
static double tap_t0, tap_peak;

static float frand(void) {
    rng = rng * 1664525u + 1013904223u;
    return (rng >> 8) * (1.0f / 16777216.0f);
}

static int clamp_led(double pos) {
    int i = (int)(pos + 0.5);
    if (i < 0) return 0;
    if (i >= N_LED) return N_LED - 1;
    return i;
}

static double toy_dt(double now) {
    double dt = now - toy_t;
    toy_t = now;
    if (dt <= 0 || dt > 0.05) return 0.016;
    return dt;
}

static void bounce(double *p, double *v, double acc, double viscosity, double dt) {
    *v += acc * dt;
    double damp = 1.0 - 1.7 * viscosity * dt;
    if (damp < 0) damp = 0;
    *v *= damp;
    *p += *v * dt;
    double top = N_LED - 1;
    if (*p < 0) {
        *p = 0;
        if (*v < 0) *v = -*v * 0.62;
    } else if (*p > top) {
        *p = top;
        if (*v > 0) *v = -*v * 0.62;
    }
    /* A level cane settles. Zeroing on every step froze the liquid, because a
       real-time step is far too short for the speed to clear 0.2. */
    if (acc == 0.0 && fabs(*v) < 0.2) *v = 0;
}

void toys_reset(double now) {
    rng = (uint32_t)(now * 1000000.0) | 1u;
    toy_t = prev_t = now;
    accel_y = toy_motion = toy_speed = 0;
    lp_ready = 0;
    ball_p = 9.5;
    ball_v = 0;
    ball_apex = 9.5;
    static const double start[LIQ_N] = {2, 5, 8, 11, 14, 17};
    memcpy(liq_p, start, sizeof liq_p);
    memset(liq_v, 0, sizeof liq_v);
    memset(rain_on, 0, sizeof rain_on);
    rain_next = 0;
    memset(tw_t0, 0, sizeof tw_t0);
    memset(tw_t1, 0, sizeof tw_t1);
    tw_next = 0;
    memset(burst_on, 0, sizeof burst_on);
    tap_hot = 0;
    tap_t0 = 0;
}

void toys_sense(double now, double gx, double gy, double gz, int burst_mode) {
    accel_y = gy;
    if (!lp_ready) {
        lp_x = gx;
        lp_y = gy;
        lp_z = gz;
        lp_ready = 1;
        prev_t = now;
        return;
    }
    double dt = now - prev_t;
    if (dt < 0) dt = 0;
    else if (dt > 0.05) dt = 0.05;
    prev_t = now;
    double k = dt * 3.0;
    if (k > 1) k = 1;
    lp_x += (gx - lp_x) * k;
    lp_y += (gy - lp_y) * k;
    lp_z += (gz - lp_z) * k;
    double hx = gx - lp_x, hy = gy - lp_y, hz = gz - lp_z;
    double mag = sqrt(hx * hx + hy * hy + hz * hz);
    double mk = dt * 6.0;
    if (mk > 1) mk = 1;
    toy_motion += (mag - toy_motion) * mk;
    if (!burst_mode) {
        tap_hot = 0;
        return;
    }
    if (!tap_hot) {
        if (mag > 2.4 && now - tap_t0 > 0.22) {
            tap_hot = 1;
            tap_t0 = now;
            tap_peak = mag;
        }
        return;
    }
    if (mag > tap_peak) tap_peak = mag;
    double age = now - tap_t0;
    if (mag < 1.1 && age < 0.07) {
        toys_fire_burst(now);
        tap_hot = 0;
    } else if (age > 0.07) {
        tap_hot = 0;
    }
}

int toys_motion_hot(void) { return toy_motion > 0.12; }
float toys_lively(void) { return (float)toy_motion; }

/* Ball and liquid: how fast the lit LEDs moved on the last step, in LEDs per second. */
int toys_at_rest(void) { return toy_speed < 0.5; }

void toys_fire_burst(double now) {
    int slot = 0;
    double oldest = burst_t0[0];
    for (int i = 0; i < BURST_N; i++) {
        if (!burst_on[i]) {
            slot = i;
            break;
        }
        if (burst_t0[i] < oldest) {
            oldest = burst_t0[i];
            slot = i;
        }
    }
    burst_on[slot] = 1;
    burst_t0[slot] = now;
    int base = slot * SPARK_N;
    static const double bands[5] = {9, 14, 19, 26, 34};
    for (int i = 0; i < 5; i++) {
        double life = 0.42 + frand() * 0.38;
        burst_spd[base + i] = -bands[i] * (0.85 + frand() * 0.35);
        burst_life[base + i] = life;
        burst_spd[base + 5 + i] = bands[i] * (0.85 + frand() * 0.35);
        burst_life[base + 5 + i] = 0.42 + frand() * 0.38;
    }
}

static void ball_step(double bounce, double gravity, double dt) {
    double p0 = ball_p;
    double gy = accel_y;
    if (gy > 0.08) gy -= 0.08;
    else if (gy < -0.08) gy += 0.08;
    else gy = 0;
    double acc = gy * 900.0 * gravity;
    if (acc == 0.0) ball_apex = ball_p;
    ball_v += acc * dt;
    ball_p += ball_v * dt;
    double top = N_LED - 1;
    if (ball_p < 0.0 && ball_v < 0.0) {
        double dist = ball_apex < 0.0 ? 0.0 : ball_apex;
        if (acc < 0.0) {
            ball_v = sqrt(2.0 * (-acc) * dist * bounce);
            ball_apex = dist * bounce;
        } else {
            ball_v = -ball_v * sqrt(bounce);
        }
        ball_p = 0.0;
    } else if (ball_p > top && ball_v > 0.0) {
        double dist = top - ball_apex;
        if (dist < 0.0) dist = 0.0;
        if (acc > 0.0) {
            ball_v = -sqrt(2.0 * acc * dist * bounce);
            ball_apex = top - dist * bounce;
        } else {
            ball_v = -ball_v * sqrt(bounce);
        }
        ball_p = top;
    }
    int into = (ball_p <= 0.0 && acc < 0.0) || (ball_p >= top && acc > 0.0);
    if (into && fabs(ball_v) < 0.12) {
        ball_v = 0.0;
        ball_apex = ball_p;
    }
    toy_speed = fabs(ball_p - p0) / dt;
}

int toys_ball(double now, double bounce, double gravity) {
    ball_step(bounce, gravity, toy_dt(now));
    return 1 << clamp_led(ball_p);
}

static void liquid_step(double gravity, double viscosity, double dt) {
    double p0[LIQ_N];
    memcpy(p0, liq_p, sizeof p0);
    double gy = accel_y;
    if (gy > 0.08) gy -= 0.08;
    else if (gy < -0.08) gy += 0.08;
    else gy = 0.0;
    double acc = gy * 390.0 * gravity;
    for (int i = 0; i < LIQ_N; i++) bounce(&liq_p[i], &liq_v[i], acc, viscosity, dt);
    int order[LIQ_N];
    for (int i = 0; i < LIQ_N; i++) order[i] = i;
    for (int i = 1; i < LIQ_N; i++) {
        int k = order[i], j = i;
        while (j > 0 && liq_p[order[j - 1]] > liq_p[k]) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = k;
    }
    if (acc >= 0) {
        double limit = N_LED - 1;
        for (int n = LIQ_N - 1; n >= 0; n--) {
            int i = order[n];
            if (liq_p[i] > limit) {
                liq_p[i] = limit;
                if (liq_v[i] > 0) liq_v[i] = -liq_v[i] * 0.45;
            }
            limit = liq_p[i] - 1.0;
        }
    } else {
        double limit = 0;
        for (int n = 0; n < LIQ_N; n++) {
            int i = order[n];
            if (liq_p[i] < limit) {
                liq_p[i] = limit;
                if (liq_v[i] < 0) liq_v[i] = -liq_v[i] * 0.45;
            }
            limit = liq_p[i] + 1.0;
        }
    }
    toy_speed = 0;
    for (int i = 0; i < LIQ_N; i++) {
        double sp = fabs(liq_p[i] - p0[i]) / dt;
        if (sp > toy_speed) toy_speed = sp;
    }
}

int toys_liquid(double now, double gravity, double viscosity) {
    liquid_step(gravity, viscosity, toy_dt(now));
    int m = 0;
    for (int i = 0; i < LIQ_N; i++) m |= 1 << clamp_led(liq_p[i]);
    return m;
}

void toys_rain(double now, float lv[N_LED]) {
    double dt = toy_dt(now);
    double span = N_LED - 1;
    for (int i = 0; i < N_LED; i++) lv[i] = 0;
    for (int i = 0; i < RAIN_N; i++) {
        if (!rain_on[i]) continue;
        double p = rain_p[i] - rain_spd[i] * dt;
        if (p < 0) {
            rain_on[i] = 0;
            continue;
        }
        rain_p[i] = p;
        double u = 1.0 - (p / span);
        double env;
        if (u < 0.12) env = u / 0.12;
        else if (u > 0.88) env = (1.0 - u) / 0.12;
        else env = 1.0;
        env = env * env * (3.0 - 2.0 * env);
        int i0 = (int)p;
        double frac = p - i0;
        if (i0 >= 0 && i0 < N_LED && env * (1.0 - frac) > lv[i0]) lv[i0] = (float)(env * (1.0 - frac));
        if (i0 + 1 >= 0 && i0 + 1 < N_LED && env * frac > lv[i0 + 1]) lv[i0 + 1] = (float)(env * frac);
    }
    if (now >= rain_next) {
        rain_next = now + 1.05 + frand() * 1.0;
        for (int i = 0; i < RAIN_N; i++) {
            if (!rain_on[i]) {
                rain_on[i] = 1;
                rain_p[i] = span;
                rain_spd[i] = 5.0 * (0.65 + frand() * 0.7);
                break;
            }
        }
    }
}

void toys_twinkle(double now, float lv[N_LED]) {
    float lively = toys_lively();
    if (now >= tw_next) {
        double hold;
        int cap;
        if (lively > 1.4f) {
            tw_next = now + 0.09;
            cap = 9;
            hold = 0.44 + frand() * 0.70;
        } else if (lively > 0.35f) {
            tw_next = now + 0.22;
            cap = 5;
            hold = 0.70 + frand() * 1.10;
        } else {
            tw_next = now + 0.52;
            cap = 3;
            hold = 1.10 + frand() * 1.60;
        }
        int nlit = 0;
        for (int i = 0; i < N_LED; i++) if (tw_t1[i] > now) nlit++;
        if (nlit < cap) {
            int i = (int)(frand() * N_LED);
            if (i >= N_LED) i = N_LED - 1;
            tw_t0[i] = now;
            tw_t1[i] = now + hold;
        }
    }
    for (int i = 0; i < N_LED; i++) {
        double span = tw_t1[i] - tw_t0[i];
        if (span > 0 && tw_t0[i] <= now && now < tw_t1[i]) {
            double u = (now - tw_t0[i]) / span;
            double s = sin(u * 3.14159265358979323846);
            lv[i] = (float)(s * s);
        } else {
            lv[i] = 0;
        }
    }
}

static int burst_showing(int b, double now) {
    double age = now - burst_t0[b];
    if (age < 0.07) return 1;
    int base = b * SPARK_N;
    for (int s = 0; s < SPARK_N; s++) {
        if (age < burst_life[base + s]) return 1;
    }
    return 0;
}

int toys_burst_busy(void) {
    for (int b = 0; b < BURST_N; b++) if (burst_on[b]) return 1;
    return 0;
}

void toys_burst(double now, float lv[N_LED]) {
    double centre = (N_LED - 1) * 0.5;
    for (int i = 0; i < N_LED; i++) lv[i] = 0;
    for (int b = 0; b < BURST_N; b++) {
        if (!burst_on[b]) continue;
        double age = now - burst_t0[b];
        if (!burst_showing(b, now)) {
            burst_on[b] = 0;
            continue;
        }
        if (age < 0.07) {
            float core = (float)(1.0 - age / 0.07);
            for (int i = 8; i <= 11; i++) if (core > lv[i]) lv[i] = core;
        }
        int base = b * SPARK_N;
        for (int s = 0; s < SPARK_N; s++) {
            double life = burst_life[base + s];
            if (age >= life) continue;
            double u = age / life;
            double p = centre + burst_spd[base + s] * age * (1.0 - 0.4 * u);
            float bright = (float)((1.0 - u) * (1.0 - u));
            int i = (int)(p + 0.5);
            if (i < 0 || i >= N_LED) continue;
            if (bright > lv[i]) lv[i] = bright;
            int behind = burst_spd[base + s] > 0 ? i - 1 : i + 1;
            if (behind >= 0 && behind < N_LED && bright * 0.35f > lv[behind])
                lv[behind] = bright * 0.35f;
        }
    }
}
