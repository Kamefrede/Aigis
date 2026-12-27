/* The port's side of include/p4pc/sound_call.h. */
#include <stdio.h>
#include <stdlib.h>

#include "p4pc/guest.h"
#include "p4pc/sound_call.h"
#include "sound/p4snd.h"

#define TEXT_SIZE 128u

extern uint8_t H_Snd_PlayBgm(int16_t id, int32_t unused);
extern uint8_t H_Snd_PlayFile(int16_t channel, const char *name);
extern uint8_t H_Snd_PlayBgmVolumeFile(int16_t channel, const char *name);
extern uint8_t H_Snd_StartAfsTrack(uint32_t bank, uint32_t channel, uint32_t id);
extern uint8_t H_Snd_StartMemoryStream(int16_t channel, void *data, int16_t index);
extern void H_Snd_PlaySeCue(int32_t bank, int32_t slot, int32_t set, int32_t sequence);
extern void H_Snd_StopChannelFade10(int16_t channel);
extern void *H_Snd_CreateAfsLoadTask(void *parent, int32_t partition, void *info, uint32_t unused, int32_t major, int32_t minor);
extern uint32_t H_Snd_PollAndDestroyCompletedAfsLoad(void *task);
extern void *H_Cdvd_Request(const char *path, uint32_t mode);
extern uint8_t H_Snd_LoadBankFromMemory(int32_t slot, void *hd, uint32_t hd_size, void *bd, uint32_t bd_size, void *sq, uint32_t sq_size);
extern uint32_t H_Snd_IsBankSlotReady(int32_t slot);
extern uint32_t H_Cdvd_Destroy(void *request);

static uint32_t result;

void p4pc_sound_call(int function, const uint32_t a[SOUND_CALL_ARGS], const char *text)
{
    static char *name;

    if (name == NULL && (name = p4_guest_stack_alloc(TEXT_SIZE)) == NULL) {
        fprintf(stderr, "p4pc: no guest memory for the step sound\n");
        exit(1);
    }
    snprintf(name, TEXT_SIZE, "%s", text);
    result = 0;
    if (getenv("P4PC_SOUND_LOG") != NULL) {
        fprintf(stderr, "[snd t=%llu] script call %d %u %u %u %u\n", (unsigned long long)p4snd_frames_rendered(), function, (unsigned)a[0], (unsigned)a[1],
                (unsigned)a[2], (unsigned)a[3]);
    }
    switch (function) {
    case SOUND_CALL_BGM: H_Snd_PlayBgm((int16_t)a[0], 0); break;
    case SOUND_CALL_FILE: H_Snd_PlayFile((int16_t)a[0], name); break;
    case SOUND_CALL_BGM_FILE: H_Snd_PlayBgmVolumeFile((int16_t)a[0], name); break;
    case SOUND_CALL_MEMBER: H_Snd_StartAfsTrack(a[0], a[1], a[2]); break;
    case SOUND_CALL_MEMORY: H_Snd_StartMemoryStream((int16_t)a[0], P4_G2H(a[1]), (int16_t)a[2]); break;
    case SOUND_CALL_CUE: H_Snd_PlaySeCue((int32_t)a[0], (int32_t)a[1], (int32_t)a[2], (int32_t)a[3]); break;
    case SOUND_CALL_STOP: H_Snd_StopChannelFade10((int16_t)a[0]); break;
    case SOUND_CALL_ARCHIVE: result = P4_H2G(H_Snd_CreateAfsLoadTask(NULL, (int32_t)a[1], NULL, a[3], (int32_t)a[4], (int32_t)a[5])); break;
    case SOUND_CALL_ARCHIVE_DONE: result = H_Snd_PollAndDestroyCompletedAfsLoad(P4_G2H(a[0])); break;
    case SOUND_CALL_LOAD: result = P4_H2G(H_Cdvd_Request(name, 0)); break;
    case SOUND_CALL_BANK:
        H_Snd_LoadBankFromMemory((int32_t)a[0], P4_G2H(a[1]), a[2], P4_G2H(a[3]), a[4], P4_G2H(a[5]), a[6]);
        break;
    case SOUND_CALL_BANK_DONE: result = H_Snd_IsBankSlotReady((int32_t)a[0]); break;
    case SOUND_CALL_FREE: H_Cdvd_Destroy(P4_G2H(a[0])); break;
    }
}

uint32_t p4pc_sound_result(void) { return result; }
