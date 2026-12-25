/* Issue #9: the 16:9 title screen's rows (p3ws_title_active, src/platform/config/p3_widescreen.c): on as the patch has them, off while a file mod replaces the
 * title art, the setting over both, never outside 16:9. One case per process (the answer is latched): argv[1] = aspect, argv[2] = setting, argv[3] = replaced.
 * Run by tools/p3/tests/mods_folder.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/p3_widescreen.h"
#include "p4cfg.h"

static P4CfgVideo video;
static int replaced, asked;

const P4CfgVideo *p4cfg_video(void) { return &video; }

int p4mods_replaces_data(const char *key)
{
    asked++;
    return strcmp(key, "OPED/OP_TITLE.BIN") == 0 && replaced;
}

int main(int argc, char **argv)
{
    static const struct { int aspect, setting, replaced, want; } cases[] = {
        {P4CFG_ASPECT_16_9, P4CFG_WS_TITLE_AUTO, 0, 1}, /* no mod: the patch's layout, as before */
        {P4CFG_ASPECT_16_9, P4CFG_WS_TITLE_AUTO, 1, 0}, /* the mod replaces the title art */
        {P4CFG_ASPECT_16_9, P4CFG_WS_TITLE_ON, 1, 1},
        {P4CFG_ASPECT_16_9, P4CFG_WS_TITLE_OFF, 0, 0},
        {P4CFG_ASPECT_4_3, P4CFG_WS_TITLE_AUTO, 0, 0}, /* 4:3: never */
        {P4CFG_ASPECT_4_3, P4CFG_WS_TITLE_ON, 1, 0},
    };
    const int n = (int)(sizeof cases / sizeof cases[0]);
    const int i = argc > 1 ? atoi(argv[1]) : -1;
    int first, second;

    if (i < 0 || i >= n) {
        printf("%d\n", n);
        return 0;
    }
    video.aspect = cases[i].aspect;
    video.widescreenTitle = cases[i].setting;
    replaced = cases[i].replaced;
    first = p3ws_title_active();
    second = p3ws_title_active();
    printf("title_rows_test case %d: got %d want %d (latched %d)\n", i, first, cases[i].want, second);
    return first == cases[i].want && second == first && asked <= 1 ? 0 : 1;
}
