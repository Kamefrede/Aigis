/* VitaSDK's newlib is built without C99 printf formats: "%zu", "%zx", "%td" and "%jd" print literally. The link wraps the printf family (cmake/vita-link.cmake) and these
 * wrappers rewrite the three length modifiers for this 32-bit target, where size_t and ptrdiff_t are as wide as int and intmax_t is long long. The game code keeps its
 * portable formats. clang also turns a printf with no floating-point argument into iprintf and its siblings (the integer-only forms), which are wrapped the same way.
 *
 * The wrappers hand newlib the calling thread's reentrancy struct. VitaSDK builds its libc with __DYNAMIC_REENT__ (one struct per thread, from __getreent),
 * but its installed sys/config.h does not define it, so _REENT in code built against the headers is _impure_ptr, one struct for the whole process. Float
 * formatting keeps its Bigint freelist in that struct, and two threads formatting floats at once corrupted it (#65). The headers declare __getreent only
 * with __DYNAMIC_REENT__, which defining here would be too late for: every file has stdio.h through the forced p4pc/compat.h. */
#include <reent.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

struct _reent *__getreent(void);

static void rewrite(const char *format, char *out)
{
    for (; *format != '\0'; format++) {
        *out++ = *format;
        if (*format != '%') {
            continue;
        }
        if (format[1] == '%') {
            *out++ = *++format;
            continue;
        }
        while (format[1] != '\0' && strchr("-+ #0123456789.*", format[1]) != NULL) {
            *out++ = *++format;
        }
        if (format[1] == 'z' || format[1] == 't') {
            format++;
        } else if (format[1] == 'j') {
            format++;
            *out++ = 'l';
            *out++ = 'l';
        }
    }
    *out = '\0';
}

#define WITH_REWRITTEN(format, call)                                                                                                                                    \
    char fixed[2 * strlen(format) + 1];                                                                                                                                 \
    rewrite(format, fixed);                                                                                                                                             \
    return call

int __wrap_vprintf(const char *format, va_list args) { WITH_REWRITTEN(format, _vprintf_r(__getreent(), fixed, args)); }
int __wrap_vfprintf(FILE *stream, const char *format, va_list args) { WITH_REWRITTEN(format, _vfprintf_r(__getreent(), stream, fixed, args)); }
int __wrap_vsprintf(char *out, const char *format, va_list args) { WITH_REWRITTEN(format, _vsprintf_r(__getreent(), out, fixed, args)); }
int __wrap_vsnprintf(char *out, size_t size, const char *format, va_list args) { WITH_REWRITTEN(format, _vsnprintf_r(__getreent(), out, size, fixed, args)); }

#define WRAP_VARIADIC(name, params, call)                                                                                                                               \
    int name params                                                                                                                                                     \
    {                                                                                                                                                                   \
        va_list args;                                                                                                                                                   \
        int written;                                                                                                                                                    \
        va_start(args, format);                                                                                                                                         \
        written = call;                                                                                                                                                 \
        va_end(args);                                                                                                                                                   \
        return written;                                                                                                                                                 \
    }

WRAP_VARIADIC(__wrap_printf, (const char *format, ...), __wrap_vprintf(format, args))
WRAP_VARIADIC(__wrap_iprintf, (const char *format, ...), __wrap_vprintf(format, args))
WRAP_VARIADIC(__wrap_fprintf, (FILE * stream, const char *format, ...), __wrap_vfprintf(stream, format, args))
WRAP_VARIADIC(__wrap_fiprintf, (FILE * stream, const char *format, ...), __wrap_vfprintf(stream, format, args))
WRAP_VARIADIC(__wrap_sprintf, (char *out, const char *format, ...), __wrap_vsprintf(out, format, args))
WRAP_VARIADIC(__wrap_siprintf, (char *out, const char *format, ...), __wrap_vsprintf(out, format, args))
WRAP_VARIADIC(__wrap_snprintf, (char *out, size_t size, const char *format, ...), __wrap_vsnprintf(out, size, format, args))
WRAP_VARIADIC(__wrap_sniprintf, (char *out, size_t size, const char *format, ...), __wrap_vsnprintf(out, size, format, args))
