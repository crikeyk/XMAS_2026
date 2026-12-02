/* Replay one captured swing through the firmware tracker.
 * stdout: N, HALF, then "C <seconds> <column>" whenever the column changes.
 * column -1 means the LEDs are dark. */
#include "content.h"
#include "tracker.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int load_csv(const char *path, double **t_out, double **x_out, double **y_out, double **z_out,
                    int *n_out, double *g_out) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    double g = 0.007614;
    int cap = 0, n = 0;
    double *t = NULL, *x = NULL, *y = NULL, *z = NULL;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') {
            char *mg = strstr(line, "mg=");
            if (mg) g = strtod(mg + 3, NULL) / 1000.0;
            continue;
        }
        if (line[0] == 't') continue;
        double ms, xv, yv, zv, a;
        if (sscanf(line, "%lf,%lf,%lf,%lf,%lf", &ms, &xv, &yv, &zv, &a) != 5) continue;
        (void)a;
        if (n >= cap) {
            cap = cap ? cap * 2 : 4096;
            t = realloc(t, (size_t)cap * sizeof *t);
            x = realloc(x, (size_t)cap * sizeof *x);
            y = realloc(y, (size_t)cap * sizeof *y);
            z = realloc(z, (size_t)cap * sizeof *z);
        }
        t[n] = ms / 1000.0;
        x[n] = xv * g;
        y[n] = yv * g;
        z[n] = zv * g;
        n++;
    }
    fclose(f);
    *t_out = t;
    *x_out = x;
    *y_out = y;
    *z_out = z;
    *n_out = n;
    *g_out = g;
    return n > 10;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: host_replay message.txt swing.csv [handover]\n");
        return 2;
    }
    FILE *mf = fopen(argv[1], "r");
    if (!mf) return 2;
    char message[512];
    size_t got = fread(message, 1, sizeof message - 1, mf);
    fclose(mf);
    message[got] = 0;

    double *ts, *xs, *ys, *zs, g;
    int n = 0;
    if (!load_csv(argv[2], &ts, &xs, &ys, &zs, &n, &g)) {
        fprintf(stderr, "could not read %s\n", argv[2]);
        return 2;
    }
    int handover = argc > 3 ? atoi(argv[3]) : 0;
    (void)handover;
    double max_x = 0;
    for (int i = 0; i < n; i++) if (fabs(xs[i]) > max_x) max_x = fabs(xs[i]);
    fprintf(stderr, "samples %d g %.6f max|x| %.2f t0 %.3f t1 %.3f\n", n, g, max_x, ts[0], ts[n - 1]);

    Settings s;
    memset(&s, 0, sizeof s);
    settings_defaults(&s);
    Frames fr;
    frames_build(&s, message, NULL, 0, &fr);
    Tracker tr;
    memset(&tr, 0, sizeof tr);
    tracker_init(&tr, &s, &fr, ts[0], 0.0, g);
    if (argc > 5) tr.shift_s = atof(argv[5]) / 1000.0;

    int fi = 0;
    printf("N %d\nHALF %.6f\n", fr.n[fi], fr.half[fi]);
    int last_col = -2;
    double grid = 0.0005;
    for (int i = 0; i < n; i++) {
        tracker_on_sample(&tr, ts[i], xs[i]);
        double t_end = (i + 1 < n) ? ts[i + 1] : ts[i] + grid;
        for (double now = ts[i]; now < t_end - 1e-9; now += grid) {
            tracker_mask(&tr, now, 0);
            if (tr.last_col != last_col) {
                printf("C %.6f %d\n", now, tr.last_col);
                last_col = tr.last_col;
            }
        }
    }
    fprintf(stderr, "locks %d reacq %d out %d odd %d cols %d skips %d xmax %.2f pk %.2f d %d\n",
            tr.n_locks, tr.n_reacq, tr.n_out, tr.n_odd, tr.n_cols, tr.n_skips, tr.xmax, tr.pk, tr.d);
    free(ts);
    free(xs);
    free(ys);
    free(zs);
    return 0;
}
