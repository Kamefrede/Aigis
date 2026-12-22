/* The unit of ee_div_inline_test.c, compiled through tools/ee_float_cc.py: each division is written as the game's code has it. */
float div_unit(float a, float b);
float div_unit_by_30(float a);
float div_unit_by_16(float a);
unsigned frames_unit(float time, float frame_duration);

float div_unit(float a, float b) { return a / b; }
float div_unit_by_30(float a) { return a / 30.0f; }
float div_unit_by_16(float a) { return a / 16.0f; }
unsigned frames_unit(float time, float frame_duration) { return (unsigned)(time / frame_duration); }
