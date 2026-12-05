/* Dungeon minimap drawn into the render buffer (right side area).
 *
 * Uses the game's own dungeon-map data (DE ROM, bank $0A, routine at $0A:E5DB..E80D that builds the
 * map screen): per dungeon ($040C) and floor ($A4) a 5x5 list of room ids ($0A:F620 + 25*floor, 0x0F =
 * empty), per room a shape index ($0A:FBFF list, counted over the whole dungeon list) and per shape four
 * tile words ($0A:F024 + shape*8: TL TR BL BR). A quadrant is shown when the player owns the dungeon's
 * map ($7EF368 & $00:9860[dungeon]) or the room's quadrant bit in $7EF000+2*room (low nibble 8/4/2/1) is
 * set. Tile graphics/palette are the map screen's (alttp_minimap_gfx.h). */
#include "alttp_minimap.h"
#include "alttp_widescreen.h"
#include "alttp_ui.h"
#include "alttp_minimap_gfx.h"
#include "alttp_owmap_gfx_light.h"
#include "common_rtl.h"
#include <stdint.h>
#include <string.h>

#define RAM8(a)  ((int)g_ram[(a)])
#define RAM16(a) ((int)(g_ram[(a)] | (g_ram[(a) + 1] << 8)))

static int RomB(int bank, int addr) { return g_rom[((bank & 0x7F) * 0x8000) + (addr - 0x8000)]; }
static int RomW(int bank, int addr) { return RomB(bank, addr) | (RomB(bank, addr + 1) << 8); }

static void Px(Ppu *ppu, int x, int y, uint32_t rgb)
{
    if (x < 0 || y < 0 || x >= AlttpWsFrameWidth() || y >= 224) return;
    *(uint32_t *)(ppu->renderBuffer + (size_t)y * ppu->renderPitch + (size_t)x * 4) = rgb;
}

static void Rect(Ppu *ppu, int x, int y, int w, int h, uint32_t rgb)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) Px(ppu, x + i, y + j, rgb);
}

static void Dim(Ppu *ppu, int x, int y, int w, int h)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            if (x + i < 0 || y + j < 0 || x + i >= AlttpWsFrameWidth() || y + j >= 224) continue;
            uint32_t *p = (uint32_t *)(ppu->renderBuffer + (size_t)(y + j) * ppu->renderPitch + (size_t)(x + i) * 4);
            *p = (*p >> 2) & 0x003F3F3F;
        }
}

/* Pixel (0..15 palette index) of a map tile word at (px,py) within the 8x8 tile. */
static int TilePixel(int word, int px, int py)
{
    int id = word & 0x3FF;
    if (id < MM_FIRST_TILE || id >= MM_FIRST_TILE + MM_NUM_TILES) return 0;
    if (word & 0x4000) px = 7 - px;
    if (word & 0x8000) py = 7 - py;
    const uint8_t *t = kMmTiles[id - MM_FIRST_TILE];
    int bit = 7 - px;
    return ((t[py * 2] >> bit) & 1) | (((t[py * 2 + 1] >> bit) & 1) << 1) |
           (((t[16 + py * 2] >> bit) & 1) << 2) | (((t[16 + py * 2 + 1] >> bit) & 1) << 3);
}

/* Four tile words of one map cell (blank = 0x0B00). Returns 0 if the cell is empty. */
static int CellWords(int dungeon, int idx, int cell, int hasMap, int *roomOut, int w[4])
{
    const int list = RomW(0x0A, 0xF620 + dungeon);
    const int floorOff = RomW(0x0A, 0xF610 + idx * 2);
    const int room = RomB(0x0A, list + floorOff + cell);
    *roomOut = room;
    if (room == 0x0F) return 0;
    int c8 = 0;
    for (int i = 0; i < 0x100; i++) {
        int b = RomB(0x0A, list + i);
        if (b == 0x0F) continue;
        if (b == room) break;
        c8++;
    }
    const int shape = RomB(0x0A, RomW(0x0A, 0xFBFF + dungeon) + c8);
    const int tab = 0xF024 + shape * 8;
    const int nib = RAM16(0xF000 + 2 * room) & 0x0F;
    static const int kBit[4] = { 8, 4, 2, 1 };
    int any = 0;
    for (int q = 0; q < 4; q++) {
        int t = RomW(0x0A, tab + q * 2);
        int out = 0x0B00;
        if (t != 0x0B00) {
            if (nib & kBit[q]) out = t;
            else if (hasMap) out = (t & 0x1000) ? ((t & 0xE3FF) | 0x0C00) : (t + 0x0400);
        }
        w[q] = out;
        if (out != 0x0B00) any = 1;
    }
    return any;
}


/* 5x7 glyphs for the floor label: 0-9, K, S (bit 4 = left column). */
static const uint8_t kGlyph[12][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
};
static void Glyph(Ppu *ppu, int x, int y, int g, uint32_t rgb)
{
    for (int r = 0; r < 7; r++)
        for (int c = 0; c < 5; c++)
            if (kGlyph[g][r] & (0x10 >> c)) Px(ppu, x + c, y + r, rgb);
}
/* Floor label: $A4 >= 0 -> "<n>S" (n = $A4 + 1), negative -> "K<n>". */
static void FloorLabel(Ppu *ppu)
{
    int a4 = (int8_t)RAM8(0xA4);
    int n = a4 >= 0 ? a4 + 1 : -a4;
    if (n > 9) n = 9;
    const int x = AlttpWsFrameWidth() - 71 + 4, y = 207;
    if (a4 >= 0) { Glyph(ppu, x, y, n, 0xFFFFFF); Glyph(ppu, x + 6, y, 11, 0xFFFFFF); }
    else         { Glyph(ppu, x, y, 10, 0xFFFFFF); Glyph(ppu, x + 6, y, n, 0xFFFFFF); }
}

/* Overworld: window of 56x56 px of the game's own world map (Mode 7 image dumped from VRAM, 1:1) that follows Link.
 * 1 map px = 16 world px, world (0,0) = map px (126,130) (calibrated on two in-game markers). $20/$22 = Link's
 * absolute Y/X. The stored crop (tools/gen_owmap.py, CROP_*) starts at OWMAP_X0/Y0 and is OWMAP_S px square.
 * Dark world: until its map is dumped (gen_owmap.py ... dark) the light map is shown tinted purple. */
#define OWMAP_X0 94
#define OWMAP_Y0 98
#define OWMAP_S  320
static void OverworldDraw(Ppu *ppu, unsigned frame)
{
    const int dark = (RAM8(0x8A) & 0x40) != 0;
    const int size = 56;   /* Panelrahmen (3 px) + 1 px Abstand bleiben frei */
    const int ox = AlttpWsFrameWidth() - 3 - kUiPanelW + (kUiPanelW - size) / 2, oy = kUiOwMapY + (kUiMapH - size) / 2;
    const int mx = ((RAM16(0x22) & 0x0FFF) >> 4) + 126, my = ((RAM16(0x20) & 0x0FFF) >> 4) + 130;   /* Link on the map */
    int wx = mx - size / 2, wy = my - size / 2;                                                        /* window top-left */
    if (wx < OWMAP_X0) wx = OWMAP_X0; if (wx > OWMAP_X0 + OWMAP_S - size) wx = OWMAP_X0 + OWMAP_S - size;
    if (wy < OWMAP_Y0) wy = OWMAP_Y0; if (wy > OWMAP_Y0 + OWMAP_S - size) wy = OWMAP_Y0 + OWMAP_S - size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            uint32_t c = kOwPalLight[kOwMapLight[(wy - OWMAP_Y0 + y) * OWMAP_S + (wx - OWMAP_X0 + x)]];
            if (dark) c = (((c >> 16) & 0xFF) * 3 / 4 + 40) << 16 | (((c >> 8) & 0xFF) / 2) << 8 | (((c & 0xFF) * 3 / 4) + 60);
            Px(ppu, ox + x, oy + y, c);
        }
    const int lx = ox + (mx - wx), ly = oy + (my - wy);
    const uint32_t c = (frame & 16) ? 0xFFFFFF : 0xE02010;
    Rect(ppu, lx - 2, ly - 2, 5, 5, 0x000000);
    Rect(ppu, lx - 1, ly - 1, 3, 3, c);
}

void AlttpMinimapDraw(Ppu *ppu)
{
    static unsigned s_frame;
    s_frame++;
    if (!AlttpWsActive() || !ppu->renderBuffer) return;
    /* in the pause menu / map (module 0xE) $010C holds the module to return to */
    const int mod = RAM8(0x10) == 0x0E ? RAM8(0x010C) : RAM8(0x10);
    if (mod == 9 && RAM8(0x1B) == 0 && !(RAM8(0x10) == 0x0E && RAM8(0x11) == 3)) { OverworldDraw(ppu, s_frame); return; }
    if (mod != 7 || RAM8(0x1B) == 0) return;
    if (RAM8(0x10) == 0x0E && RAM8(0x11) == 3) return;   /* dungeon map screen */
    const int dungeon = RAM8(0x040C);
    if (dungeon > 0x1A || (dungeon & 1)) return;
    FloorLabel(ppu);
    const int idx = ((RomB(0x0A, 0xF5F4 + dungeon) & 0x0F) + RAM8(0xA4)) & 0xFF;
    if (idx >= 8) return;
    const int hasMap = (RAM16(0xF368) & RomW(0x00, 0x9860 + dungeon)) != 0;

    int words[25][4], shown[25], room[25];
    int c0 = 5, c1 = -1, r0 = 5, r1 = -1;
    for (int i = 0; i < 25; i++) {
        shown[i] = CellWords(dungeon, idx, i, hasMap, &room[i], words[i]);
        if (!shown[i]) continue;
        int cx = i % 5, cy = i / 5;
        if (cx < c0) c0 = cx; if (cx > c1) c1 = cx;
        if (cy < r0) r0 = cy; if (cy > r1) r1 = cy;
    }
    if (c1 < 0) return;

    /* the game maps a few special rooms to another room for the cursor */
    int curRoom = RAM8(0xA0);
    if (curRoom == 0x4F) curRoom = 0xBE; else if (curRoom == 0xA7) curRoom = 0x77; else if (curRoom == 0x89) curRoom = 0xA9;

    /* max 3x3 cells, 16 px each, window follows the current room (clamped to the used grid) */
    int cur = 0, curCx = c0, curCy = r0;
    for (int i = 0; i < 25; i++) if (shown[i] && room[i] == curRoom) { cur = 1; curCx = i % 5; curCy = i / 5; }
    (void)cur;
    int wc0 = curCx - 1, wr0 = curCy - 1;
    if (c1 - c0 + 1 > 3) { if (wc0 > c1 - 2) wc0 = c1 - 2; if (wc0 < c0) wc0 = c0; } else wc0 = c0;
    if (r1 - r0 + 1 > 3) { if (wr0 > r1 - 2) wr0 = r1 - 2; if (wr0 < r0) wr0 = r0; } else wr0 = r0;
    c0 = wc0; r0 = wr0;
    const int gw = (c1 - c0 + 1 > 3) ? 3 : c1 - c0 + 1, gh = (r1 - r0 + 1 > 3) ? 3 : r1 - r0 + 1;
    const int boxW = kUiPanelW, boxH = kUiMapH;
    const int bx = AlttpWsFrameWidth() - 3 - boxW, by = kUiMapY;
    const int half = 0;
    const int cellPx = 16;
    const int ox = bx + (boxW - gw * cellPx) / 2, oy = by + (boxH - gh * cellPx) / 2;

    for (int cy = 0; cy < gh; cy++)
        for (int cx = 0; cx < gw; cx++) {
            int i = (r0 + cy) * 5 + (c0 + cx);
            int x0 = ox + cx * cellPx, y0 = oy + cy * cellPx;
            if (!shown[i]) continue;
            for (int q = 0; q < 4; q++) {
                int w = words[i][q];
                if (w == 0x0B00) continue;
                int pal = (w >> 10) & 7;
                int tx = x0 + (q & 1) * (cellPx / 2), ty = y0 + (q >> 1) * (cellPx / 2);
                if (!half) {
                    for (int py = 0; py < 8; py++)
                        for (int px = 0; px < 8; px++) {
                            int c = TilePixel(w, px, py);
                            if (c) Px(ppu, tx + px, ty + py, kMmPal[pal * 16 + c]);
                        }
                } else {
                    for (int py = 0; py < 4; py++)
                        for (int px = 0; px < 4; px++) {
                            int c = 0;
                            for (int k = 0; k < 4 && !c; k++) c = TilePixel(w, px * 2 + (k & 1), py * 2 + (k >> 1));
                            if (c) Px(ppu, tx + px, ty + py, kMmPal[pal * 16 + c]);
                        }
                }
            }
            if (room[i] == curRoom) {
                /* Link: position inside the room (512 x 512 px) -> 16 x 16 map px */
                int lx = ((RAM16(0x22) & 0x1E0) >> 5), ly = ((RAM16(0x20) & 0x1E0) >> 5);
                if (half) { lx >>= 1; ly >>= 1; }
                uint32_t c = (s_frame & 16) ? 0xFFFFFF : 0xFFE040;
                Rect(ppu, x0 + lx - 1, y0 + ly - 1, 2, 2, c);
            }
        }
}
