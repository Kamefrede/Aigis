/* The PC rows of the Config screen (include/p4pc/cfgmenu.h, docs/platform/settings.md "In-game settings"): h_campSystemDrawConfigRecord, the draw routine of Persona 3's own Config page,
 * which the camp's System > Config (h_campSystemUpdateMenuDrawTask) and the title's CONFIG (h_campSystemUpdateConfigMenuDrawTask, "H_ConfigMenuDraw") share.
 *
 * The retail page is seven options and CONFIRM at 33-pixel rows. In a player run (or P4PC_SETTINGS_TEST=1: p3cfg_enabled) it becomes a list of the seven retail rows, the PC rows of the
 * model (src/platform/config/p4settings.c) and CONFIRM last, shown eight rows at a time through the same frame, row plates, cursor, ON/OFF and OK sprites; a retail row keeps its own
 * label and help sprites and its own flag handling (the decomp code, untouched). A PC row's label, value and help are drawn with the game's font (the ISO's own big bold font, slot 0, tinted to the retail label colours; nothing is bundled: the retail labels are
 * pre-rendered sprites, which exist only for the seven options). A sub-list (Controls, SUPPORT) replaces the whole list. The input of the PC rows is p3cfgInput below, called from both Config states through the
 * rows of config/mirror_fixes.txt; with p3cfg_enabled() false nothing here runs and the function below is the decomp's own, line for line.
 *
 * Positions come from the retail records: the rows start at y 92 (records 2, 3, 4, 5: x 87 / 87 / 388 / 388) and 93 (labels, x 95), the footer at (392, 385). */
#include "p4pc/cfgmenu.h"
#include "frFont.h"

#define P3CFG_RETAIL_ROWS 7
#define P3CFG_SLOTS 8
#define P3CFG_PITCH 33

/* the cursor and the first visible row of the list on screen, and where the root list was when a sub-list was entered */
static struct P3CfgScreen
{
    s32 cursor;
    s32 top;
    s32 rootCursor;
    s32 rootTop;
} sP3Cfg;

/* The list on screen: the root list is the seven retail rows, the PC rows and CONFIRM; a sub-list is its rows alone. */
static s32 p3cfgTotal(void)
{
    s32 pcRows = p3cfg_count();

    return p3cfg_view() == P3CFG_VIEW_ROOT ? P3CFG_RETAIL_ROWS + pcRows + 1 : pcRows;
}

/* What a logical row is: 0 retail option, 1 PC row, 2 CONFIRM, -1 nothing. pcIndex is the row's number among the PC rows. */
static s32 p3cfgRowClass(s32 row, s32* pcIndex)
{
    s32 total = p3cfgTotal();

    *pcIndex = -1;
    if (row < 0 || row >= total) {
        return -1;
    }
    if (p3cfg_view() != P3CFG_VIEW_ROOT) {
        *pcIndex = row;
        return 1;
    }
    if (row < P3CFG_RETAIL_ROWS) {
        return 0;
    }
    if (row == total - 1) {
        return 2;
    }
    *pcIndex = row - P3CFG_RETAIL_ROWS;
    return 1;
}

static void p3cfgScrollToCursor(void)
{
    s32 total = p3cfgTotal();

    if (sP3Cfg.cursor < sP3Cfg.top) {
        sP3Cfg.top = sP3Cfg.cursor;
    }
    if (sP3Cfg.cursor > sP3Cfg.top + P3CFG_SLOTS - 1) {
        sP3Cfg.top = sP3Cfg.cursor - (P3CFG_SLOTS - 1);
    }
    if (sP3Cfg.top > total - P3CFG_SLOTS) {
        sP3Cfg.top = total - P3CFG_SLOTS;
    }
    if (sP3Cfg.top < 0) {
        sP3Cfg.top = 0;
    }
}

static void p3cfgEnter(void)
{
    sP3Cfg.cursor = 0;
    sP3Cfg.top = 0;
    sP3Cfg.rootCursor = 0;
    sP3Cfg.rootTop = 0;
    if (p3cfg_enabled()) {
        p3cfg_begin();
    }
}

static void p3cfgLeave(void)
{
    if (p3cfg_enabled()) {
        p3cfg_end();
    }
}

static void p3cfgSound(void)
{
    s32 sound = p3cfg_take_sound();

    if (sound >= 0) {
        H_Snd_PlaySeCue(0, 0, 0, sound);
    }
}

/* The PC rows' input, called from the CONFIG state of both screens in place of the retail input (config/mirror_fixes.txt): returns 1 when this frame's pad edges are handled here, 0
 * when the retail code should read them. The cursor is logical (root: 0..6 the retail options, then the PC rows, CONFIRM last); work->configRow keeps the retail meaning for the
 * retail code and for the draw of the retail rows (the option's own row, or 7 for CONFIRM). Up and Down are always taken here; Left, Right, Cross and Circle on a retail row or
 * CONFIRM are left to the retail code, which sets the flags and leaves the page exactly as it did. */
static s32 p3cfgInput(CampSystemMenuWork* work)
{
    s32 total;
    s32 klass;
    s32 pcIndex;
    s32 back;
    s32 result;

        if (!p3cfg_enabled()) {
        return 0;
    }
    total = p3cfgTotal();
    if (sP3Cfg.cursor >= total) {
        sP3Cfg.cursor = total > 0 ? total - 1 : 0;
    }
    if (p3cfg_capturing()) {
        p3cfgSound();
        return 1;
    }
    back = p3cfg_take_back();
    klass = p3cfgRowClass(sP3Cfg.cursor, &pcIndex);
    if (p3cfg_view() != P3CFG_VIEW_ROOT) {
        if (back || (gPads[HPAD_PORT_1].btn.justPressed & HPAD_BTN_CIRCLE) != 0) {
            if (p3cfg_back()) {
                sP3Cfg.cursor = sP3Cfg.rootCursor;
                sP3Cfg.top = sP3Cfg.rootTop;
                p3cfgSound();
                return 1;
            }
        }
    } else if (back) {
        H_Snd_PlaySeCue(0, 0, 0, 2);
        work->state = CAMP_SYSTEM_LEAVE_CONFIG;
        return 1;
    } else if (klass == 1 && (gPads[HPAD_PORT_1].btn.justPressed & HPAD_BTN_CIRCLE) != 0) {
        H_Snd_PlaySeCue(0, 0, 0, 2);
        work->state = CAMP_SYSTEM_LEAVE_CONFIG;
        return 1;
    }
    if (campDirectionRepeat(HPAD_BTN_UP)) {
        if (sP3Cfg.cursor != 0) {
            H_Snd_PlaySeCue(0, 0, 0, 0);
            sP3Cfg.cursor--;
        } else if (campDirectionFirstPress(HPAD_BTN_UP)) {
            H_Snd_PlaySeCue(0, 0, 0, 0);
            sP3Cfg.cursor = total - 1;
        }
        result = 1;
    } else if (campDirectionRepeat(HPAD_BTN_DOWN)) {
        if (sP3Cfg.cursor != total - 1) {
            H_Snd_PlaySeCue(0, 0, 0, 0);
            sP3Cfg.cursor++;
        } else if (campDirectionFirstPress(HPAD_BTN_DOWN)) {
            H_Snd_PlaySeCue(0, 0, 0, 0);
            sP3Cfg.cursor = 0;
        }
        result = 1;
    } else if (p3cfg_view() != P3CFG_VIEW_ROOT && (campDirectionFirstPress(HPAD_BTN_RIGHT) || campDirectionFirstPress(HPAD_BTN_LEFT) ||
                                                   (gPads[HPAD_PORT_1].btn.justPressed & (HPAD_BTN_CROSS | HPAD_BTN_L1 | HPAD_BTN_R1)) != 0)) {
        s32 pressed = gPads[HPAD_PORT_1].btn.justPressed;

        result = 1;
        if ((pressed & HPAD_BTN_L1) != 0) {
            sP3Cfg.cursor = sP3Cfg.cursor > P3CFG_SLOTS - 1 ? sP3Cfg.cursor - (P3CFG_SLOTS - 1) : 0;
        } else if ((pressed & HPAD_BTN_R1) != 0) {
            sP3Cfg.cursor = sP3Cfg.cursor + (P3CFG_SLOTS - 1) < total ? sP3Cfg.cursor + (P3CFG_SLOTS - 1) : total - 1;
        } else if (klass == 1) {
            p3cfg_activate(pcIndex, (pressed & HPAD_BTN_CROSS) != 0 ? 0 : campDirectionFirstPress(HPAD_BTN_LEFT) ? -1 : 1);
            p3cfgSound();
        }
    } else if (klass == 1 && p3cfg_view() == P3CFG_VIEW_ROOT &&
               (campDirectionFirstPress(HPAD_BTN_RIGHT) || campDirectionFirstPress(HPAD_BTN_LEFT) ||
                (gPads[HPAD_PORT_1].btn.justPressed & HPAD_BTN_CROSS) != 0)) {
        s32 direction = (gPads[HPAD_PORT_1].btn.justPressed & HPAD_BTN_CROSS) != 0 ? 0 : campDirectionFirstPress(HPAD_BTN_LEFT) ? -1 : 1;
        s32 view = p3cfg_activate(pcIndex, direction);

        if (view == P3CFG_ENTERED) {
            sP3Cfg.rootCursor = sP3Cfg.cursor;
            sP3Cfg.rootTop = sP3Cfg.top;
            sP3Cfg.cursor = 0;
            sP3Cfg.top = 0;
        }
        p3cfgSound();
        result = 1;
    } else {
        result = 0;
    }
    total = p3cfgTotal();
    if (sP3Cfg.cursor >= total) {
        sP3Cfg.cursor = total > 0 ? total - 1 : 0;
    }
    p3cfgScrollToCursor();
    klass = p3cfgRowClass(sP3Cfg.cursor, &pcIndex);
    if (p3cfg_view() == P3CFG_VIEW_ROOT) {
        work->configRow = klass == 0 ? sP3Cfg.cursor : CAMP_CONFIG_ROW_CONFIRM;
    }
    return result;
}

/* The retail labels are pre-rendered sprites, so a PC row's label is drawn with the game's big bold font (slot 0, palette 6 is its white one) tinted to the colours of the retail
 * labels: 0x0e8ae9 on the list, 0xdcf2ff on the lit row's dark bar. widthScale is the font's width in 128ths (the retail lists draw item names at 120); a text longer than `fit`
 * characters is drawn narrower to fit its column, not clipped. */
#define P3CFG_TINT_LABEL 0x0e8ae900u
#define P3CFG_TINT_LIT 0xdcf2ff00u
#define P3CFG_TINT_GRAY 0x3a6fa800u

/* The big font draws a faint mark for a space (palette 6's outline), so a text is drawn a word at a time and the spaces are only advance: each word is measured first (drawn off
 * screen with an alignment bit set, which makes frFontDrawTextWidthScaled return its width without moving it), then drawn. */
#define P3CFG_WORDS 6

static void p3cfgBoldText(const char* text, f32 x, f32 y, GsTransition* item, u32 tint, u32 align, s32 widthScale, s32 fit)
{
    u32 color = (0xff - item->fadeAmount) | tint;
    char buffer[64];
    s32 starts[P3CFG_WORDS];
    s32 widths[P3CFG_WORDS];
    s32 count = 0;
    s32 length = 0;
    s32 used = 0;
    s32 inWord = 0;
    s32 total = 0;
    s32 gap;
    s32 i;
    s32 drawX;
    u32 vertical = align & FRFONT_ALIGN_UP_30_PERCENT_HEIGHT;

    while (text[length] != '\0') {
        length++;
    }
    if (length > fit) {
        widthScale = (widthScale * fit) / length;
    }
    gap = 11 * widthScale / 128;
    for (i = 0; i < length && used < 62; i++) {
        if (text[i] == ' ') {
            if (inWord) {
                buffer[used++] = '\0';
                inWord = 0;
            }
        } else {
            if (!inWord) {
                if (count >= P3CFG_WORDS) {
                    break;
                }
                starts[count++] = used;
                inWord = 1;
            }
            buffer[used++] = text[i];
        }
    }
    buffer[used] = '\0';
    for (i = 0; i < count; i++) {
        widths[i] = frFontDrawTextWidthScaled(-3000, (s32)y, item->depth, color, 6, 0, &buffer[starts[i]], vertical | 1, widthScale);
        total += widths[i] + (i > 0 ? gap : 0);
    }
    drawX = (s32)x;
    if ((align & FRFONT_ALIGN_CENTER_X) != 0) {
        drawX -= total >> 1;
    }
    for (i = 0; i < count; i++) {
        frFontDrawTextWidthScaled(drawX, (s32)y, item->depth, color, 6, 0, &buffer[starts[i]], vertical, widthScale);
        drawX += widths[i] + gap;
    }
}

/* The same a little smaller, for the text on a value plate. */
static void p3cfgValueText(const char* text, f32 x, f32 y, GsTransition* item, s32 fit)
{
    gFrFontHeightScale = 108;
    p3cfgBoldText(text, x, y, item, P3CFG_TINT_LIT, FRFONT_ALIGN_CENTER_X | FRFONT_ALIGN_UP_30_PERCENT_HEIGHT, 112, fit);
    gFrFontHeightScale = 0;
}

/* A line of help in the game's small font (slot 4, the command lists' font; palette 8 is its white), at its own width: about 9.5 pixels a character, as near as a font gets to
 * the retail help sprites (7.7). */
static void p3cfgPlainText(const char* text, f32 x, f32 y, GsTransition* item)
{
    frFontDrawText((s32)x, (s32)y, item->depth, (0xff - item->fadeAmount) | 0xffffff00u, 8, 4, text, 0, 0);
}

/* A blank value plate (retail's own plate sprite has ON and OFF drawn in it): the plate's colour, 117 x 30 pixels at the row. */
static void p3cfgPlate(GsTransition* item, f32 y)
{
    H_Maestro_DrawFilledRect(item->depth, (0xff - item->fadeAmount) | 0x0e8aea00u, item->position.x + 1.0f, y + 1.0f, 117, 30);
}

/* Help line: up to three lines of 35 characters, broken at a space (the bar left of "Change which setting?" is about 335 pixels). */
static void p3cfgHelpText(const char* help, f32 x, f32 y, GsTransition* item)
{
    char line[40];
    s32 length = 0;
    s32 cut;
    s32 row;
    s32 lines;

    while (help[length] != '\0') {
        length++;
    }
    lines = length > 70 ? 3 : length > 35 ? 2 : 1;
    if (length > 0) {
        /* the plate under the text, in the retail help plate's colour */
        H_Maestro_DrawFilledRect(item->depth, (0xff - item->fadeAmount) | 0x3a9bf600u, x - 7.0f, y + 3.0f, 342, 5 + lines * 16);
    }
    for (row = 0; row < 3 && length > 0; row++) {
        cut = length;
        if (cut > 35) {
            cut = 35;
            while (cut > 0 && help[cut] != ' ') {
                cut--;
            }
            if (cut == 0) {
                cut = 35;
            }
        }
        {
            s32 i;

            for (i = 0; i < cut; i++) {
                line[i] = help[i];
            }
            line[cut] = '\0';
        }
        p3cfgPlainText(line, x, y + (f32)(row * 16), item);
        while (help[cut] == ' ') {
            cut++;
        }
        help += cut;
        length -= cut;
    }
}

/* The Config page's records in a player run (the retail draw covers records 0 and 1 as they are): 2 the row plates, one per row of the list, 3 the cursor bar, 4 the value plates, 5 the values and the OK pills, 6 the labels,
 * 99 the footer. Returns 1 when the record was drawn here. */
static s32 p3cfgDrawRecord(GsTransition* item, MaestroBlobNode** resources, s32 recordIndex, const s32* optionValues)
{
    s32 slot;
    s32 row;
    s32 klass;
    s32 pcIndex;
    s32 selected;
    P3CfgRow pc;
    char help[160];

    if (recordIndex < 2 || (recordIndex > 6 && recordIndex != 99)) {
        return 0;
    }
    switch (recordIndex) {
    case 2:
        for (slot = 0; slot < P3CFG_SLOTS && slot < p3cfgTotal(); slot++) {
            f32 y = item->position.y + (f32)(slot * P3CFG_PITCH);

            campD8DrawSprite(NULL, resources[0], 0xe, item->position.x, y, item->fadeAmount, item->depth);
            campD8DrawSprite(NULL, resources[0], 0xe, (f32)0x17b + item->position.x - 87.0f, y, item->fadeAmount, item->depth);
        }
        return 1;
    case 3:
        slot = sP3Cfg.cursor - sP3Cfg.top;
        if (slot >= 0 && slot < P3CFG_SLOTS && p3cfgRowClass(sP3Cfg.cursor, &pcIndex) >= 0) {
            campD8DrawSprite(NULL, resources[0], 0x99, item->position.x, item->position.y + (f32)(slot * P3CFG_PITCH), item->fadeAmount, item->depth);
        }
        return 1;
    case 4:
        for (slot = 0; slot < P3CFG_SLOTS; slot++) {
            row = sP3Cfg.top + slot;
            klass = p3cfgRowClass(row, &pcIndex);
            if (klass == 0) {
                campD8DrawSprite(NULL, resources[0], row == 2 && optionValues[1] == 0 ? 0x9b : 0x9a, item->position.x, item->position.y + (f32)(slot * P3CFG_PITCH), item->fadeAmount, item->depth);
            } else if (klass == 1 && p3cfg_row(pcIndex, &pc) == 0) {
                if (pc.kind == P3CFG_ROW_TOGGLE) {
                    campD8DrawSprite(NULL, resources[0], 0x9a, item->position.x, item->position.y + (f32)(slot * P3CFG_PITCH), item->fadeAmount, item->depth);
                } else if (pc.value[0] != '\0') {
                    p3cfgPlate(item, item->position.y + (f32)(slot * P3CFG_PITCH));
                }
            }
        }
        return 1;
    case 5:
        for (slot = 0; slot < P3CFG_SLOTS; slot++) {
            f32 y = item->position.y + (f32)(slot * P3CFG_PITCH);

            row = sP3Cfg.top + slot;
            selected = row == sP3Cfg.cursor;
            klass = p3cfgRowClass(row, &pcIndex);
            if (klass == 0) {
                if (row != 2 || optionValues[1] != 0) {
                    if (optionValues[row] == 1) {
                        campD8DrawSprite(NULL, resources[0], 0x9c, item->position.x, y, item->fadeAmount, item->depth);
                    } else {
                        campD8DrawSprite(NULL, resources[0], 0x9d, 432.0f + item->position.x - 388.0f, y, item->fadeAmount, item->depth);
                    }
                }
            } else if (klass == 2) {
                campD8DrawSprite(NULL, resources[0], selected ? 0xa6 : 0xa5, item->position.x, y, item->fadeAmount, item->depth);
            } else if (klass == 1 && p3cfg_row(pcIndex, &pc) == 0) {
                if (pc.kind == P3CFG_ROW_TOGGLE) {
                    if (pc.on != 0) {
                        campD8DrawSprite(NULL, resources[0], 0x9c, item->position.x, y, item->fadeAmount, item->depth);
                    } else {
                        campD8DrawSprite(NULL, resources[0], 0x9d, 432.0f + item->position.x - 388.0f, y, item->fadeAmount, item->depth);
                    }
                } else if (pc.value[0] != '\0') {
                    p3cfgValueText(pc.value, item->position.x + 62.0f, y + 9.0f, item, 8);
                } else if (pc.kind == P3CFG_ROW_ACTION || pc.kind == P3CFG_ROW_LINK) {
                    campD8DrawSprite(NULL, resources[0], selected ? 0xa6 : 0xa5, item->position.x, y, item->fadeAmount, item->depth);
                }
            }
        }
        return 1;
    case 6:
        for (slot = 0; slot < P3CFG_SLOTS; slot++) {
            f32 y = item->position.y + (f32)(slot * P3CFG_PITCH);

            row = sP3Cfg.top + slot;
            selected = row == sP3Cfg.cursor;
            klass = p3cfgRowClass(row, &pcIndex);
            if (klass == 2) {
                row = P3CFG_RETAIL_ROWS;
            }
            if (klass == 0 || klass == 2) {
                if (selected) {
                    if (row == 5) {
                        campD8DrawSprite(NULL, resources[0], 0x95, item->position.x, y, item->fadeAmount, item->depth);
                        campD8DrawSprite(NULL, resources[0], 0x96, 230.0f + item->position.x - 95.0f, y, item->fadeAmount, item->depth);
                    } else if (row > 5) {
                        campD8DrawSprite(NULL, resources[0], row + 0x91, item->position.x, y, item->fadeAmount, item->depth);
                    } else {
                        campD8DrawSprite(NULL, resources[0], row + 0x90, item->position.x, y, item->fadeAmount, item->depth);
                    }
                } else if (row == 5) {
                    campD8DrawSprite(NULL, resources[0], 0x8c, item->position.x, y, item->fadeAmount, item->depth);
                    campD8DrawSprite(NULL, resources[0], 0x8d, 230.0f + item->position.x - 95.0f, y, item->fadeAmount, item->depth);
                } else if (row > 5) {
                    campD8DrawSprite(NULL, resources[0], row + 0x88, item->position.x, y, item->fadeAmount, item->depth);
                } else {
                    campD8DrawSprite(NULL, resources[0], row + 0x87, item->position.x, y, item->fadeAmount, item->depth);
                }
            } else if (klass == 1 && p3cfg_row(pcIndex, &pc) == 0) {
                p3cfgBoldText(pc.label, item->position.x + 5.0f, y + 9.0f, item, (pc.flags & P3CFG_ROW_DISABLED) != 0 ? P3CFG_TINT_GRAY : selected ? P3CFG_TINT_LIT : P3CFG_TINT_LABEL, FRFONT_ALIGN_UP_30_PERCENT_HEIGHT, 120, 16);
            }
        }
        return 1;
    default:
        break;
    }
    /* 99: the footer: the frame, the "change which setting" hint, the help of the row and the button hints */
    klass = p3cfgRowClass(sP3Cfg.cursor, &pcIndex);
    campD8DrawSprite(NULL, resources[1], 0, item->position.x, item->position.y, item->fadeAmount, item->depth);
    campD8DrawSprite(NULL, resources[1], 0xd, 408.0f + item->position.x - 392.0f, item->position.y, item->fadeAmount, item->depth);
    if (klass == 0 || klass == 2) {
        campD8DrawSprite(NULL, resources[1], (klass == 0 ? sP3Cfg.cursor : P3CFG_RETAIL_ROWS) + 0xf, 47.0f + item->position.x - 392.0f, item->position.y, item->fadeAmount, item->depth);
    } else if (klass == 1) {
        p3cfg_help(pcIndex, help, sizeof help);
        p3cfgHelpText(help, 55.0f + item->position.x - 392.0f, -2.0f + item->position.y, item);
    }
    campD8DrawSprite(NULL, gCampResources[12], 0, 102.0f + item->position.x, (f32)0x19f + item->position.y - (f32)0x181, item->fadeAmount, item->depth);
    campD8DrawSprite(NULL, gCampResources[12], 1, (f32)0x231 + item->position.x - 392.0f, (f32)0x19f + item->position.y - (f32)0x181, item->fadeAmount, item->depth);
    return 1;
}

void h_campSystemDrawConfigRecord(GsTransition* item, MaestroBlobNode** resources, s32 recordIndex, s32 configRow, const s32* optionValues)
{
    /* Retail passes the unset s0 as the sprite parent, which the draw API ignores; cases 0 and 1 build their sprite in it. */
    MaestroRenderNode* inheritedParent;

    if (p3cfg_enabled() && p3cfgDrawRecord(item, resources, recordIndex, optionValues) != 0) {
        return;
    }

    switch (recordIndex) {
    case 0:
        inheritedParent = campD8MakeSprite(NULL, resources[0], 0x1e);
        inheritedParent->depth = item->depth;
        inheritedParent->x = item->position.x;
        inheritedParent->y = item->position.y;
        inheritedParent->alphaCutoff = (u8)item->fadeAmount;
        inheritedParent->angle = -90.0f;
        campD8DrawSpriteNode(inheritedParent, 1);
        campD8FreeSpriteNode(inheritedParent);
        break;
    case 1:
        inheritedParent = campD8MakeSprite(NULL, resources[0], 0x14);
        inheritedParent->depth = item->depth;
        inheritedParent->x = item->position.x;
        inheritedParent->y = item->position.y;
        inheritedParent->alphaCutoff = (u8)item->fadeAmount;
        inheritedParent->angle = -90.0f;
        campD8DrawSpriteNode(inheritedParent, 1);
        campD8FreeSpriteNode(inheritedParent);
        break;
    case 2: {
        s32 row;

        for (row = 0; row < 8; row++) {
            campD8DrawSprite(inheritedParent, resources[0], 0xe, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                          item->depth);
            campD8DrawSprite(inheritedParent, resources[0], 0xe, (f32)0x17b + item->position.x - 87.0f, item->position.y + (f32)(row * 33),
                          item->fadeAmount, item->depth);
        }
        break;
    }
    case 3:
        campD8DrawSprite(inheritedParent, resources[0], 0x99, item->position.x, item->position.y + (f32)(configRow * 33), item->fadeAmount,
                      item->depth);
        break;
    case 4: {
        s32 row;

        for (row = 0; row < 7; row++) {
            if (row == 2) {
                if (optionValues[1] == 0) {
                    campD8DrawSprite(inheritedParent, resources[0], 0x9b, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                                  item->depth);
                } else {
                    campD8DrawSprite(inheritedParent, resources[0], 0x9a, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                                  item->depth);
                }
            } else {
                campD8DrawSprite(inheritedParent, resources[0], 0x9a, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                              item->depth);
            }
        }
        break;
    }
    case 5: {
        s32 row;

        for (row = 0; row < 7; row++) {
            if (row != 2 || optionValues[1] != 0) {
                if (optionValues[row] == 1) {
                    campD8DrawSprite(inheritedParent, resources[0], 0x9c, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                                  item->depth);
                } else {
                    campD8DrawSprite(inheritedParent, resources[0], 0x9d, 432.0f + item->position.x - 388.0f,
                                  item->position.y + (f32)(row * 33), item->fadeAmount, item->depth);
                }
            }
        }
        if (configRow != 7) {
            campD8DrawSprite(inheritedParent, resources[0], 0xa5, item->position.x, 231.0f + item->position.y, item->fadeAmount, item->depth);
        } else {
            campD8DrawSprite(inheritedParent, resources[0], 0xa6, item->position.x, 231.0f + item->position.y, item->fadeAmount, item->depth);
        }
        break;
    }
    case 6: {
        s32 row;

        for (row = 0; row < 8; row++) {
            if (configRow == row) {
                if (row == 5) {
                    campD8DrawSprite(inheritedParent, resources[0], 0x95, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                                  item->depth);
                    campD8DrawSprite(inheritedParent, resources[0], 0x96, 230.0f + item->position.x - 95.0f,
                                  item->position.y + (f32)(row * 33), item->fadeAmount, item->depth);
                } else if (row > 5) {
                    campD8DrawSprite(inheritedParent, resources[0], row + 0x91, item->position.x, item->position.y + (f32)(row * 33),
                                  item->fadeAmount, item->depth);
                } else {
                    campD8DrawSprite(inheritedParent, resources[0], row + 0x90, item->position.x, item->position.y + (f32)(row * 33),
                                  item->fadeAmount, item->depth);
                }
            } else if (row == 5) {
                campD8DrawSprite(inheritedParent, resources[0], 0x8c, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                              item->depth);
                campD8DrawSprite(inheritedParent, resources[0], 0x8d, 230.0f + item->position.x - 95.0f, item->position.y + (f32)(row * 33),
                              item->fadeAmount, item->depth);
            } else if (row > 5) {
                campD8DrawSprite(inheritedParent, resources[0], row + 0x88, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                              item->depth);
            } else {
                campD8DrawSprite(inheritedParent, resources[0], row + 0x87, item->position.x, item->position.y + (f32)(row * 33), item->fadeAmount,
                              item->depth);
            }
        }
        break;
    }
    case 99:
        campD8DrawSprite(inheritedParent, resources[1], 0, item->position.x, item->position.y, item->fadeAmount, item->depth);
        campD8DrawSprite(inheritedParent, resources[1], 0xd, 408.0f + item->position.x - 392.0f, item->position.y, item->fadeAmount,
                      item->depth);
        campD8DrawSprite(inheritedParent, resources[1], configRow + 0xf, 47.0f + item->position.x - 392.0f, item->position.y, item->fadeAmount,
                      item->depth);
        campD8DrawSprite(inheritedParent, gCampResources[12], 0, 102.0f + item->position.x, (f32)0x19f + item->position.y - (f32)0x181,
                      item->fadeAmount, item->depth);
        campD8DrawSprite(inheritedParent, gCampResources[12], 1, (f32)0x231 + item->position.x - 392.0f,
                      (f32)0x19f + item->position.y - (f32)0x181, item->fadeAmount, item->depth);
        break;
    }
}
