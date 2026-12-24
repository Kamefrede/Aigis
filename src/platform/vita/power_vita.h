/* The clocks and the power state of a development run on hardware (docs/platform/diagnostics.md, "PS Vita development diagnostics"):
 *   P3VITA_CLOCKS=arm,bus,gpu,xbar in env.txt sets those clocks in MHz at the start (0 or a missing value leaves one as it is) and logs them before and after;
 *   P3VITA_DIAG=powertick calls sceKernelPowerTick once a second, so a run with no input does not reach auto-suspend.
 *   P3VITA_GAME_CORE=0 (or 1, 2, or several, as 02) keeps the game thread to those user cores; unset, the kernel runs it on any.
 * Without them only p3vita_power_movie_tick runs. */
#ifndef P4PC_VITA_POWER_VITA_H
#define P4PC_VITA_POWER_VITA_H

#include <stddef.h>

void p3vita_power_start(void);

/* Called for each frame a movie is asked for: a player watching one presses nothing, so it holds off auto-suspend and the dimming of the screen, as
 * video players do. Menus, fields and battles let the console suspend, and so does a movie that loops until a button is pressed. */
void p3vita_power_movie_tick(void);

/* "arm=333 bus=222 gpu=111 xbar=166 battery=80% battery-temp=31.20C": the clocks in MHz and the battery now. */
void p3vita_power_context(char *out, size_t size);

#endif
