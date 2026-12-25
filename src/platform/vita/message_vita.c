/* See message_vita.h. A frame buffer the CPU writes, as VitaSDK's debug screen does, with that sample's 8x8 font at twice its size. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>

#include "debugScreen.h"
#include "debugScreenFont.c"
#include "message_vita.h"

#define FRAME_BYTES (2u * 1024u * 1024u) /* 960x544x4, rounded up to the video memory's 256 KiB and contiguous memory's 1 MiB */
#define SCALE 2
#define CELL (8 * SCALE)
#define LINE_HEIGHT (CELL + 8)
#define MARGIN 48
#define COLUMNS ((SCREEN_WIDTH - 2 * MARGIN) / CELL)
#define WHITE 0xffffffffu
#define DARK_BLUE 0xff401808u /* not black: a black screen looks like a hang */
#define BUTTONS (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE | SCE_CTRL_START)

static uint32_t *frame_memory(SceUID *owner)
{
    void *base = NULL;
    SceUID block = sceKernelAllocMemBlock("p3vita message", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FRAME_BYTES, NULL);

    if (block < 0) { /* the renderer may hold all the video memory */
        block = sceKernelAllocMemBlock("p3vita message", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, FRAME_BYTES, NULL);
    }
    *owner = block;
    return block >= 0 && sceKernelGetMemBlockBase(block, &base) >= 0 ? base : NULL;
}

static void draw_glyph(uint32_t *pixels, int x, int y, unsigned char c)
{
    const unsigned char *glyph = psvDebugScreenFont.glyphs + (c - psvDebugScreenFont.first) * 8;

    for (int row = 0; row < CELL; row++) {
        for (int column = 0; column < CELL; column++) {
            if (glyph[row / SCALE] & (0x80 >> (column / SCALE))) {
                pixels[(y + row) * SCREEN_WIDTH + x + column] = WHITE;
            }
        }
    }
}

/* The characters of `text` that fit on one line: up to a newline, else up to the last space that fits, else a full line. */
static int line_length(const char *text)
{
    const int length = (int)strcspn(text, "\n");
    int fit = COLUMNS;

    if (length <= COLUMNS) {
        return length;
    }
    while (fit > 0 && text[fit] != ' ') {
        fit--;
    }
    return fit > 0 ? fit : COLUMNS;
}

static void draw_text(uint32_t *pixels, const char *text)
{
    for (int y = MARGIN; *text != '\0' && y + CELL <= SCREEN_HEIGHT - MARGIN; y += LINE_HEIGHT) {
        const int length = line_length(text);

        for (int i = 0; i < length; i++) {
            draw_glyph(pixels, MARGIN + i * CELL, y, (unsigned char)text[i]);
        }
        text += length;
        text += *text == '\n' || *text == ' ';
    }
}

/* Set again every frame: a frame the renderer still had queued would replace it. */
static unsigned show_and_read_buttons(const SceDisplayFrameBuf *frame)
{
    SceCtrlData pad = {0};

    sceDisplaySetFrameBuf(frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    sceCtrlPeekBufferPositive(0, &pad, 1);
    return pad.buttons & BUTTONS;
}

/* A screen with the text and `foot` under it; base NULL when there is no memory for one. */
static SceDisplayFrameBuf text_screen(const char *text, const char *foot, SceUID *owner)
{
    char shown[1400];
    uint32_t *pixels = frame_memory(owner);
    const SceDisplayFrameBuf frame = {.size = sizeof frame, .base = pixels, .pitch = SCREEN_WIDTH, .pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,
                                      .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT};

    fprintf(stderr, "p3vita: message to the player: %s\n", text);
    if (pixels == NULL) {
        fprintf(stderr, "p3vita: no memory to show it\n");
        return frame;
    }
    snprintf(shown, sizeof shown, "Persona 3 FES\n\n%s%s", text, foot);
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++) {
        pixels[i] = DARK_BLUE;
    }
    draw_text(pixels, shown);
    return frame;
}

static SceUID sNotice = -1;
static const void *sNoticePixels;

void p3vita_notice(const char *text)
{
    const SceDisplayFrameBuf frame = text_screen(text, "", &sNotice);

    sNoticePixels = frame.base;
    if (frame.base != NULL) {
        sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    }
}

static int notice_displayed(SceDisplaySetBufSync when)
{
    SceDisplayFrameBuf now = {.size = sizeof now};

    return sceDisplayGetFrameBuf(&now, when) < 0 || now.base == NULL || now.base == sNoticePixels;
}

void p3vita_notice_release(void)
{
    if (sNotice < 0 || notice_displayed(SCE_DISPLAY_SETBUF_IMMEDIATE) || notice_displayed(SCE_DISPLAY_SETBUF_NEXTFRAME)) {
        return;
    }
    sceKernelFreeMemBlock(sNotice);
    sNotice = -1;
}

static const void *show_until_pressed(const char *text, const char *foot, SceUID *owner)
{
    const SceDisplayFrameBuf frame = text_screen(text, foot, owner);

    if (frame.base != NULL) {
        while (show_and_read_buttons(&frame) != 0) { /* a button held since before the message does not close it */
        }
        while (show_and_read_buttons(&frame) == 0) {
        }
    }
    return frame.base;
}

void p3vita_message(const char *text)
{
    SceUID kept; /* until the process ends */

    (void)show_until_pressed(text, "\n\nPress X to close the game.", &kept);
}

void p3vita_message_continue(const char *text)
{
    SceUID owner;
    const void *pixels = show_until_pressed(text, "\n\nPress X to continue.", &owner);

    if (pixels != NULL) { /* still on the display: it goes as a notice does */
        p3vita_notice_release();
        sNotice = owner;
        sNoticePixels = pixels;
    }
}
