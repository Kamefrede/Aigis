/* comb: takes the combs out of a movie's pictures.
 *
 * Most films are 24 pictures a second brought to 30 for TV: two pictures of five hold two moments, one on the even and one on the odd
 * lines. A TV shows the lines in turn. A screen that shows them together has stripes at every moving edge. The odd lines of the
 * picture before complete the even lines of such a picture, so the film's own picture comes back without waiting for the next one.
 * A few films have moments that no other picture completes: there the odd lines are held between the even lines around them. */
#ifndef P4PC_MOVIE_COMB_H
#define P4PC_MOVIE_COMB_H

#include <stdint.h>

#define P4COMB_MAX_WIDTH 640
#define P4COMB_MAX_HEIGHT 448
#define P4COMB_TILE_W 16
#define P4COMB_TILE_H 32
#define P4COMB_COLUMNS (P4COMB_MAX_WIDTH / P4COMB_TILE_W)

/* A 4:2:0 picture. */
typedef struct P4CombPicture {
    int width, height;
    uint8_t *plane[3];
    int stride[3];
} P4CombPicture;

typedef enum P4CombKind {
    P4COMB_NONE,
    P4COMB_WEAVE, /* the odd lines of the picture before complete it */
    P4COMB_FILL   /* nothing completes it: its odd lines are held between the even ones */
} P4CombKind;

/* `before` is the decoded (not the cleaned) picture before `now`, of the same size. Reads both, writes neither. */
P4CombKind p4comb_test(const P4CombPicture *now, const P4CombPicture *before);

/* Writes `now` without its combs to `out`. `before_combed`: the test found combs in `before` too. Only for a kind other than P4COMB_NONE. */
void p4comb_clean(const P4CombPicture *now, const P4CombPicture *before, int before_combed, P4CombKind kind, const P4CombPicture *out);

#endif
