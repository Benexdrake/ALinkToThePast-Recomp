/* A Link to the Past 16:9 mod (plugin "alttp.widescreen"). */
#ifndef ALTTP_WIDESCREEN_H
#define ALTTP_WIDESCREEN_H

#include "snes/ppu.h"

enum { kAlttpWsFrameWidth = 398, kAlttpWsFrameHeight = 224 };

int AlttpWsActive(void);
int AlttpWsHudShown(void);
int AlttpWsFrameWidth(void);
/* Call every frame in GameDrawPpuFrame, after PpuSetExtraSpace ran. */
void AlttpWsApplyPolicy(Ppu *ppu);

#endif
