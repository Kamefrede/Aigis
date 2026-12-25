/* The PC rows of Persona 3's own Config screens (docs/platform/settings.md, "In-game settings").
 *
 * The retail Config page (the camp's System > Config and the title's CONFIG) keeps its seven options and CONFIRM exactly as they are; in a player run the PC options follow the
 * seven retail rows: Fullscreen, Resolution, Picture shape, Fit, V-Sync, Volume, the experimental 60 Hz field mode, Party control, the Controls list and SUPPORT, plus the rows other
 * port code registers (include/p4pc/settings.h: p4_settings_register). On the Vita they are Volume, Party control and SUPPORT. The game-side code that draws and drives them is overrides/00155830.c, inside the decomp's own
 * Config functions; it sees nothing but this header: counts, texts and small integers, no host pointers, no SDL.
 *
 * `view` is the list the screen shows: the root (the retail rows, the PC rows, CONFIRM), or a sub-list the screen enters from a PC row (Controls, SUPPORT).
 * All calls are game-thread only. Texts are plain ASCII (the game's font draws them); labels come uppercased, as the retail ones are. */
#ifndef P4PC_CFGMENU_H
#define P4PC_CFGMENU_H

#ifdef __cplusplus
extern "C" {
#endif

enum { P3CFG_VIEW_ROOT = 0, P3CFG_VIEW_CONTROLS = 1, P3CFG_VIEW_SUPPORT = 2 };
enum { P3CFG_ROW_INFO = 0, P3CFG_ROW_TOGGLE = 1, P3CFG_ROW_VALUE = 2, P3CFG_ROW_ACTION = 3, P3CFG_ROW_LINK = 4 };
enum { P3CFG_ROW_DISABLED = 1, P3CFG_ROW_RESTART = 2, P3CFG_ROW_NEW = 4 };
/* The retail sound effect (H_Snd_PlaySeCue(0, 0, 0, id)) a result asks for: -1 none. */
enum { P3CFG_SOUND_NONE = -1, P3CFG_SOUND_MOVE = 0, P3CFG_SOUND_OK = 1, P3CFG_SOUND_BACK = 2, P3CFG_SOUND_TOGGLE = 5 };
/* The result of p3cfg_activate. */
enum { P3CFG_NOTHING = 0, P3CFG_CHANGED = 1, P3CFG_ENTERED = 2 };

typedef struct P3CfgRow {
    char label[48]; /* uppercased */
    char value[40]; /* what is drawn on the right: empty for an action or a link */
    int kind;       /* P3CFG_ROW_* */
    int on;         /* a toggle's state */
    int flags;      /* P3CFG_ROW_* flags */
} P3CfgRow;

/* 1 when this run has PC rows: a player run, or P4PC_SETTINGS_TEST=1 (a harness run with the rows asked for). Anything else (every test, gate and capture run) sees the retail
 * Config unchanged, and P4PC_SETTINGS_RETAIL_ONLY=1 says so for a player run too. */
int p3cfg_enabled(void);

/* The Config screen started: the root list, no pending request, nothing captured. */
void p3cfg_begin(void);
/* The Config screen ended (page left, or the title's CONFIG closed). */
void p3cfg_end(void);

int p3cfg_view(void);
/* Rows of the current view that the screen puts after the retail ones (root) or shows alone (sub-list). */
int p3cfg_count(void);
int p3cfg_row(int index, P3CfgRow *row);
/* The help line of a row (what the retail rows show in the bar under the list): the row's own text, or the last message ("Saved", "Press a key") while it is fresh. */
void p3cfg_help(int index, char *out, int capacity);
/* direction -1 / +1 changes a value, 0 activates (an action, a link, a key to bind). A video change is applied at the end of the present, not inside this call. */
int p3cfg_activate(int index, int direction);
/* Leaves a sub-list; 1 when it was in one (the screen stays), 0 at the root (the screen leaves as the retail page does with Circle). */
int p3cfg_back(void);
/* 1 once after Esc / F1 was pressed while the screen was open: the screen treats it as Circle. */
int p3cfg_take_back(void);
/* 1 while a key or button is being captured for a binding: the screen takes no other input. */
int p3cfg_capturing(void);
/* The sound a result asks for (P3CFG_SOUND_*), once. */
int p3cfg_take_sound(void);

#ifdef __cplusplus
}
#endif

#endif
