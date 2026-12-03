#pragma once

#define N_LED 20

void toys_reset(double now);
void toys_sense(double now, double gx, double gy, double gz, int burst_mode);
int toys_motion_hot(void);
float toys_lively(void);
int toys_at_rest(void);
void toys_fire_burst(double now);
int toys_burst_busy(void);
int toys_ball(double now, double bounce, double gravity);
int toys_liquid(double now, double gravity, double viscosity);
void toys_rain(double now, float lv[N_LED]);
void toys_twinkle(double now, float lv[N_LED]);
void toys_burst(double now, float lv[N_LED]);
