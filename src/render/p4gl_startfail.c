/* The message window of a renderer that could not start (p4gl_startfail.h). Plain words for the player; the technical line under them
 * is for a report. No OpenGL of the renderer is used here: it may not exist. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "../platform/config/p4cfg.h"
#include "../platform/config/p4iso.h"
#include "p4gl_startfail.h"

#define ISSUES "https://github.com/Raikaru/Orpheus/issues"

static int sShown;

static void add(char *out, size_t cap, const char *text)
{
    const size_t n = strlen(out);

    if (n + 1 < cap) {
        snprintf(out + n, cap - n, "%s", text);
    }
}

#ifdef _WIN32
/* The driver's version from the adapter's registry key (advapi32 by name: the release package imports no more than kernel32, user32 and the C runtime). */
static void driver_version(const char *deviceKey, char *out, size_t cap)
{
    static const char kPrefix[] = "\\Registry\\Machine\\";
    typedef LONG(WINAPI * RegGet)(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    HMODULE advapi;
    RegGet get;
    DWORD size = (DWORD)cap;

    out[0] = '\0';
    if (_strnicmp(deviceKey, kPrefix, sizeof kPrefix - 1) != 0) {
        return;
    }
    advapi = LoadLibraryA("advapi32.dll");
    if (advapi == NULL) {
        return;
    }
    get = (RegGet)(void (*)(void))GetProcAddress(advapi, "RegGetValueA");
    if (get == NULL || get(HKEY_LOCAL_MACHINE, deviceKey + sizeof kPrefix - 1, "DriverVersion", 2 /* RRF_RT_REG_SZ */, NULL, out, &size) != ERROR_SUCCESS) {
        out[0] = '\0';
    }
    FreeLibrary(advapi);
}

static int sAmd; /* one of the adapters is AMD's (PCI vendor 1002), for the hint about its last driver for old chips */

/* The display adapters Windows names, each with its driver's version: "AMD Radeon(TM) R7 Graphics (driver 27.20.20913.2000)". */
static void adapters(char *out, size_t cap)
{
    DISPLAY_DEVICEA dev;
    char line[256], version[64], seen[512] = "";

    out[0] = '\0';
    memset(&dev, 0, sizeof dev);
    dev.cb = sizeof dev;
    for (DWORD i = 0; i < 16 && EnumDisplayDevicesA(NULL, i, &dev, 0); i++) {
        sAmd |= strstr(dev.DeviceID, "VEN_1002") != NULL;
        if (dev.DeviceString[0] != '\0' && strstr(seen, dev.DeviceString) == NULL) {
            driver_version(dev.DeviceKey, version, sizeof version);
            snprintf(line, sizeof line, "%s%s%s%s%s", out[0] != '\0' ? "; " : "", dev.DeviceString, version[0] != '\0' ? " (driver " : "", version,
                     version[0] != '\0' ? ")" : "");
            add(out, cap, line);
            add(seen, sizeof seen, dev.DeviceString);
            add(seen, sizeof seen, "\n");
        }
    }
}
#endif

void p4gl_log_adapters(void)
{
#ifdef _WIN32
    char graphics[700];

    adapters(graphics, sizeof graphics);
    if (graphics[0] != '\0') {
        fprintf(stderr, "p4gl: display adapter: %s\n", graphics);
    }
#endif
}

/* What the driver does offer, asked with a plain window and context of its own (no version asked for): "GDI Generic, OpenGL 1.1.0". */
static void offered(char *out, size_t cap)
{
    typedef const unsigned char *(
#ifdef _WIN32
        APIENTRY
#endif
        *GetString)(unsigned);
    SDL_Window *window;
    SDL_GLContext context;

    out[0] = '\0';
    SDL_GL_ResetAttributes();
    window = SDL_CreateWindow("Orpheus", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (window == NULL) {
        return;
    }
    context = SDL_GL_CreateContext(window);
    if (context != NULL) {
        GetString get = (GetString)SDL_GL_GetProcAddress("glGetString");

        if (get != NULL && SDL_GL_MakeCurrent(window, context)) {
            const unsigned char *renderer = get(0x1F01u /* GL_RENDERER */), *version = get(0x1F02u /* GL_VERSION */);

            if (renderer != NULL && version != NULL) {
                snprintf(out, cap, "%s, OpenGL %s", (const char *)renderer, (const char *)version);
            }
            SDL_GL_MakeCurrent(window, NULL);
        }
        SDL_GL_DestroyContext(context);
    }
    SDL_DestroyWindow(window);
}

static const char *what_is_wrong(P4GlStartFail why)
{
    switch (why) {
    case P4GL_FAIL_DISPLAY:
        return "Orpheus could not open a window on this computer's display.";
    case P4GL_FAIL_SURFACE:
        return "Your graphics driver could not make the picture Orpheus draws into.";
    case P4GL_FAIL_SHADERS:
        return "Your graphics driver refused one of the programs Orpheus draws with.";
    default:
        return "Your graphics driver doesn't offer the OpenGL version Orpheus needs (OpenGL 3.3, or OpenGL ES 3.0).";
    }
}

/* amd: one of the adapters is AMD's: the last driver of its older chips has a name of its own. */
static const char *what_helps(P4GlStartFail why, int amd)
{
    if (why == P4GL_FAIL_DISPLAY) {
#ifdef _WIN32
        return "1. Start the game on the computer itself, signed in to the desktop.\n2. Restart the computer and try again.";
#else
        return "1. Start the game from the desktop (an X11 or Wayland session), not from a text console or a remote shell.\n"
               "2. On a small installation, install the X11 or Wayland libraries listed in QUICKSTART.txt.";
#endif
    }
    if (why == P4GL_FAIL_SURFACE) {
        return "1. Write resolution = scale:1 under [video] in orpheus.ini (beside the log) and start the game again.\n2. Update your graphics driver.";
    }
#ifdef _WIN32
    if (amd) {
        return "1. Install the graphics driver from AMD, then restart the computer. For older AMD graphics that is \"AMD Software: Adrenalin Edition 22.6.1 Legacy\".\n"
               "2. If there is no driver for your card: Microsoft's free \"OpenCL, OpenGL, and Vulkan Compatibility Pack\" from the Microsoft Store may help (the game can be slow with it).";
    }
    return "1. Install the graphics driver from your card's maker (AMD, Intel or NVIDIA), then restart the computer.\n"
           "2. If there is no driver for your card: Microsoft's free \"OpenCL, OpenGL, and Vulkan Compatibility Pack\" from the Microsoft Store may help (the game can be slow with it).";
#else
    (void)amd;
    return "1. Install or update your graphics driver (Mesa for AMD and Intel, NVIDIA's own for NVIDIA cards), then restart the computer.\n"
           "2. \"glxinfo -B\" (package mesa-utils) shows the OpenGL version your system offers: it has to be 3.3 or newer.";
#endif
}

/* The path as the player can type it, and short enough for the window: a message box breaks lines at spaces only, and cut the end of
 * "C:\\Users\\...\\orpheus.log" off. */
static const char *short_path(const char *path)
{
    static char out[1100];
#ifdef _WIN32
    const char *base = getenv("APPDATA"), *name = "%APPDATA%";
#else
    const char *base = getenv("HOME"), *name = "~";
#endif
    const size_t n = base != NULL ? strlen(base) : 0;

    if (n > 1 && strncmp(path, base, n) == 0 && (path[n] == '/' || path[n] == '\\')) {
        snprintf(out, sizeof out, "%s%s", name, path + n);
        return out;
    }
    return path;
}

void p4gl_start_failed(P4GlStartFail why, const char *detail)
{
    static char text[3000];
    char graphics[700] = "", gl[300] = "";
    const char *log, *wrong, *helps;
    int amd = 0;

    if (why != P4GL_FAIL_DISPLAY) {
#ifdef _WIN32
        adapters(graphics, sizeof graphics);
        amd = sAmd;
#endif
        offered(gl, sizeof gl);
    }
    wrong = what_is_wrong(why);
    helps = what_helps(why, amd);
    fprintf(stderr, "p4gl: the renderer cannot start: %s%s%s\n", wrong, detail != NULL && detail[0] != '\0' ? " Reason: " : "", detail != NULL ? detail : "");
    if (graphics[0] != '\0') {
        fprintf(stderr, "p4gl: display adapter: %s\n", graphics);
    }
    if (gl[0] != '\0') {
        fprintf(stderr, "p4gl: the driver offers: %s\n", gl);
    }
    if (sShown || !p4cfg_player_run()) {
        return;
    }
    sShown = 1;
    /* the card's name: Windows' adapters, else what the driver calls itself */
    if (graphics[0] == '\0') {
        snprintf(graphics, sizeof graphics, "%s", gl);
    }
    snprintf(text, sizeof text, "%s\n", wrong);
    if (graphics[0] != '\0') {
        add(text, sizeof text, "\nGraphics card: ");
        add(text, sizeof text, graphics);
        add(text, sizeof text, "\n");
    }
    add(text, sizeof text, "\nWhat helps:\n");
    add(text, sizeof text, helps);
    log = p4iso_log_path();
    if (log != NULL) {
        add(text, sizeof text, "\n\nThe log, for a report at " ISSUES ":\n");
        add(text, sizeof text, short_path(log));
    }
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Persona 3 FES", text, NULL)) {
        fprintf(stderr, "p4gl: the message window could not be shown: %s\n", SDL_GetError());
#ifdef _WIN32
        MessageBoxA(NULL, text, "Persona 3 FES", MB_OK | MB_ICONERROR);
#endif
    }
}

void p4gl_core_program_failed(const char *what)
{
    char detail[200];

    if (!p4cfg_player_run()) {
        return;
    }
    snprintf(detail, sizeof detail, "the %s program", what);
    p4gl_start_failed(P4GL_FAIL_SHADERS, detail);
    exit(1);
}
