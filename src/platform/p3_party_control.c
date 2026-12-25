/* PARTY CONTROL (docs/platform/settings.md): the player commands every party member in battle. The game asks at the start of each member's
 * turn (config/mirror_fixes.txt: src/Battle/btlOrder.c's btlOrderUpdate), so a change in Config holds from the next turn on. */
#include "config/p4cfg.h"

int p3_party_control_on(void);

int p3_party_control_on(void)
{
    return p4cfg_int("game.party_control", 0) != 0;
}
