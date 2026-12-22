/* The calls kept_file_vita.c makes, as kept_file_test.c implements them. */
#pragma once
#include <stdint.h>
typedef int SceUID;
typedef unsigned SceSize;
typedef int64_t SceOff;
#define SCE_O_RDONLY 1
SceUID sceIoOpen(const char *path, int flags, int mode);
int sceIoClose(SceUID fd);
int sceIoPread(SceUID fd, void *out, SceSize size, SceOff offset);
