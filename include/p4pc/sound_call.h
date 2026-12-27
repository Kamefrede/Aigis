/* The game's own sound functions, for the step `sound` of an input script (src/platform/p3_sound_call.c, tools/p3vita/pcsx2/engine.c). */
#ifndef P4PC_SOUND_CALL_H
#define P4PC_SOUND_CALL_H

#include <stdint.h>

/* In the order of the addresses in tools/p3vita/pcsx2/engine.c. */
enum {
    SOUND_CALL_BGM,          /* H_Snd_PlayBgm(track, 0) */
    SOUND_CALL_FILE,         /* H_Snd_PlayFile(channel, TEXT) */
    SOUND_CALL_BGM_FILE,     /* H_Snd_PlayBgmVolumeFile(channel, TEXT) */
    SOUND_CALL_MEMBER,       /* H_Snd_StartAfsTrack(partition, channel, member) */
    SOUND_CALL_MEMORY,       /* H_Snd_StartMemoryStream(channel, data, index) */
    SOUND_CALL_CUE,          /* H_Snd_PlaySeCue(bank, cue slot, set, sequence) */
    SOUND_CALL_STOP,         /* H_Snd_StopChannelFade10(channel) */
    SOUND_CALL_ARCHIVE,      /* H_Snd_CreateAfsLoadTask(0, partition, 0, 2, major, minor) */
    SOUND_CALL_ARCHIVE_DONE, /* H_Snd_PollAndDestroyCompletedAfsLoad(task) */
    SOUND_CALL_LOAD,         /* H_Cdvd_Request(TEXT, 0) */
    SOUND_CALL_BANK,         /* H_Snd_LoadBankFromMemory(slot, hd, size, bd, size, sq, size) */
    SOUND_CALL_BANK_DONE,    /* H_Snd_IsBankSlotReady(slot) */
    SOUND_CALL_FREE,         /* H_Cdvd_Destroy(request) */
};
#define SOUND_CALL_ARGS 8

/* Calls one of them with addresses of the game's memory. An argument that is SOUND_CALL_TEXT becomes the address of `text`. The original runs the call
 * at the end of this game frame, so the result is there at the next one. */
#define SOUND_CALL_TEXT 0xffffffffu
void p4pc_sound_call(int function, const uint32_t arguments[SOUND_CALL_ARGS], const char *text);
uint32_t p4pc_sound_result(void);

#endif
