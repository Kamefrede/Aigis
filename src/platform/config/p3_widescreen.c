/* Whether the game lays out for 16:9 (include/p4pc/p3_widescreen.h, docs/p3/WIDESCREEN.md). The decision is made once and kept: the aspect setting needs a restart
 * (the game builds its camera, and the rows of config/widescreen_sites.tsv place their layers, for one shape of frame). */
#include <math.h>

#include <stdio.h>

#include "p4pc/p3_widescreen.h"
#include "p4cfg.h"
#include "../files/mods_folder.h"

static int sState; /* 0 undecided, 1 on, -1 off */

int p3ws_active(void)
{
    if (sState == 0) {
        const P4CfgVideo *video = p4cfg_video();

        if (video->aspect == P4CFG_ASPECT_16_9) {
            sState = 1;
        } else if (video->aspect == P4CFG_ASPECT_4_3) {
            sState = -1;
        } else {
            return 0; /* auto: the window has not been measured yet */
        }
    }
    return sState > 0;
}

void p3ws_decide_auto(int width, int height)
{
    if (sState != 0 || width <= 0 || height <= 0) {
        return;
    }
    {
        const float aspect = (float)width / (float)height;
        const float wide = 16.0f / 9.0f;

        sState = fabsf(aspect - wide) <= 0.02f * wide ? 1 : -1;
    }
}

/* The title screen (opWaitStart, opMenuUpdate): the patch lays out the disc's own title art. A mod that replaces that art was made for the game's own layout (its
 * PCSX2 .pnach takes these rows back again: P3P Main Menu, GameBanana 433259), and .pnach files are not applied here, so video.widescreen_title = auto leaves the
 * rows off while a mod layer holds OPED/OP_TITLE.BIN. Decided at the title screen's first question: the mod layers are mounted long before. */
int p3ws_title_active(void)
{
    static int sTitle; /* 0 undecided, 1 on, -1 off */

    if (!p3ws_active()) return 0;
    if (sTitle == 0) {
        const int want = p4cfg_video()->widescreenTitle;
        const int replaced = p4mods_replaces_data("OPED/OP_TITLE.BIN");

        sTitle = want == P4CFG_WS_TITLE_ON || (want == P4CFG_WS_TITLE_AUTO && !replaced) ? 1 : -1;
        if (replaced || want != P4CFG_WS_TITLE_AUTO)
            fprintf(stderr, "p3pc: 16:9 title screen: the %s layout (%s)\n", sTitle > 0 ? "widescreen patch's" : "game's own",
                    want == P4CFG_WS_TITLE_AUTO ? "a mod replaces its art; video.widescreen_title = on keeps the patch's" : "video.widescreen_title");
    }
    return sTitle > 0;
}

float p3ws_scene_fov(float fov)
{
    return p3ws_active() && p4cfg_video()->cutsceneFov ? fov / 1.2578125f : fov;
}
