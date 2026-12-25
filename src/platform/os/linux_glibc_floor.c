/* The Linux release's floor is glibc 2.35 (Ubuntu 22.04, Linux Mint 21). The build image's glibc is newer, and its libm gives fmod and
 * fmodf a new symbol version (GLIBC_2.38: the same results, only the old SVID error handling is gone), so a program that names them
 * does not start on an older system. p3pc is linked with --wrap=fmod,--wrap=fmodf (cmake/p3/900-link.cmake), which sends every call to
 * the version every glibc has had. tools/p3/release/package.sh refuses a package that asks for a newer glibc than the floor. */
#include <math.h>

#if defined(__linux__) && !defined(__ANDROID__) && defined(__GLIBC__)

#if defined(__x86_64__)
#define P4_LIBM_BASE "GLIBC_2.2.5"
#elif defined(__i386__)
#define P4_LIBM_BASE "GLIBC_2.0"
#elif defined(__aarch64__)
#define P4_LIBM_BASE "GLIBC_2.17"
#endif

double p4_libm_fmod(double x, double y);
float p4_libm_fmodf(float x, float y);
__asm__(".symver p4_libm_fmod, fmod@" P4_LIBM_BASE);
__asm__(".symver p4_libm_fmodf, fmodf@" P4_LIBM_BASE);

double __wrap_fmod(double x, double y);
float __wrap_fmodf(float x, float y);

double __wrap_fmod(double x, double y)
{
    return p4_libm_fmod(x, y);
}

float __wrap_fmodf(float x, float y)
{
    return p4_libm_fmodf(x, y);
}

#else

typedef int p4_linux_glibc_floor_unused; /* (a translation unit must declare something) */

#endif
