/* The game's side of vita_pad_test.c: the decompilation's own pad and field code, apart because its headers clash with the host's. */
#ifndef VITA_PAD_GAME_H
#define VITA_PAD_GAME_H

#include <stdint.h>

/* What the game's screens test after its pad update: the four button sets of HPad.btn and the three of HPad.virtualBtn (h_pad.h). */
typedef struct {
    uint16_t pressed, justPressed, repeat;
    uint16_t stickPressed, stickJustPressed, stickRepeat;
    uint8_t lx, ly, rx, ry;
} GamePad;

/* What the hero and the camera do in one update of the field. */
typedef struct {
    float speed;   /* 0 stands, 13 walks, above that runs */
    float heading; /* degrees, the stick's */
    float camera;  /* the turn about the hero */
    int step;      /* a 90-degree step of the camera (-1, 1), or 2: behind the hero */
} GameField;

/* The game's bits (h_pad.h), as the packet's two button bytes give them. */
enum {
    GAME_L2 = 0x0001, GAME_R2 = 0x0002, GAME_L1 = 0x0004, GAME_R1 = 0x0008, GAME_TRIANGLE = 0x0010, GAME_CIRCLE = 0x0020, GAME_CROSS = 0x0040,
    GAME_SQUARE = 0x0080, GAME_SELECT = 0x0100, GAME_L3 = 0x0200, GAME_R3 = 0x0400, GAME_START = 0x0800, GAME_UP = 0x1000, GAME_RIGHT = 0x2000,
    GAME_DOWN = 0x4000, GAME_LEFT = 0x8000,
};

/* The pad the game's scePadRead reads: the port's (src/platform/pad/ps2_pad.c), or a packet in place of a PS2's. */
typedef int32_t (*GamePadRead)(int32_t port, int32_t slot, uint8_t *packet);
void game_start(GamePadRead read);
GamePad game_frame(void);
GameField game_field(int invertCamera);

#endif
