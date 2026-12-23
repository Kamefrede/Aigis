/* The unit of ee_sqrt_inline_test.c, compiled through tools/ee_float_cc.py: the root as the game's code has it, and through the helper a rewritten sqrt.s calls. */
#include "p4pc/compat.h"

float sqrt_unit(float a);
float sqrt_unit_helper(float a);

float sqrt_unit(float a) { return __builtin_sqrtf(a); }
float sqrt_unit_helper(float a) { return p4pc_ee_sqrt(a); }
