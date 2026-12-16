/* The native float operations of include/p4pc/native_float.h (P4_EE_FLOAT=OFF) that may call the host libm. */
#include <math.h>

float p4pc_native_sqrt(float a) { return sqrtf(a); }
float p4pc_native_rsqrt(float a, float b) { return a / sqrtf(b); }
double p4pc_native_dsqrt(double x) { return sqrt(x); }
double p4pc_native_pow(double x, double y) { return pow(x, y); }
double p4pc_native_log(double x) { return log(x); }
double p4pc_native_log10(double x) { return log10(x); }
double p4pc_native_acos(double x) { return acos(x); }
