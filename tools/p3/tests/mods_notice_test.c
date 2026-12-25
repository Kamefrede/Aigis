/* p4iso_mods_loose_voices (src/platform/config/p4iso.c) as the Vita builds it: the message about loose voice pieces is shown once, by a player's
 * start only, and again when its text is another one. Host-only; modgate.sh builds and runs it. */
#include <stdio.h>
#include <string.h>

#include "../../../src/platform/config/p4iso.h"

static char kept[64]; /* the settings file: mods.voices_notice */
static const char *notice;
static int player, shown;

const char *p3gate_loose_voices_notice(void) { return notice; }
int p4cfg_player_run(void) { return player; }
const char *p4cfg_get(const char *key) { return !strcmp(key, "mods.voices_notice") && kept[0] ? kept : NULL; }
int p4cfg_set_str(const char *key, const char *value) { (void)key; snprintf(kept, sizeof kept, "%s", value); return 0; }
void p3vita_message_continue(const char *text) { shown += !strcmp(text, notice); }

static int start(const char *text, int is_player)
{
    notice = text;
    player = is_player;
    shown = 0;
    p4iso_mods_loose_voices();
    return shown;
}

int main(void)
{
    const int ok = start(NULL, 1) == 0 && start("loose", 0) == 0 && start("loose", 1) == 1 && start("loose", 1) == 0 && start("other", 1) == 1;
    printf("mods_notice_test: %s\n", ok ? "ok" : "FAILED");
    return !ok;
}
