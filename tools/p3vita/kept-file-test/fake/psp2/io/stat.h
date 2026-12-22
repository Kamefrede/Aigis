#pragma once
#include "fcntl.h"
typedef struct { SceOff st_size; } SceIoStat;
int sceIoGetstatByFd(SceUID fd, SceIoStat *stat);
