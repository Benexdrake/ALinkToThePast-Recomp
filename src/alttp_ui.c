/* Seiten-UI im 16:9-Rahmen: Hintergrundbild (Background.png, eingebettet) hinter den schwarzen Seitenflaechen
 * plus goldene Rahmen mit dunkler Fuellung um die HUD-Gruppen. Arbeitet als Nachbearbeitung im renderBuffer:
 * nur reinschwarze Pixel (Backdrop) werden ersetzt, das vom PPU gezeichnete HUD bleibt erhalten. */
#include "alttp_ui.h"
#include "alttp_widescreen.h"
#include "alttp_bg_gfx.h"
#include "common_rtl.h"
#include "alttp_itemswitch.h"
#include <stdint.h>
#include <string.h>

#define RAM8(a) ((int)g_ram[(a)])

static uint32_t *Pix(Ppu *ppu, int x, int y)
{
    return (uint32_t *)(ppu->renderBuffer + (size_t)y * ppu->renderPitch + (size_t)x * 4);
}

static uint32_t Scale(uint32_t c, int b)   /* b 0..15 */
{
    if (b >= 15) return c;
    uint32_t r = ((c >> 16) & 255) * (b + 1) / 16, g = ((c >> 8) & 255) * (b + 1) / 16, bl = (c & 255) * (b + 1) / 16;
    return (r << 16) | (g << 8) | bl;
}

typedef struct { int x, y, w, h; } Rc;

/* Dungeon title above the minimap: uppercase 5x7 font (A-Z, umlauts spelled AE/OE/UE), up to two lines. */
static const uint8_t kFont[26][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}
};
static const char *const kDungeonName[14][2] = {
    {"KANAL", ""}, {"HYRULE", "SCHLOSS"}, {"OST", "PALAST"}, {"WUESTEN", "PALAST"}, {"AGAHNIMS", "TURM"},
    {"SUMPF", "PALAST"}, {"PALAST DER", "FINSTERNIS"}, {"SUMPF DES", "ELENDS"}, {"SCHAEDEL", "WALD"},
    {"EIS", "PALAST"}, {"TURM VON", "HERA"}, {"DIEBES", "STADT"}, {"TURTLE", "ROCK"}, {"GANONS", "TURM"},
};

static void TextLine(Ppu *ppu, const char *t, int cx, int y, int b)
{
    const int len = (int)strlen(t), x0 = cx - (len * 6 - 1) / 2;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < len; i++) {
            if (t[i] < 'A' || t[i] > 'Z') continue;
            const int px = x0 + i * 6 + (pass ? 0 : 1), py = y + (pass ? 0 : 1);
            const uint32_t col = pass ? Scale(0xF0E2B0, b) : Scale(0x101018, b);
            for (int r = 0; r < 7; r++)
                for (int c = 0; c < 5; c++)
                    if (kFont[t[i] - 'A'][r] & (0x10 >> c)) *Pix(ppu, px + c, py + r) = col;
        }
}

/* Small item slot: dark box with gold border (16x16) and the button letter below it. */
static void Slot(Ppu *ppu, int x, int y, char letter, int b)
{
    static const uint8_t kL[7] = { 0x10,0x10,0x10,0x10,0x10,0x10,0x1F }, kR[7] = { 0x1E,0x11,0x11,0x1E,0x14,0x12,0x11 };
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++) {
            if ((i == 0 || i == 15) && (j == 0 || j == 15)) continue;
            int edge = i == 0 || j == 0 || i == 15 || j == 15;
            *Pix(ppu, x + i, y + j) = Scale(edge ? 0xB08428 : 0x1C1C22, b);
        }
    const uint8_t *g = letter == 'L' ? kL : kR;
    for (int r = 0; r < 7; r++)
        for (int c = 0; c < 5; c++)
            if (g[r] & (0x10 >> c)) *Pix(ppu, x + 5 + c, y + 19 + r) = Scale(0xC8C8C8, b);
}

/* HUD item icon (2x2 BG3 tiles, 2bpp) in 3/4 size and dimmed. */
static void NavIcon(Ppu *ppu, const uint16_t w[4], int x0, int y0, int b)
{
    const int chr = ((ppu->bgTileAdr >> 8) & 0xF) << 12;
    for (int py = 0; py < 12; py++)
        for (int px = 0; px < 12; px++) {
            int sx = px * 4 / 3, sy = py * 4 / 3;
            uint16_t t = w[(sy >> 3) * 2 + (sx >> 3)];
            int tx = sx & 7, ty = sy & 7;
            if (t & 0x4000) tx = 7 - tx;
            if (t & 0x8000) ty = 7 - ty;
            uint16_t row = ppu->vram[(chr + (t & 0x3FF) * 8 + ty) & 0x7FFF];
            int c = ((row >> (7 - tx)) & 1) | (((row >> (15 - tx)) & 1) << 1);
            if (!c) continue;
            uint16_t col = ppu->cgram[(((t >> 10) & 7) * 4 + c) & 255];
            if (!(col & 0x7FFF)) continue;
            uint32_t r = (col & 31) * 255 / 31, g = ((col >> 5) & 31) * 255 / 31, bl = ((col >> 10) & 31) * 255 / 31;
            *Pix(ppu, x0 + px, y0 + py) = (Scale(((r << 16) | (g << 8) | bl) & 0xFEFEFE, b) >> 1) & 0x7F7F7F;
        }
}

/* Zielfarbe eines Seitenpixels. ring=1: immer ueberschreiben, sonst nur wenn der PPU dort nichts gezeichnet hat. */
static uint32_t Target(const Rc *pn, int np, int x, int y, int b, int hud, int *ring)
{
    static const uint32_t kRing[3] = { 0xF0E2B0, 0xC8962E, 0x5A4010 };
    const int W = kAlttpWsFrameWidth;
    *ring = 0;
    if (hud) {
        if (x == kUiSide - 2 || x == W - kUiSide + 1) { *ring = 1; return Scale(0xC8962E, b); }
        if (x == kUiSide - 1 || x == W - kUiSide)     { *ring = 1; return Scale(0xF0E2B0, b); }
        for (int k = 0; k < np; k++) {
            int i = x - pn[k].x, j = y - pn[k].y;
            if (i < 0 || j < 0 || i >= pn[k].w || j >= pn[k].h) continue;
            int d = i; if (pn[k].w - 1 - i < d) d = pn[k].w - 1 - i; if (j < d) d = j; if (pn[k].h - 1 - j < d) d = pn[k].h - 1 - j;
            if ((i == 0 || i == pn[k].w - 1) && (j == 0 || j == pn[k].h - 1)) break;   /* abgerundete Ecke -> Hintergrund */
            if (d < 3) { *ring = 1; return Scale(kRing[d], b); }
            return Scale(0x2E2E36, b);
        }
    }
    return Scale(x < kUiSide ? kBgLeft[y * BG_SIDE_W + x] : kBgRight[y * BG_SIDE_W + (x - (W - kUiSide))], b);
}

/* Der PPU beschreibt nur die Zeilen/Pixel, die er braucht; der Rest des renderBuffer bleibt vom letzten Frame
 * stehen. Darum merkt sich der Mod pro Puffer, was er selbst hinterlassen hat: weicht ein Pixel davon ab (und
 * ist nicht schwarz), hat der PPU dort HUD gezeichnet und es bleibt. */
typedef struct { uint8_t *buf; uint32_t prev[224 * 2 * kUiSide]; uint8_t kept[224 * 2 * kUiSide]; int valid, lastHud; } Shadow;
static Shadow g_sh[2];

void AlttpUiDraw(Ppu *ppu)
{
    Shadow *sh = g_sh;
    if (!AlttpWsActive() || !ppu->renderBuffer || AlttpWsFrameWidth() != kAlttpWsFrameWidth) return;
    Shadow *S = NULL;
    for (int i = 0; i < 2 && !S; i++) if (sh[i].buf == ppu->renderBuffer) S = &sh[i];
    for (int i = 0; i < 2 && !S; i++) if (!sh[i].buf) { S = &sh[i]; S->buf = ppu->renderBuffer; S->valid = 0; }
    if (!S) { S = &sh[0]; S->buf = ppu->renderBuffer; S->valid = 0; }
    const int b = PPU_forcedBlank(ppu) ? 0 : PPU_brightness(ppu);
    const int W = kAlttpWsFrameWidth;
    const int hud = AlttpWsHudShown();
    if (S->lastHud != hud) { memset(S->kept, 0, sizeof S->kept); S->lastHud = hud; }
    const int mod = RAM8(0x10) == 0x0E ? RAM8(0x010C) : RAM8(0x10);
    const int dun = mod == 7 && !(RAM8(0x10) == 0x0E && RAM8(0x11) == 3) && RAM8(0x1B) != 0 && RAM8(0x040C) <= 0x1A && !(RAM8(0x040C) & 1);
    Rc pn[4]; int np = 0;
    pn[np++] = (Rc){ 3, 4, kUiPanelW, 54 };                          /* Herzen + Magie */
    pn[np++] = (Rc){ 3, 178, kUiPanelW, 38 };                        /* Zaehler */
    pn[np++] = (Rc){ W - 3 - kUiPanelW, 4, kUiPanelW, 54 };          /* Item-Box */
    const int ow = mod == 9 && RAM8(0x1B) == 0 && !(RAM8(0x10) == 0x0E && RAM8(0x11) == 3);
    if (dun || ow) pn[np++] = (Rc){ W - 3 - kUiPanelW, ow ? kUiOwMapY : kUiMapY, kUiPanelW, kUiMapH };   /* Minimap */
    for (int y = 0; y < 224; y++)
        for (int side = 0; side < 2; side++)
            for (int xi = 0; xi < kUiSide; xi++) {
                int x = side ? W - kUiSide + xi : xi;
                uint32_t *p = Pix(ppu, x, y);
                uint32_t *pv = &S->prev[(y * 2 + side) * kUiSide + xi];
                int ring;
                uint32_t t = Target(pn, np, x, y, b, hud, &ring);
                uint8_t *kp = &S->kept[(y * 2 + side) * kUiSide + xi];
                if (ring || *p == 0) { *p = t; *kp = 0; }
                else if (*kp || *p != *pv) *kp = 1;          /* HUD-Pixel des PPU: bleibt */
                else *p = t;                                 /* unveraenderter Rest vom letzten Frame: neu malen */
            }
    if (hud) {
        /* Rahmen oben/unten: das Spielbild fuellt alle 224 Zeilen, die Leisten liegen auf den 2 aeussersten Zeilen */
        static const int kRows[4] = { 0, 1, 222, 223 };
        for (int k = 0; k < 4; k++) {
            const int y = kRows[k], dy = y < 112 ? y : 223 - y;
            for (int x = kUiSide - 2; x <= W - kUiSide + 1; x++) {
                int dx = x - (kUiSide - 2); if (W - kUiSide + 1 - x < dx) dx = W - kUiSide + 1 - x;
                *Pix(ppu, x, y) = Scale((dx < dy ? dx : dy) == 0 ? 0xC8962E : 0xF0E2B0, b);   /* Gehrung an den Ecken */
            }
        }
    }
    if (hud && dun) {
        int d = RAM8(0x040C) / 2;
        if (d < 14) {
            TextLine(ppu, kDungeonName[d][0], W - 3 - kUiPanelW / 2, kUiMapY - 22, b);
            TextLine(ppu, kDungeonName[d][1], W - 3 - kUiPanelW / 2, kUiMapY - 12, b);
        }
    }
    if (hud) {
        const int cx = W - 3 - kUiPanelW / 2;
        Slot(ppu, cx - 28, 13, 'L', b);
        Slot(ppu, cx + 13, 13, 'R', b);
        if (g_alttpNavValid[0]) NavIcon(ppu, g_alttpNavWords[0], cx - 26, 15, b);
        if (g_alttpNavValid[1]) NavIcon(ppu, g_alttpNavWords[1], cx + 15, 15, b);
    }
}

/* Nach der Minimap: merkt sich den endgueltigen Stand der Seitenflaechen. */
void AlttpUiFinish(Ppu *ppu)
{
    if (!AlttpWsActive() || !ppu->renderBuffer || AlttpWsFrameWidth() != kAlttpWsFrameWidth) return;
    for (int i = 0; i < 2; i++) {
        Shadow *S = &g_sh[i];
        if (S->buf != ppu->renderBuffer) continue;
        for (int y = 0; y < 224; y++)
            for (int side = 0; side < 2; side++)
                for (int xi = 0; xi < kUiSide; xi++)
                    S->prev[(y * 2 + side) * kUiSide + xi] = *Pix(ppu, side ? kAlttpWsFrameWidth - kUiSide + xi : xi, y);
        S->valid = 1;
    }
}
