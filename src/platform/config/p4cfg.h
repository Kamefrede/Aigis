/* The player's settings (docs/platform/settings.md).
 *
 * A plain INI file, `orpheus.ini`, in RecompLauncher's {data} folder when it started the game (RECOMPLAUNCHER_DATA, p4cfg_pref_dir), else in the
 * platform's per-user data folder (SDL_GetPrefPath("Orpheus", "Persona3FES"): %APPDATA% on Windows, ~/.local/share on
 * Linux, ~/Library/Application Support on macOS, the app's files directory on Android and iOS), or the file named by P4PC_CONFIG (P4PC_CONFIG=none: no file at all,
 * which is how the tests run). Every setting has a built-in default that keeps the renderer gates exact (a 640x448 window drawn directly, scale 1, no
 * file), and an environment variable that overrides the file, so a test or a launch script never depends on what a player saved.
 *
 * Keys are "section.name" (`[video]` + `resolution` is "video.resolution"); a key the table below names has its environment variable, the others (the
 * key and button bindings, "input.kb.cross") are file only. Values are text; p4cfg_int and p4cfg_float parse them, with the default for a
 * missing or malformed one.
 *
 * First run of a player (no test switch in the environment, p4cfg_player_run): the file is written with the defaults of a player (p4cfg_template), so that the
 * settings can be found and edited. */
/* P4CFG_CONSOLE retains this module's shared parser/read/key state without SDL
 * preference, settings-write or video APIs. Its console entry point must select
 * an explicit P4PC_CONFIG path or "none" before calling the read APIs. */
#ifndef P4PC_PLATFORM_CONFIG_P4CFG_H
#define P4PC_PLATFORM_CONFIG_P4CFG_H

#include <stddef.h>
#include <stdint.h>

#ifndef P4CFG_CONSOLE
/* The folder for everything the game writes for the player (orpheus.ini, the logs, the memory card, the disc's boot file), with a trailing
 * separator, to be freed with SDL_free: RECOMPLAUNCHER_DATA when RecompLauncher started the game (its {data} folder, made if missing), else the
 * per-user folder SDL_GetPrefPath("Orpheus", "Persona3FES"). NULL when neither is available. */
char *p4cfg_pref_dir(void);
#endif

/* Finds and parses the file (once; later calls do nothing). Safe to call from any thread before the game starts. */
void p4cfg_load(void);
/* The same, but never creates the file (`p3pc --orpheus-mods check|plan` inspects and writes nothing). */
void p4cfg_load_readonly(void);
/* Startup-only, after owning the actual settings-directory lease and before
 * consumers retain values. Re-read the SAME existing file; no path reselection
 * or file creation. Invalidates borrowed values only on success.0/-1. */
int p4cfg_refresh_startup(void);

/* The value of `key`: its environment variable if set and not empty, else the file's, else NULL. */
const char *p4cfg_get(const char *key);
int p4cfg_int(const char *key, int def);
double p4cfg_float(const char *key, double def);
const char *p4cfg_str(const char *key, const char *def);

/* Private Golden HCA key, entered only in [golden] hca_key as 1..16 hex digits
 * (optional 0x prefix). 1 present, 0 empty/zero, -1 invalid; never a diagnostic
 * string. Generic getters return "[redacted]" for a nonempty private key. */
int p4cfg_hca_key(uint64_t *key);

/* The file in use, or NULL (none found, or P4PC_CONFIG=none). */
const char *p4cfg_path(void);

/* 1 for a run a person plays (no test, harness, capture or headless switch in the environment); the first such run writes the file. */
int p4cfg_player_run(void);

/* The video.resolution of a run that names none (no file entry, no P4PC_RESOLUTION): NULL (the original size, scale:1, which the gates measure) unless the run
 * is a player's; a player gets "native:N", native up to N times the original (N differs for a computer and a phone). */
const char *p4cfg_default_resolution(int player, int device);

/* native:N (cap > 0) limits the storage of the fitted drawable (*w x *h) to cap times the original, 448 high and baseWidth (640, or 853 at 16:9) wide, per axis; the
 * blit stretches it back over the fitted rectangle. cap 0 leaves it alone. */
void p4cfg_cap_native(int cap, unsigned baseWidth, unsigned *w, unsigned *h);

/* The text of a new file: every key, with the player defaults and a comment each. */
const char *p4cfg_template(void);

/* Cached video policy (invalidated by a settings write). Resolution chooses exact
 * physical storage; aspect and game coordinates are independent. Native or WxH,
 * scale above1, a larger window or fullscreen select the blit path. With no
 * settings, desktop gates retain direct640x448 at scale:1. */
typedef struct {
    int fullscreen;
    int width, height; /* the window's size in pixels when not fullscreen */
    int vsync;         /* 0 off, 1 on, 2 auto (on unless the display runs below 59 Hz) */
    int scale;         /* scale:N parameter, 1 to 8; physical sizes need not be integer multiples */
    int resolution;    /* P4CFG_RESOLUTION_* */
    int nativeCap;     /* native:N (N 1 to 8): native storage, but at most N times the original; 0 no limit */
    int renderWidth, renderHeight; /* physical target dimensions for WxH */
    int fit;           /* the picture in the window: P4CFG_FIT_* */
    int aspect;        /* P4CFG_ASPECT_*: projection and layout, independent of presentation fit */
    float aspectRatio; /* width / height of a P4CFG_ASPECT_FIXED aspect (any N:M, e.g. 21:9, 16:10, 32:9); 0 for the other modes */
    int movieFit;      /* P4CFG_MOVIE_*: movie-only fit; read, but nothing in Persona 3 acts on it (docs/p3/WIDESCREEN.md): no Config row, no template line */
    int cutsceneFov;   /* video.cutscene_fov: 1 matched (default), 0 wide: event cameras zoom as PCSX2's widescreen patch does (p4gl_scene_fov) */
    int widescreenTitle; /* video.widescreen_title: P4CFG_WS_TITLE_*: the 16:9 title screen's rows (p3ws_title_active) */
    int blit;
    int feedbackNative; /* video.feedback: 1 (native, the default) keeps the frame-feedback copy (the afterimage) at the native sample grid at an enhanced resolution; 0 (full): the target's size */
    int dynamic;       /* video.dynamic: 1 lets the render scale move between 1 and `scale` with the GPU's load (only with scale:2..8; p4gl_dynres.h) */
} P4CfgVideo;

enum { P4CFG_WS_TITLE_AUTO = 0, P4CFG_WS_TITLE_ON = 1, P4CFG_WS_TITLE_OFF = 2 };
enum { P4CFG_FIT_STRETCH = 0, P4CFG_FIT_4_3 = 1, P4CFG_FIT_INTEGER = 2 };
enum { P4CFG_ASPECT_4_3 = 0, P4CFG_ASPECT_16_9 = 1, P4CFG_ASPECT_AUTO = 2, P4CFG_ASPECT_FIXED = 3 };
enum { P4CFG_RESOLUTION_SCALE = 0, P4CFG_RESOLUTION_NATIVE = 1, P4CFG_RESOLUTION_EXPLICIT = 2 };
/* The most a player's default resolution goes above the original (native:N), see p4cfg_default_resolution: 3 is 1920x1344, which an integrated GPU still draws with
 * headroom; a phone's sustained budget is smaller, 2 is 1280x896. */
#define P4CFG_DESKTOP_RESOLUTION_CAP_STR "3"
#define P4CFG_PHONE_RESOLUTION_CAP_STR "2"
enum { P4CFG_MOVIE_BARS = 0, P4CFG_MOVIE_ZOOM = 1, P4CFG_MOVIE_STRETCH = 2 };

const P4CfgVideo *p4cfg_video(void);
/* Resolves a candidate through the same video policy without changing the file,
 * table or cache. Environment overrides retain priority over the proposed value. */
void p4cfg_video_preview_resolution(const char *value, P4CfgVideo *video);

/* Test hooks: replaces the table with the keys of `text` (no file, no environment lookups are skipped), and empties it. */
void p4cfg_parse_text(const char *text);
void p4cfg_clear(void);

/* Atomically replaces a key on disk, preserving other keys and comments, then updates
 * the in-memory value and video cache. Environment overrides still win. 0 or -1.
 * P4PC_CONFIG=none refuses writes. */
int p4cfg_set_str(const char *key, const char *value);

typedef struct P4CfgChange { const char *key, *value; } P4CfgChange;
/* One atomic user operation, including conflict resolution/reset's multiple
 * binding keys. No in-memory values change unless the entire write commits. */
int p4cfg_set_batch(const P4CfgChange *changes, size_t count);

#endif
