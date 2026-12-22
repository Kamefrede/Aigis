/* p4pc_anim_frames (src/platform/ee_float.c): a clip's time in frames on a thread in the EE's scalar mode (round toward zero), as the game reads it.
 *
 *     clang -m32 -O2 -DP4PC_EE_FLOAT_IMPL=1 -Iinclude tools/p3/tests/anim_frames_test.c src/platform/ee_float.c -lm -o anim_frames_test
 *
 * The field gun swing of The Answer is 44 frames (1.4666667 s) and ends at frame 44 of field/table/enemy_aegis.bin: 43.999996 leaves the hero
 * in the swing for ever. The plain division is checked to give that, so the test fails if the thread is not in the mode of the game. */
#include <stdio.h>

#include "p4pc/hostmath.h"

float p4pc_anim_frames(float time, float frame_duration);

int main(void)
{
    volatile float swing = 1.4666667f;
    volatile float frame_duration = 1.0f / 30.0f;
    float plain;
    float frames;

    if (!p4pc_fpu_ee_mode()) {
        fprintf(stderr, "anim_frames_test: no EE float mode on this target\n");
        return 1;
    }
#if defined(__SSE__)
    __asm__ volatile("movss %1, %%xmm0\n\tdivss %2, %%xmm0\n\tmovss %%xmm0, %0" : "=m"(plain) : "m"(swing), "m"(frame_duration) : "xmm0");
#else
    plain = swing / frame_duration;
#endif
    frames = p4pc_anim_frames(swing, frame_duration);
    if ((unsigned)plain != 43u || (unsigned)frames != 44u) {
        fprintf(stderr, "anim_frames_test: FAIL, plain %.7f (43.999996), frames %.7f (44)\n", plain, frames);
        return 1;
    }
    printf("anim_frames_test: ok\n");
    return 0;
}
