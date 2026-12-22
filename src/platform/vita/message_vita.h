/* One screen of text for a player, for a fault the game cannot start or go on with: it needs neither GXM nor the common dialog. */
#ifndef P4PC_VITA_MESSAGE_VITA_H
#define P4PC_VITA_MESSAGE_VITA_H

/* Logs `text` (ASCII, wrapped here), shows it and returns once the player presses a button. The caller then leaves the game. */
void p3vita_message(const char *text);

#endif
