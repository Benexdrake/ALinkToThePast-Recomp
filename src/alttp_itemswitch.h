#ifndef ALTTP_ITEMSWITCH_H
#define ALTTP_ITEMSWITCH_H
#include <stdint.h>
/* [0] = previous, [1] = next owned item: HUD icon tilemap words TL TR BL BR. */
extern uint16_t g_alttpNavWords[2][4];
extern int g_alttpNavValid[2];
#endif
