/* One screen of text for a player, for a fault the game cannot start or go on with: it needs neither GXM nor the common dialog. */
#ifndef P4PC_VITA_MESSAGE_VITA_H
#define P4PC_VITA_MESSAGE_VITA_H

/* Logs `text` (ASCII, wrapped here), shows it and returns once the player presses a button. The caller then leaves the game. */
void p3vita_message(const char *text);

/* The same, and the game goes on afterwards. */
void p3vita_message_continue(const char *text);

/* Shows `text` and returns at once; it stays until something else is displayed. One at a time. */
void p3vita_notice(const char *text);
/* Call it after each frame is displayed: gives the notice's memory back once the display shows another picture. The memory cannot go sooner: Vita3K
 * reads the last frame buffer until then, and crashed on one that was freed. */
void p3vita_notice_release(void);

#endif
