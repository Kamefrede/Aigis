/* Why the renderer could not start, said to the player (GitHub issue #10: the game closed with a line in a log nobody reads): what is
 * wrong, what helps, what the computer's graphics are and where the log is, in one message window. */
#ifndef P4PC_RENDER_P4GL_STARTFAIL_H
#define P4PC_RENDER_P4GL_STARTFAIL_H

typedef enum {
    P4GL_FAIL_NONE,
    P4GL_FAIL_DISPLAY,   /* SDL's video subsystem did not start: no display to open a window on */
    P4GL_FAIL_WINDOW,    /* no window for OpenGL: the driver offers neither OpenGL ES 3.0 nor desktop OpenGL 3.3 */
    P4GL_FAIL_CONTEXT,   /* a window, but no OpenGL context in it */
    P4GL_FAIL_FUNCTIONS, /* a context without functions the renderer calls */
    P4GL_FAIL_SURFACE,   /* the picture the game is drawn into could not be made */
    P4GL_FAIL_SHADERS    /* the driver refused one of the renderer's own programs */
} P4GlStartFail;

/* One log line at every start of the renderer: the display adapters and their drivers' versions (Windows; a report then names them). */
void p4gl_log_adapters(void);

/* Logs the reason and, in a player run, shows the message window (once). detail: the system's or SDL's own words, may be NULL. */
void p4gl_start_failed(P4GlStartFail why, const char *detail);

/* A program the game cannot draw without was refused (what: its name). In a player run: the message window, then the end of the run
 * (nothing would be seen); unattended runs go on as before, with the compiler's lines in their log. */
void p4gl_core_program_failed(const char *what);

#endif
