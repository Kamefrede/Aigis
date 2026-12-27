/* The audio mixer's deterministic math: the few non-trivial functions the mixer needs, with a specification that does not
 * depend on the host's libm.
 *
 * glibc, i686 mingw, x86_64 mingw and Wine's ucrtbase return different last bits for pow / tanhf of the same arguments
 * (docs/p3/bug-classes.md: pow(10, -624/200.0) differs between the two mingw libms). Everything here is either a table of correctly rounded
 * constants (tools/p4snd_detmath_table.py writes it with exact arithmetic) or plain IEEE double arithmetic (+ - * /) in a fixed order, which is the
 * same on every target the port builds for (SSE2 / AArch64, -ffp-contract=off, no x87 extended precision; tools/check_no_fma.py guards the flag).
 * The table lookups have no rounding at all.
 *
 * tools/p4snd_detmath_test.c runs the functions over their whole domains and prints a hash: equal on Linux i386, Linux x86-64, win32 and win64. */
#ifndef P4PC_P4SND_DETMATH_H
#define P4PC_P4SND_DETMATH_H

#include <stdint.h>

/* The amplitude of a CRI volume in 1/10 dB units (-960 and below is silence): 10^(vol_db10 / 200) for -959..0, the double nearest the exact value; 0 at or
 * below -960; vol_db10 above 0 is treated as 0. */
double p4snd_db10_amp(int32_t vol_db10);

/* The mixer's output limiter (declared in p4snd.h): the tanh knee of p4snd_mixer.c, with a tanh that is the same on every host. */

#endif
