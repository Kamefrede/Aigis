/* Practice speed for real-time play (src/platform/kernel_thread.c), driven by the mod services'
 * p4.pace (src/platform/mods/game_services.c). Kept out of p4pc/platform.h so translated units
 * never see it. Rates are in quarters: 1 = 0.25x, 2 = 0.5x, 4 = 1x, 8 = 2x, 16 = 4x. */
#ifndef P4PC_PACE_H
#define P4PC_PACE_H

#include <stdint.h>

/* Takes the rate at the next VBLANK. -1 on a virtual clock (P4PC_VIRTUAL_CLOCK, P4PC_TURBO,
 * lockstep), whose time is the run's own. */
int p4pc_pace_request(unsigned quarters);
/* A virtual-clock run (P4PC_TURBO) plays on from here as a player run does: the scheduler clock stays the virtual one, carried
 * (P4PC_PACING=carry), so each timer is served no earlier than its host instant. The game's timeline is unchanged; only the host
 * waits for it. The VBLANK audio hook keeps running, so the audio hash still covers the whole run. A no-op on a real-time run. */
void p4pc_pace_from_measure(void);
/* The rate in force; 4 when no pace was ever applied. */
unsigned p4pc_pace_effective(void);
/* Called at the VBLANK that changes whether the rate is other than 1x; p4pc_platform_init installs
 * p4snd_set_frame_driven, so paced audio advances per VBLANK period with its output muted. */
extern void (*p4pc_pace_audio_hook)(int frame_driven);
/* Observer of each flip of a real-time run (the Android scheduling hooks, src/platform/android/android_main.c): `work_ns` is the host time since the last flip
 * that the game thread was not waiting for a timer, i.e. the work the flip took. Called on the game thread; NULL, and never called, elsewhere. */
extern void (*p4pc_flip_observer)(unsigned flip, uint64_t work_ns);
/* Set by the flip observer while the frames are close to the 60 Hz tick (p4pc/clock_hold.h): the waits for the next tick are spun rather than slept, to keep the CPU clock up. */
extern volatile int p4pc_clock_hold;
/* The device's thermal status (Android's AThermal scale: 0 none, 1 light, 2 moderate, 3 severe, 4 and up critical): with dynamic resolution on it lowers the GPU
 * budget the controller keeps (src/render/p4gl_context.c); a no-op while the resolution is not dynamic. Game thread only. */
void p4gl_dynres_thermal(unsigned status);
/* Test seam, NULL in play: the host clock and sleep of carried frame pacing (P4PC_PACING=carry). tests/kernel_threads_test.c. */
extern uint64_t (*p4pc_kt_host_now)(void);
extern void (*p4pc_kt_host_sleep)(uint64_t ns);

#endif
