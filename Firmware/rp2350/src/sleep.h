#pragma once

extern volatile int g_woke_from_pstate;

int wake_threshold(double wake_g);
double wake_g_actual(double wake_g);
void wake_int_setup(double wake_g);
int wake_arm(void);
/* Does not return when the chip actually powers down. */
int sleep_enter(double wake_g);
/* Why the last sleep_enter refused: the register and value, or the interrupt source. */
const char *sleep_why(void);
/* Called with the outcome before the rail is released, or on giving up. bad lists try, step, register, wanted and got for each miss. */
extern void (*g_sleep_note)(int attempts, int ok, const char *bad);
/* Hold INT2 high and leave keep-awake released. On USB the cane stays up. */
void ship_enter(void);
#ifdef POV_BENCH
int sleep_bench_ms(int ms);
#endif
int sleep_woke(void);
int sleep_was_instant(void);
