/* The thread SDL runs the mixer's callback on in real-time play (src/platform/sound/p4snd_mixer.c audio_cb): which core it runs on, and P3VITA_AUDIO_CORE=0|1|2,
 * which pins it to that user core. Without the variable its affinity is SDL's, every user core. */
#ifndef P4PC_VITA_AUDIO_VITA_H
#define P4PC_VITA_AUDIO_VITA_H

/* At the start of every callback, on the audio thread. */
void p3vita_audio_callback(void);

/* The callbacks begun on each core since the last call (heartbeat.log). The kernel's current-CPU field cannot say it: it reads -1 for a thread that waits. */
void p3vita_audio_cores(unsigned begun[4]);

#endif
