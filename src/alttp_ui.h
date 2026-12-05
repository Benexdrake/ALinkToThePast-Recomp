#ifndef ALTTP_UI_H
#define ALTTP_UI_H
#include "ppu.h"
/* Seitenflaechen: Hintergrundbild + Rahmen um die HUD-Gruppen. Nach dem PPU-Draw aufrufen. */
void AlttpUiDraw(Ppu *ppu);
void AlttpUiFinish(Ppu *ppu);
/* Panel-Geometrie (Rahmenkoordinaten), gemeinsam mit Layout und Minimap. */
enum { kUiSide = 71, kUiPanelW = 64, kUiMapY = 138, kUiMapH = 64, kUiOwMapY = 152 /* Oberwelt: bündig mit dem Zähler-Panel links (Unterkante 216) */ };
#endif
