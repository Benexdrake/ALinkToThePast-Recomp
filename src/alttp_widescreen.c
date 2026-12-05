/*
 * A Link to the Past 16:9 as a mod (package alttp.widescreen).
 *
 * Presentation only: the PPU renders 398x224, the simulation stays 256 wide.
 * Env ALTTP_WS (clamp|mirror|repeat) overrides the option for testing.
 */
#include "alttp_widescreen.h"

#include <stdlib.h>
#include <string.h>

#include "mod_runtime.h"
#include "common_rtl.h"

#define W8(a)  ((int)g_ram[(a)])
#define W16(a) ((int)(g_ram[(a)] | (g_ram[(a) + 1] << 8)))

enum { kPolicyMirror, kPolicyRepeat, kPolicyClamp, kPolicyNatural };

static int s_active;
static int s_policy = kPolicyNatural;
static int s_hudSides = 1;   /* UI layout: magic+hearts left, equipped item centred, counters right */
static int s_worldWide;      /* 0 = game view stays 4:3 (pillarbox), only the HUD uses the side areas */
static int s_ramp;
static int s_curL, s_curR, s_prevHs;
/* tiles are only streamed ~80 px ahead of the view during the scroll */
static int LeadMax(int total, int start)
{
    int cap = total < 72 ? total : 72;
    return cap > start ? cap - start : 0;
}
static int s_scrollOn, s_scrollHs, s_scrollL, s_scrollR;
enum { kRampFrames = 20 };
/* px of tilemap the game keeps valid beside the camera while it scrolls (tiles stream in late) */
enum { kValid = 88 };

static int ParsePolicy(const char *v, int fallback)
{
    if (!v || !v[0]) return fallback;
    if (!strcmp(v, "mirror")) return kPolicyMirror;
    if (!strcmp(v, "repeat")) return kPolicyRepeat;
    if (!strcmp(v, "clamp"))  return kPolicyClamp;
    if (!strcmp(v, "natural")) return kPolicyNatural;
    return fallback;
}

static void WsReset(void)
{
    s_active = 0;
    s_policy = kPolicyNatural;
}

static void WsActivate(void)
{
    char buf[32] = {0};
    s_active = 1;
    if (snes_mod_runtime_feature_option_value_c("alttp.widescreen", "widescreen",
                                                "edge_policy", buf, sizeof buf))
        s_policy = ParsePolicy(buf, kPolicyNatural);
    s_policy = ParsePolicy(getenv("ALTTP_WS"), s_policy);
    s_hudSides = 1;
    if (snes_mod_runtime_feature_option_value_c("alttp.widescreen", "widescreen",
                                                "hud_layout", buf, sizeof buf))
        s_hudSides = strcmp(buf, "classic") != 0;
    s_worldWide = 0;
    if (snes_mod_runtime_feature_option_value_c("alttp.widescreen", "widescreen",
                                                "world_view", buf, sizeof buf))
        s_worldWide = strcmp(buf, "wide") == 0;
    if (getenv("ALTTP_VIEW")) s_worldWide = strcmp(getenv("ALTTP_VIEW"), "wide") == 0;
    if (getenv("ALTTP_HUD")) s_hudSides = strcmp(getenv("ALTTP_HUD"), "classic") != 0;
}

/* HUD (BG3 tilemap, 8 px columns): magic meter cols 2-4, equipped item box cols 5-7 (its left border is the
 * meter's right border), rupees/bombs/arrows/keys cols 8-19, hearts + label cols 20-29. New layout:
 * magic and hearts at the left frame edge, item box centred on the frame, counters at the right edge. */
/* BG3 vertical scroll (mod 512) while the game HUD is on screen normally; the pause menu scrolls BG3
 * (menu page above, HUD page below), so the HUD source lines must be re-based against this value. */
static int s_gameVs = 0x1F8;

/* menu = 0: gameplay. menu = 1: pause menu / map (module 0xE, not the text box): BG3 scrolls while the menu
 * slides in, the game HUD hangs under the menu edge. The side UI keeps reading the HUD lines (dy corrected
 * by the scroll difference), the original HUD in the 4:3 picture is blanked (centre segments skip it). */
static void ApplyHudLayout(Ppu *ppu, int menu)
{
    const int vsd = menu ? ((int)(ppu->vScroll[2] & 0x1FF) - s_gameVs) : 0;
    /* 4:3 game view: the two 71 px side areas carry the whole HUD. Every segment is an overlay (dy != 0):
     * dst/y0/y1 are destination coords (anchor 0 = frame x from the left edge, 2 = distance from the right
     * edge), the source tilemap line is y - dy. HUD source (BG3, 8 px tiles): magic cols 2-4, item box 5-7,
     * counters cols 8-19 (icons line 16..24, digits 24..32), hearts cols 20-29 (label 16..24, rows 24..32 and
     * 32..40), key cols 17-18, floor indicator cols 25-26 (lines 40..56). */
    PpuWsHudSeg segs[40];
    int n = 0;
#define SEG(src, w, dst, anchor, xr, y0, y1, dy)     segs[n++] = (PpuWsHudSeg){ (src), (w), (dst), (anchor), (xr), (y0), (y1), (int16_t)((dy) + vsd) }
    /* left panel (x 3..67, y 4..58): hearts in 4 rows x 5 columns (max 20), magic meter right of them */
    enum { kHeartX = 6, kHeartY = 13, kHeartPitchX = 8, kHeartPitchY = 9 };
    for (int i = 0; i < 20; i++) {
        int srcX = 160 + 8 * (i % 10), srcLine = i < 10 ? 24 : 32;   /* line 24 = hearts 1-10, line 32 = 11-20 (per screenshot) */
        int y0 = kHeartY + (i / 5) * kHeartPitchY;
        SEG(srcX, 8, kHeartX + (i % 5) * kHeartPitchX, 0, 0x0000, y0, y0 + 8, y0 - srcLine);
    }
    SEG(16, 20, 42, 0, 0x0000, 9, 57, -7);                      /* magic meter */
    /* right, top: equipped item box (left border = mirrored right border) */
    SEG(56,  8, 43, 2, 0x4000, 6, 54, -10);
    SEG(40, 16, 27, 2, 0x0000, 6, 54, -10);
    SEG(56,  8, 19, 2, 0x0000, 6, 54, -10);
    /* left, bottom: counters stacked, icon + right-aligned digits per row */
    enum { kCntY = 184, kCntPitch = 10 };
    SEG(72,  8,  18, 0, 0x0000, kCntY,                  kCntY + 8,                  kCntY - 16);   /* rupee icon */
    SEG(64, 24, 28, 0, 0x0000, kCntY,                  kCntY + 8,                  kCntY - 24);   /* rupee digits */
    SEG(96, 16,  14, 0, 0x0000, kCntY + kCntPitch,      kCntY + kCntPitch + 8,      kCntY + kCntPitch - 16);       /* bomb icon (glyph at src 101..106 -> x 7) */
    SEG(96, 16, 36, 0, 0x0000, kCntY + kCntPitch,      kCntY + kCntPitch + 8,      kCntY + kCntPitch - 24);       /* bomb digits */
    SEG(120, 16, 17, 0, 0x0000, kCntY + 2 * kCntPitch,  kCntY + 2 * kCntPitch + 8,  kCntY + 2 * kCntPitch - 16);   /* arrow icon (glyph at src 122..133 -> x 7) */
    SEG(120, 16, 36, 0, 0x0000, kCntY + 2 * kCntPitch, kCntY + 2 * kCntPitch + 8,  kCntY + 2 * kCntPitch - 24);   /* arrow digits */
    /* right, bottom corner: dungeon key = icon (src col 18, line 16..24) + digit (src col 18, line 24..32) side by side.
     * The floor label (K1 / 1S) is drawn permanently by the minimap instead of the game's temporary one. */
    SEG(144, 8, 13, 2, 0x0000, 207, 215, 191);
    SEG(144, 8,  3, 2, 0x0000, 207, 215, 183);
#undef SEG
    if (menu) {
        /* Centre (the 256 px picture): everything except the HUD lines, which sit at renderer lines
         * y = t - vs (t = 0..63, mod 512) and would show the original HUD under the sliding menu. */
        const int a = (512 - (int)(ppu->vScroll[2] & 0x1FF)) & 0x1FF;
        const int blk[2][2] = { { a - 512, a - 512 + 64 }, { a, a + 64 } };
        int cur = 0;
        for (int i = 0; i < 3; i++) {
            int lo = i < 2 ? blk[i][0] : 255;
            if (lo > 255) lo = 255;
            if (lo > cur)
                segs[n++] = (PpuWsHudSeg){ 0, 256, 0, 1, 0, (uint8_t)cur, (uint8_t)lo, 0 };
            if (i < 2 && blk[i][1] > cur) cur = blk[i][1];
            if (cur >= 255) break;
        }
    }
    PpuSetWidescreenHudLayout(ppu, segs, n);
}

/* World map margins: continue the outermost Mode 7 pixel of each scanline sideways. */
static void MapEdgeFill(Ppu *ppu, uint y, bool sub, void *ctx)
{
    (void)y; (void)ctx;
    PpuZbufType *d = ppu->bgBuffers[sub].data + kPpuLineBorder;
    /* Mode 7 is rendered into the margins (cloud field), but ~48 px beyond the map the
     * texture turns into wrapped tile garbage: continue the last good pixel instead. */
    enum { kGood = 48 };
    PpuZbufType l = 0, r = 0;   /* transparent -> backdrop (black) */
    for (int x = kGood + 1; x <= (int)ppu->extraLeftCur; x++)  d[-x] = l;
    for (int x = 256 + kGood; x < 256 + (int)ppu->extraRightCur; x++)  d[x] = r;

    /* Round the corners of the visible map rectangle [-kGood, 256+kGood) x [1, 224]. */
    enum { kRad = 16 };
    int yy = (int)y - 1;                       /* 0..223 */
    int dy = yy < kRad ? kRad - yy : (yy > 223 - kRad ? yy - (223 - kRad) : 0);
    if (dy > 0) {
        int cut = 0;                           /* columns to blank at each side */
        while ((kRad - cut) * (kRad - cut) + dy * dy > kRad * kRad && cut < kRad) cut++;
        for (int i = 0; i < cut; i++) {
            d[-kGood + i] = 0;
            d[255 + kGood - i] = 0;
        }
    }
}

static int s_hudShown;
int AlttpWsActive(void) { return s_active; }
int AlttpWsHudShown(void) { return s_active && s_hudShown; }

int AlttpWsFrameWidth(void)
{
    return s_active ? kAlttpWsFrameWidth : 256;
}

void AlttpWsApplyPolicy(Ppu *ppu)
{
    if (!s_active) return;
    s_hudShown = 0;
    if (s_policy == kPolicyNatural || !s_worldWide) {
        const int budget = (kAlttpWsFrameWidth - 256) / 2;
        int mod = W8(0x10);
        if (mod == 14) mod = W8(0x10C);
        int hs = W16(0xE2);
        int left = 0, right = 0;
        if (!s_worldWide) {
            /* Original 4:3 picture centred in the 16:9 frame; the black side areas only carry the HUD. */
            int hudOn = (W8(0x10) >= 6 && W8(0x10) <= 0x11) || W8(0x10) == 14;
            s_curL = s_curR = 0;
            s_ramp = kRampFrames;
            PpuSetWidescreenLineEnhancer(ppu, NULL, NULL);
            PpuSetWidescreenViewAnchor(ppu, false);
            PpuSetExtraSideSpace(ppu, 0, 0, 0);
            PpuSetWidescreenBg3Centered(ppu, W8(0x10) == 14);
            const int menu = W8(0x10) == 14 && W8(0x11) != 2;
            /* dungeon map (X, module 0xE sub 3): full-screen BG3 page, its lines are no HUD */
            const int mapScreen = W8(0x10) == 14 && W8(0x11) == 3;
            if (mapScreen || !hudOn ||PPU_mode(ppu) == 7 /* overworld map: Mode 7, no BG3 HUD */ || (menu && !s_hudSides)) {
                PpuSetWidescreenHudSplit(ppu, 0, 0, 0);
                PpuSetWidescreenHudLayout(ppu, NULL, 0);
                return;
            }
            if (!menu && W8(0x10) != 14) s_gameVs = (int)(ppu->vScroll[2] & 0x1FF);
            /* menu: the layout covers all lines (127 = whole picture), the HUD under the menu edge is blanked */
            PpuSetWidescreenHudSplit(ppu, menu ? 127 : 64, 64, 160);
            PpuSetWidescreenHudAlwaysVisible(ppu, true);
            if (s_hudSides) { ApplyHudLayout(ppu, menu); s_hudShown = 1; }
            return;
        }
        /* World map (Mode 7, module 0xE): the scroll registers are not the overworld camera, so
         * the bounds logic below would push the whole margin to one side. Centre the 256 px map
         * and keep Mode 7 itself at 256 (beyond the map the texture is wrapped garbage). */
        if (mod == 9 && W8(0x10) == 14 && PPU_mode(ppu) == 7) {
            s_curL = s_curR = budget;
            s_ramp = kRampFrames;
            PpuSetWidescreenBg3Centered(ppu, true);
            PpuSetWidescreenViewAnchor(ppu, false);
            PpuSetExtraSideSpace(ppu, budget, budget, 0);
            PpuSetWidescreenLineEnhancer(ppu, MapEdgeFill, NULL);
            return;
        }
        PpuSetWidescreenLineEnhancer(ppu, NULL, NULL);
        /* Transition modules (pre-overworld load 8, load 0xA, special 0xB, spotlight 0xF/0x10/0x11,
         * pre-dungeon 6) keep the margins of the scene they show; $1B = indoors flag. Otherwise the
         * sides would clamp during the iris and pop in once module 9/7 starts. */
        int indoors = W8(0x1B) != 0;
        int isTrans = (mod == 6 || mod == 8 || mod == 0xA || mod == 0xB ||
                       mod == 0xF || mod == 0x10 || mod == 0x11);
        int ow = (mod == 9) || (isTrans && !indoors);
        int dg = (mod == 7) || (isTrans && indoors);
        if (ow) {                             /* overworld: bounds $0602 yend, $0604 xstart, $0606 xend */
            left = hs - W16(0x604);
            right = W16(0x606) - hs;
        } else if (dg) {                      /* dungeon: room_bounds_x */
            int qm = W8(0xA6) >> 1;
            left = hs - W16(0x608 + qm * 2);
            right = W16(0x608 + (qm + 2) * 2) - hs;
        }
        if (left < 0) left = 0;
        if (right < 0) right = 0;
        /* The two margins share a 2*budget allowance: a side that hits the map edge hands its
         * unused part to the other side instead of showing black. */
        {
            int availL = left, availR = right;
            int l = budget + (budget > availR ? budget - availR : 0);
            int r = budget + (budget > availL ? budget - availL : 0);
            left  = availL < l ? availL : l;
            right = availR < r ? availR : r;
            /* The game only keeps ~128 px of tilemap valid on each side of the camera: anything
             * further out is stale (seam/garbage strip at the frame edge). Cap each side and hand
             * the remainder (sum stays 2*budget) to the other side. */
            /* Dungeon rooms (module 7) have their whole tilemap valid inside the room bounds, so the
             * streaming cap applies only outdoors; handing the rest to the other side would show
             * the neighbouring room beyond the room edge. */
            if (!dg) {
                if (left > kValid)  { right += left - kValid;  left = kValid; }
                if (right > kValid) { left += right - kValid;  right = kValid; }
            }
        }
        /* Iris/loading transitions only mask the central 256 px, so the sides stay black during
         * them and ease in afterwards (kRampFrames) instead of popping up. */
        if (isTrans) {
            /* keep the real margins: the window expansion below blacks them out with the iris */
            s_ramp = kRampFrames;
        } else if (s_ramp < kRampFrames) {
            s_ramp++;
            left = left * s_ramp / kRampFrames;
            right = right * s_ramp / kRampFrames;
        }
        /* Overworld area scroll (module 9, submodule 4..6): $0604/$0606 still hold the OLD area's
         * bounds until submodule 7, and the new area's tiles are only streamed in for the visible
         * columns. Margins computed now are wrong and then jump (e.g. 0/142 -> 142/0), so hold
         * them at 0 during the scroll and slew every change afterwards. */
        /* The PPU pads whatever 2*budget leaves unclaimed (left+right < 142) with black and shifts
         * the HUD band against the world, so the SUM of both margins must stay constant while
         * they move: leading side small (unloaded tiles), trailing side gets the rest. */
        if (mod == 9 && W8(0x10) == 9) {
            int sub = W8(0x11);
            if (sub >= 4 && sub <= 6) {
                /* Spread the margin shift over the scroll (distance based) so the world does not
                 * jump at its end: the leading side grows towards the full allowance, the trailing
                 * side shrinks by the same amount (sum stays constant). */
                if (!s_scrollOn) { s_scrollOn = 1; s_scrollHs = hs; s_scrollL = s_curL; s_scrollR = s_curR; }
                int total = s_scrollL + s_scrollR;
                int dist = hs > s_scrollHs ? hs - s_scrollHs : s_scrollHs - hs;
                if (dist > 256) dist = 256;
                if (hs < s_scrollHs)      { left = s_scrollL + (LeadMax(total, s_scrollL)) * dist / 256; right = total - left; }
                else if (hs > s_scrollHs) { right = s_scrollR + (LeadMax(total, s_scrollR)) * dist / 256; left = total - right; }
                else                      { left = s_scrollL; right = s_scrollR; }
                if (left < 0) left = 0;
                if (right < 0) right = 0;
            } else s_scrollOn = 0;
        } else s_scrollOn = 0;
        s_prevHs = hs;
        /* Right after the scroll the new bounds are valid: a lagging margin would show tilemap
         * beyond them (garbage), so follow them at once. */
        if ((ow || dg) && s_ramp >= kRampFrames && !isTrans && !(W8(0x10) == 9 && W8(0x11) >= 4 && W8(0x11) <= 6)) {
            enum { kSlew = 4 };
            int total = left + right;
            if (left > s_curL + kSlew) left = s_curL + kSlew;
            if (left < s_curL - kSlew) left = s_curL - kSlew;
            right = total - left;          /* keep the sum (no black padding) */
            if (right < 0) { left += right; right = 0; }
        }
        s_curL = left;
        s_curR = right;
        /* Dialog/menu (module 0xE): BG3 stays centred on the frame, not on the sliding world origin. */
        PpuSetWidescreenBg3Centered(ppu, W8(0x10) == 14);
        if (ow || dg) {
            PpuSetWidescreenViewAnchor(ppu, true);
            PpuSetExtraSideSpace(ppu, left, right, 0);
            /* The iris (entering/leaving buildings) is an HDMA window over the central 256 px;
             * extend its edges into the margins so the sides go black with it. */
            PpuSetWidescreenWindowExpansion(ppu, 0x3F, 0x03);
            if (ow && !(W8(0x10) == 9 && W8(0x11) >= 4 && W8(0x11) <= 6)) {
                /* Margins that lag behind the (new) area bounds would show stale tilemap beyond the
                 * area: mirror the world at its edges instead ($0604 xstart, $0606 xend + 256). */
                /* World band in the PPU's scroll register space (hScroll is 10 bit): valid world =
                 * area bounds, but at most kValid px left of the camera. */
                int off = (hs & 0x3FF) - hs;
                int wl = W16(0x604); if (wl < hs - kValid) wl = hs - kValid;
                int wr = W16(0x606) + 256;
                wl += off; wr += off;
                if (wl >= 0 && wr > wl && wr <= 0xFFFF)
                    PpuSetWidescreenLayerWorldMirrorBand(ppu, 1, 0, 225, (uint16_t)wl, (uint16_t)wr);
            }
            if (dg && !isTrans && left + right < 2 * budget) {
                /* Room narrower than the frame: the PPU pads the rest, and the padding would show the
                 * neighbouring rooms' tilemap/sprites. Clip BG1/BG2/OBJ to the room bounds. */
                int qm = W8(0xA6) >> 1;
                int off = (hs & 0x3FF) - hs;
                int wl = W16(0x608 + qm * 2) + off;
                int wr = W16(0x608 + (qm + 2) * 2) + 256 + off;
                if (wl >= 0 && wr > wl && wr <= 0xFFFF) {
                    /* The clip is inert while the margin is 0: turn the PPU's even padding into real
                     * margins (same frame geometry), the clip then blanks everything outside the room. */
                    int pad = 2 * budget - left - right;
                    PpuSetExtraSideSpace(ppu, left + pad / 2, right + (pad - pad / 2), 0);
                    PpuSetWidescreenLayerWorldClipBand(ppu, 0, 0, 225, 0, (uint16_t)wl, (uint16_t)wr);
                    PpuSetWidescreenLayerWorldClipBand(ppu, 1, 0, 225, 0, (uint16_t)wl, (uint16_t)wr);
                    PpuSetWidescreenLayerWorldClipBand(ppu, 4, 0, 225, 0, (uint16_t)wl, (uint16_t)wr);
                }
            }
            if (W8(0x10) == 14 && W8(0x11) != 2) {
                /* Item menu / map (module 0xE except the text box, submodule 2): the menu is one full
                 * 256 px BG3 page whose top 64 lines are NOT a HUD band. No HUD split/layout here,
                 * otherwise the top of the menu is cut into pieces and scattered over the frame. */
                PpuSetWidescreenHudSplit(ppu, 0, 0, 0);
                PpuSetWidescreenHudLayout(ppu, NULL, 0);
                return;
            }
            PpuSetWidescreenHudSplit(ppu, 64, 64, 160);
            PpuSetWidescreenHudAlwaysVisible(ppu, true);
            if (s_hudSides) ApplyHudLayout(ppu, 0);
            return;
        }
        PpuSetWidescreenLayerClamp(ppu, 0x07);
        return;
    }
    switch (s_policy) {
    case kPolicyMirror: PpuSetWidescreenLayerMirror(ppu, 0x07); break;
    case kPolicyRepeat: PpuSetWidescreenLayerRepeat(ppu, 0x07); break;
    default:            PpuSetWidescreenLayerClamp(ppu, 0x07); break;
    }
}

SNES_MOD_CONSTRUCTOR(register_alttp_widescreen)
{
    (void)snes_mod_register_reset_callback(WsReset);
    (void)snes_mod_register_presentation_plugin("alttp.widescreen", WsActivate);
}
