/* The unit of ee_sqrt_inline_test.c, compiled through tools/ee_float_cc.py: the root as a builtin, through the helper a rewritten sqrt.s calls, and as
 * the game's units spell it (sqrtf, renamed by libc_rename.h). */
#include "p4pc/libc_rename.h"

float sqrt_unit(float a);
float sqrt_unit_helper(float a);
float sqrt_unit_game(float a);

float sqrt_unit(float a) { return __builtin_sqrtf(a); }
float sqrt_unit_helper(float a) { return p4pc_ee_sqrt(a); }
float sqrt_unit_game(float a) { return sqrtf(a); }
