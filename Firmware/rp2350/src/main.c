#include "accel.h"
#include "content.h"
#include "flash_disk.h"
#include "leds.h"
#include "log.h"
#include "report.h"
#include "sleep.h"
#include "storage.h"
#include "toys.h"
#include "tracker.h"
#include "usb_app.h"
#include "version.h"

#include "bsp/board_api.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static Loaded g_loaded;
static Settings g_settings;
static Frames g_frames;
static Tracker g_track;

static void warn_cb(const char *msg) { pov_log("POV> PROBLEM: %s", msg); }


static double pov_now(void) { return (double)time_us_64() / 1000000.0; }

/* A stalled main loop, or a sleep that keeps failing on the chip side, ends in a
 * reboot. Otherwise the cane blinks until the battery is pulled. */
#define WATCHDOG_MS 8000
#define SLEEP_FAILS_BEFORE_REBOOT 3
#define RUN_MODE_CHECK_S 1.0
#define TOY_SETTLE_MAX_S 10.0 /* a ball that never settles (bounce 1 or more) sleeps this long after the last motion */
#define SLEEP_FAIL_MAGIC 0x534C4650u /* 'SLFP', in a watchdog scratch register across the reboot */

/* Things worth finding in log.txt afterwards. The file is only written with no PC
 * attached, since a write behind a mounted PC can corrupt the drive, so lines wait
 * here until then. Anyone can delete or rewrite the file; nothing reads it back. */
#define EVENT_MAX 12
#define EVENT_SETTLE_S 5.0
static char g_events[EVENT_MAX][100];
static int g_event_n;

static void pov_event(const char *fmt, ...) {
    char msg[72];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pov_log("POV> %s", msg);
    if (g_event_n < EVENT_MAX)
        snprintf(g_events[g_event_n++], sizeof g_events[0], "fw %s +%.0fs %s", FW_VERSION, pov_now(), msg);
}

static void events_save(int force);

static void sleep_note(int attempts, int ok, const char *bad) {
    static int notes; /* a dead chip would otherwise write flash on every refusal */
    if (usb_host_connected() || (ok && !bad[0])) return;
    if (notes++ >= 8) return;
    pov_event("sleep %s, %d tries. try/step/reg/want/got:", ok ? "armed" : "FAILED", attempts);
    char chunk[56];
    size_t n = strlen(bad);
    for (size_t i = 0; i < n; i += sizeof chunk - 1) {
        snprintf(chunk, sizeof chunk, "%s", bad + i);
        pov_event("  %s", chunk);
    }
    events_save(1);
}

/* force is for just before the rail drops, when a few seconds' wait would lose the lines. */
static void events_save(int force) {
    if (!g_event_n || usb_host_connected()) return;
    if (!force && (pov_now() < EVENT_SETTLE_S || g_track.locked)) return; /* a flash write mid-swing freezes the LEDs */
    for (int i = 0; i < g_event_n; i++) storage_save_log(g_events[i]);
    g_event_n = 0;
}

/* Leave the program for the USB bootloader. The watchdog is turned off first,
 * or it would reset the board out of the bootloader a few seconds later. */
static void enter_bootloader(void) {
    pov_log("POV> bootsel file found. Entering the USB bootloader.");
    pov_log_flush();
    leds_put(0);
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    reset_usb_boot(0, 0);
}

static void wait_ms(int ms) {
    absolute_time_t until = make_timeout_time_ms(ms);
    while (!time_reached(until)) {
        usb_task();
        pov_log_flush();
    }
}

static void show_line(const Frames *fr) {
    if (g_settings.fault) {
        pov_log("POV> FAULT: %s", g_settings.fault_msg);
        return;
    }
    pov_log("POV> mode %s", mode_name(g_settings.mode));
    if (!fr->count) return;
    char names[40] = "";
    char cols[40] = "";
    for (int i = 0; i < fr->count; i++) {
        if (i) {
            strncat(names, ", ", sizeof names - strlen(names) - 1);
            strncat(cols, ", ", sizeof cols - strlen(cols) - 1);
        }
        strncat(names, fr->name[i], sizeof names - strlen(names) - 1);
        char bit[16];
        snprintf(bit, sizeof bit, "%d columns", fr->n[i]);
        strncat(cols, bit, sizeof cols - strlen(cols) - 1);
    }
    pov_log("POV> showing: %s  (%s)", names, cols);
}

static void apply_files(void) {
    g_settings.warn = warn_cb;
    g_settings.warnings = 0;
    settings_defaults(&g_settings);
    g_settings.warn = warn_cb;
    if (g_loaded.have_settings) settings_parse(&g_settings, g_loaded.settings, "settings.txt");
    else settings_fail(&g_settings, "settings.txt is missing");
    const char *msg = g_loaded.have_message ? g_loaded.message : "";
    const uint8_t *bmp = g_loaded.have_bmp ? g_loaded.bmp : NULL;
    frames_build(&g_settings, msg, bmp, g_loaded.bmp_len, &g_frames);
    show_line(&g_frames);
}

/* The chip makes a sample every 2.5 ms. Reading on a fixed 2.5 ms timer beats
 * against that clock, so the age of each sample wanders by up to 2.5 ms and the
 * swing timing jitters. Read when the chip says a sample is waiting instead. The
 * clock is only a fallback, in case the flag never shows. */
#define SAMPLE_LAG_S 0.0011   /* the average age the old timed read stamped late, so SHIFT_MS stays right */

static int g_drdy_seen;

static int sample_due(double now, double since) {
    if (now - since < 0.001) return 0;
    if (accel_drdy()) {
        g_drdy_seen++;
        return 1;
    }
    return now - since >= 0.005;
}

static int measure_gravity(double *g_out, double *bias_out) {
    const double nominal = 0.008;
    double t0 = pov_now();
    double since = t0 - 1.0;
    double sx = 0, sy = 0, sz = 0, sxx = 0, syy = 0, szz = 0;
    int cnt = 0;
    g_drdy_seen = 0;
    while (pov_now() - t0 < 0.04) {
        int x, y, z;
        double at = pov_now();
        if (!sample_due(at, since)) {
            usb_task();
            continue;
        }
        since = at;
        accel_xyz_counts(&x, &y, &z);
        sx += x; sy += y; sz += z;
        sxx += (double)x * x; syy += (double)y * y; szz += (double)z * z;
        cnt++;
        usb_task();
        pov_log_flush();
    }
    if (cnt < 1) cnt = 1;
    double mx = sx / cnt, my = sy / cnt, mz = sz / cnt;
    double norm = sqrt(mx * mx + my * my + mz * mz);
    double jitter = sqrt(fmax(0.0, sxx / cnt - mx * mx) + fmax(0.0, syy / cnt - my * my) + fmax(0.0, szz / cnt - mz * mz));
    double g = nominal;
    const char *note = "nominal";
    int measured = 0;
    int moving = 0;
    if (norm > 5 && jitter < 0.05 * norm) {
        double g_meas = 1.0 / norm;
        if (g_meas > 0.0003 && g_meas < 0.05) {
            g = g_meas;
            note = "measured from gravity";
            measured = 1;
        } else {
            note = "NOMINAL (gravity reading looked wrong)";
        }
    } else if (norm > 5) {
        note = "NOMINAL (the board was moving at startup - keep it still after saving)";
        moving = 1;
    }
    double rest = g_settings.axis == 1 ? my : (g_settings.axis == 2 ? mz : mx);
    *g_out = g;
    /* A reading taken while moving says nothing about the resting offset. */
    *bias_out = moving ? 0.0 : g_settings.sign * g_settings.axis_sign * rest * g;
    pov_log("POV> accelerometer: %d samples in 40 ms (expect 16), data-ready seen %d times%s",
            cnt, g_drdy_seen, g_drdy_seen ? "" : "  ** flag never set, timing by clock **");
    pov_log("POV> fw " FW_VERSION ". axis %c%c  range +/-16 g, %.2f mg/count (%s). resting swing %+.3f g. Wave it briskly, left and right.",
            g_settings.axis_sign < 0 ? '-' : '+', "xyz"[g_settings.axis], g * 1000.0, note, *bias_out);
    return measured;
}

int main(void) {
    stay_awake_init();
    board_init();
    stay_awake_set(1);
    leds_init();
    accel_init();

#ifdef POV_BENCH
    usb_init();
    if (!sleep_woke()) {
        pov_log("POV> bench: pstate 5s");
        wait_ms(2500);
        usb_disconnect();
        sleep_ms(150);
        int rc = sleep_bench_ms(5000);
        pov_log("POV> PROBLEM: bench sleep returned %d", rc);
        wait_ms(2000);
    } else {
        pov_log("POV> bench woke from pstate");
        wait_ms(2000);
    }
    reset_usb_boot(0, 0);
#endif

    if (watchdog_caused_reboot()) {
        uint32_t why = watchdog_hw->scratch[0];
        pov_event(why == SLEEP_FAIL_MAGIC ? "restarted after repeated sleep failures"
                                          : "restarted by the watchdog: the main loop stalled");
    }
    watchdog_hw->scratch[0] = 0;
    int who = accel_who();
    if (who != 0x11) pov_event("PROBLEM: accelerometer who=0x%02X (expected 11)", who);

    memset(&g_settings, 0, sizeof g_settings);
    g_settings.warn = warn_cb;
    settings_defaults(&g_settings);
    if (!storage_init() || !storage_load(&g_loaded)) {
        frames_build(&g_settings, "HELLO", NULL, 0, &g_frames);
        pov_log("POV> PROBLEM: the drive could not be read - showing HELLO");
    } else {
        apply_files();
    }

    usb_init();
    if (g_settings.int_test)
        pov_log("POV> INT_TEST is not used on this board. INT2 switches the battery, it is not a pin.");

    double g = 0.008, bias = 0;
    int g_ok = measure_gravity(&g, &bias);
    /* The first line of a boot on battery says whether it woke mid-swing: a swing that starts the cane leaves gravity unmeasured. */
    pov_event("boot, gravity %s", g_ok ? "measured" : "NOT measured (moving)");
    memset(&g_track, 0, sizeof g_track);
    tracker_init(&g_track, &g_settings, &g_frames, pov_now(), bias, g);
    double awake_since = pov_now();
    int shipped = 0;
    if (!g_settings.fault && g_settings.mode == MODE_OFF) {
        ship_enter();
        shipped = 1;
    } else if (!g_settings.fault && g_settings.mode == MODE_BURST) {
        toys_reset(awake_since);
        toys_fire_burst(awake_since);
    } else {
        toys_reset(awake_since);
    }
    if (!g_settings.fault && g_settings.mode != MODE_OFF && g_settings.sleep_on) {
        wake_int_setup(g_settings.wake_g);
        pov_log("POV> sleep ON: text, image, ball and liquid sleep after %.1f s still. Burst sleeps when the firework ends. Rain and twinkle run %.0f s. On battery, stay-awake drops and INT2 high cuts power; motion drives INT2 low (%.3f g). USB keeps the rail up.",
                g_settings.sleep_s, g_settings.play_s, wake_g_actual(g_settings.wake_g));
    }

    double t_rd = pov_now();
    double t_toy_moving = pov_now(); /* last time the ball or liquid was still moving */
    double sleep_fail_until = -1.0;
    int shown = -1;
    float fade[20];
    double t_mode_check = pov_now();
    int sleep_fails = 0;
    int rail_holds = 0;
    double t_regrav = pov_now();
    double t_loop = -1.0; /* start of the previous pass, while locked */
    double st_loop = 0, st_usb = 0, st_ev = 0, st_acc = 0; /* worst stalls this swing, seconds */
    int mode_events = 0; /* only the first few go to log.txt, or a dead chip would write flash every second */

    g_sleep_note = sleep_note;
    watchdog_enable(WATCHDOG_MS, 0);

    while (1) {
        watchdog_update();
        double t_a = pov_now();
        usb_task();
        pov_log_flush();
        double t_b = pov_now();
        events_save(0);
        double now = pov_now();
        if (g_track.locked && t_loop >= 0.0) {
            if (t_a - t_loop > st_loop) st_loop = t_a - t_loop;
            if (t_b - t_a > st_usb) st_usb = t_b - t_a;
            if (now - t_b > st_ev) st_ev = now - t_b;
        }
        t_loop = g_track.locked ? t_a : -1.0;
        if (g_settings.fault) {
            leds_put(((int)(now * 2.0) & 1) ? ((1u << 20) - 1u) : 0);
            sleep_us(1000); /* USB must be serviced every few ms or a cold boot into a fault never enumerates */
        } else if (shipped) {
            leds_put(0);
        } else if (mode_swings(g_settings.mode)) {
            if (sample_due(now, t_rd)) {
                double t_s = pov_now();
                int counts = accel_axis_counts(g_settings.axis);
                if (g_track.locked && pov_now() - t_s > st_acc) st_acc = pov_now() - t_s;
                double xr = counts * g_settings.axis_sign * g_track.g_per_count;
                now = pov_now();
                tracker_on_sample(&g_track, now + SAMPLE_LAG_S, xr);
                t_rd = now;
            }
            now = pov_now();
            int mask = tracker_mask(&g_track, now, g_settings.warnings);
            if (g_track.log_ready) {
                report_save_log(&g_track);
                if (st_loop > 0.012) {
                    char line[80];
                    snprintf(line, sizeof line, "stall loop=%.0fms usb=%.0f ev=%.0f spi=%.0f", st_loop * 1000.0,
                             st_usb * 1000.0, st_ev * 1000.0, st_acc * 1000.0);
                    storage_save_log(line);
                }
                st_loop = st_usb = st_ev = st_acc = 0;
                if (g_settings.debug) report_print(&g_track, &g_settings, &g_frames);
                g_track.log_ready = 0;
            }
            if (mask != shown) {
                leds_put((uint32_t)mask);
                shown = mask;
            }
            if (!g_track.locked) sleep_us(200);
            /* A boot in the middle of a swing (the shake that woke it) cannot measure gravity. Try again once it is still. */
            if (!g_ok && !g_track.locked && now - g_track.last_motion > 0.4 && now - t_regrav > 1.0) {
                t_regrav = now;
                g_ok = measure_gravity(&g, &bias);
                if (g_ok) {
                    g_track.g_per_count = g;
                    g_track.bias = bias;
                }
                t_rd = pov_now();
            }
        } else {
            if (now - t_rd >= 0.0025) {
                int x, y, z;
                accel_xyz_counts(&x, &y, &z);
                now = pov_now();
                toys_sense(now, x * g, y * g, z * g, g_settings.mode == MODE_BURST);
                if (g_settings.mode != MODE_RAIN && g_settings.mode != MODE_TWINKLE && toys_motion_hot())
                    g_track.last_motion = now;
                t_rd = now;
            }
            now = pov_now();
            if (g_settings.mode == MODE_RAIN) {
                toys_rain(now, fade);
                leds_fade(fade);
                shown = -1;
            } else if (g_settings.mode == MODE_TWINKLE) {
                toys_twinkle(now, fade);
                leds_fade(fade);
                shown = -1;
            } else if (g_settings.mode == MODE_BURST) {
                toys_burst(now, fade);
                leds_fade(fade);
                shown = -1;
            } else {
                int mask = (g_settings.mode == MODE_BALL)
                    ? toys_ball(now, g_settings.bounce, g_settings.gravity)
                    : toys_liquid(now, g_settings.gravity, g_settings.viscosity);
                if (mask != shown) {
                    leds_put((uint32_t)mask);
                    shown = mask;
                }
                if (!toys_at_rest()) t_toy_moving = now;
            }
        }

        now = pov_now();
        /* Nothing else notices the chip dropping out of run mode, and a cane
         * that gets no samples never swings and never times out into sleep. */
        if (!g_settings.fault && !shipped && !g_track.locked && now - t_mode_check >= RUN_MODE_CHECK_S) {
            t_mode_check = now;
            if (!accel_run_mode_ok()) {
                char was[24] = "";
                accel_dump(was);
                int fixed = accel_run_mode();
                const char *res = fixed ? "Restored." : "Could not restore it.";
                if (mode_events++ < 3)
                    pov_event("PROBLEM: accel left run mode, regs=%s %s", was, res);
                else
                    pov_log("POV> PROBLEM: accel left run mode, regs=%s %s", was, res);
                t_rd = pov_now();
            }
        }

        now = pov_now();
        if (!g_settings.fault && !shipped && g_settings.sleep_on) {
            int timed_out;
            if (g_settings.mode == MODE_RAIN || g_settings.mode == MODE_TWINKLE)
                timed_out = now - awake_since > g_settings.play_s;
            else if (g_settings.mode == MODE_BURST) {
                if (toys_burst_busy()) sleep_fail_until = -1.0;
                timed_out = !toys_burst_busy();
            } else {
                double idle = now - g_track.last_motion;
                timed_out = idle > g_settings.sleep_s;
                /* The ball and liquid keep moving after the cane stops, so wait for them too. */
                if (timed_out && (g_settings.mode == MODE_BALL || g_settings.mode == MODE_LIQUID))
                    timed_out = now - t_toy_moving > g_settings.sleep_s ||
                                idle > fmax(TOY_SETTLE_MAX_S, g_settings.sleep_s);
            }
            /* A PC that has the drive mounted holds the rail up, so a sleep could only black the LEDs out. */
            if (timed_out && now >= sleep_fail_until && !usb_host_connected()) {
                events_save(1);
                int rc = sleep_enter(g_settings.wake_g);
                if (rc != 0) sleep_fail_until = pov_now() + 30.0;
                /* -1 and -2 are the chip refusing to arm. -3 is the rail not
                 * dropping, which is normal on USB. */
                if (rc == -3 && !usb_host_connected()) {
                    /* No PC, yet the rail held through the whole release: on battery that is a failed sleep. */
                    int src = accel_read(0x31);
                    if (rail_holds++ < 3)
                        pov_event("PROBLEM: rail held after release, no PC (src=0x%02x mot=%.2f)", src, toys_lively());
                    sleep_fails = 0;
                } else if (rc == -1 || rc == -2) {
                    sleep_fails++;
                    pov_event("PROBLEM: sleep refused (%s %s), %d in a row", rc == -1 ? "latched" : "not armed", sleep_why(), sleep_fails);
                } else {
                    sleep_fails = 0;
                }
                if (sleep_fails >= SLEEP_FAILS_BEFORE_REBOOT && !usb_host_connected()) {
                    pov_log("POV> PROBLEM: sleep failed %d times in a row. Rebooting.", sleep_fails);
                    pov_log_flush();
                    events_save(1);
                    watchdog_hw->scratch[0] = SLEEP_FAIL_MAGIC;
                    watchdog_reboot(0, 0, 10);
                    while (1) tight_loop_contents();
                }
                now = pov_now();
                awake_since = now;
                /* A refusal means the cane was moving, so the swing it was tracking is still good. */
                if (rc != -1) {
                    memset(&g_track, 0, sizeof g_track);
                    tracker_init(&g_track, &g_settings, &g_frames, now, bias, g);
                }
                toys_reset(now);
                t_toy_moving = now;
                if (g_settings.sleep_on) wake_int_setup(g_settings.wake_g);
                t_rd = now;
                shown = -1;
            }
        }

        if (flash_disk_host_idle(500)) {
            pov_log("POV> files changed, loading them");
            if (storage_load(&g_loaded)) {
                if (g_loaded.bootsel) enter_bootloader();
                apply_files();
            }
            int now_off = !g_settings.fault && g_settings.mode == MODE_OFF;
            if (shipped && !now_off) {
                stay_awake_set(1);
                accel_unpark_bus();
                accel_run_mode();
                shipped = 0;
            }
            now = pov_now();
            if (!now_off) g_ok = measure_gravity(&g, &bias);
            awake_since = now;
            memset(&g_track, 0, sizeof g_track);
            tracker_init(&g_track, &g_settings, &g_frames, now, bias, g);
            toys_reset(now);
            t_toy_moving = now;
            if (now_off) {
                if (!shipped) ship_enter();
                shipped = 1;
            } else if (!g_settings.fault && g_settings.mode == MODE_BURST) {
                toys_fire_burst(now);
            }
            if (!g_settings.fault && !shipped && g_settings.sleep_on) wake_int_setup(g_settings.wake_g);
            t_rd = pov_now();
            shown = -1;
        }
    }
}
