#ifndef ALTTP_MINIMAP_H
#define ALTTP_MINIMAP_H
#include "snes/ppu.h"
/* Call after the PPU frame was drawn into renderBuffer. */
void AlttpMinimapDraw(Ppu *ppu);
#endif
