/*
 * A Link to the Past: item switch with L/R (package alttp.itemswitch).
 *
 * L = previous, R = next Y item, skipping items you do not own, no menu needed.
 * Slot $7E:0202 (1..20, 0 = none); slot n is owned when $7E:F33F+n != 0 (same
 * test as the game's item menu, $0D:DDF0). The HUD icon is redrawn by the
 * game's own Hud_RefreshIcon ($0D:FA25, DE ROM) through the interpreter; it
 * needs DB=$0D (tile pointer table lookups) and D=0.
 * Edge detection reads the game's held-button byte $F2 (AXLR....: R=$10, L=$20),
 * because the host input transform can run more than once per frame.
 * ALTTP_NOLR=1 disables it.
 */
#include <stdlib.h>

#include "mod_runtime.h"
#include "common_rtl.h"
#include "cpu_state.h"
#include "snes/interp_bridge.h"
#include "alttp_itemswitch.h"

uint16_t g_alttpNavWords[2][4];
int g_alttpNavValid[2];

static int s_prev;

static int InGame(void)
{
    unsigned m = g_ram[0x10];
    return (m == 0x07 || m == 0x09 || m == 0x0B) && g_ram[0x11] == 0;
}

static void RefreshHudIcon(void)
{
    cpu_mirrors_to_p(&g_cpu);
    const CpuState saved = g_cpu;
    g_cpu.D = 0x0000;
    g_cpu.DB = 0x0D;
    g_cpu.PB = 0x0D;
    g_cpu.P = 0x30;
    cpu_p_to_mirrors(&g_cpu);
    (void)interp_bridge_run(&g_cpu, 0x0DFA25);  /* HUD icon */
    /* The Y button uses $0303 = table $0D:F93D[$0202], set by the menu tail
     * $0D:DEEF (LDX $0202; LDA $F93D,X; STA $0303; RTS). */
    g_cpu.D = 0x0000; g_cpu.DB = 0x0D; g_cpu.PB = 0x0D; g_cpu.P = 0x30;
    cpu_p_to_mirrors(&g_cpu);
    (void)interp_bridge_run(&g_cpu, 0x0DDEEF);
    const uint64_t cycles = g_cpu.cycles, master = g_cpu.master_cycles;
    const uint64_t coproc = g_cpu.coprocessor_master_cycles;
    const uint8_t open_bus = g_cpu.open_bus;
    g_cpu = saved;
    g_cpu.cycles = cycles; g_cpu.master_cycles = master;
    g_cpu.coprocessor_master_cycles = coproc; g_cpu.open_bus = open_bus;
}

static void CycleItem(int dir)
{
    int cur = g_ram[0x0202], s = cur, found = 0;
    for (int i = 0; i < 20 && !found; i++) {
        s += dir;
        if (s < 1) s = 20;
        if (s > 20) s = 1;
        found = g_ram[0xF33F + s] != 0;
    }
    if (!found || s == cur) return;
    g_ram[0x0202] = (uint8_t)s;
    RefreshHudIcon();
    g_ram[0x012F] = 0x12;  /* menu cursor sound */
}

static int Neighbour(int dir)
{
    int cur = g_ram[0x0202], s = cur;
    for (int i = 0; i < 20; i++) {
        s += dir;
        if (s < 1) s = 20;
        if (s > 20) s = 1;
        if (g_ram[0xF33F + s] != 0) return s == cur ? 0 : s;
    }
    return 0;
}

/* Tilemap words of the HUD item icon (TL TR BL BR at $7E:C74A/C74C/C78A/C78C) as the game builds them for item n:
 * run the game's own icon routine for the neighbour, read the words, then restore the real item. Redone only when
 * the selection or the inventory changes. */
static void UpdateNav(void)
{
    static unsigned s_key = 0xFFFFFFFFu;
    unsigned key = g_ram[0x0202];
    for (int i = 0; i < 32; i++) key = key * 31u + g_ram[0xF340 + i];
    if (key == s_key) return;
    s_key = key;
    const int cur = g_ram[0x0202];
    static const int kAdr[4] = { 0xC74A, 0xC74C, 0xC78A, 0xC78C };
    const int nb[2] = { Neighbour(-1), Neighbour(+1) };   /* before $0202 is touched below */
    for (int d = 0; d < 2; d++) {
        int n = nb[d];
        g_alttpNavValid[d] = n != 0;
        if (!n) continue;
        g_ram[0x0202] = (uint8_t)n;
        RefreshHudIcon();
        for (int k = 0; k < 4; k++) g_alttpNavWords[d][k] = (uint16_t)(g_ram[kAdr[k]] | (g_ram[kAdr[k] + 1] << 8));
    }
    g_ram[0x0202] = (uint8_t)cur;
    RefreshHudIcon();
}

static void OnFrame(void)
{
    int now = g_ram[0xF2] & 0x30;
    int edge = now & ~s_prev;
    s_prev = now;
    if (!InGame()) return;
    UpdateNav();
    if (edge & 0x10) CycleItem(+1);       /* R */
    else if (edge & 0x20) CycleItem(-1);  /* L */
}

static void ItemSwitchActivate(void)
{
    s_prev = 0x30;  /* no edge on the first frame */
    if (getenv("ALTTP_NOLR")) return;
    (void)snes_mod_register_frame_callback(OnFrame);
}

SNES_MOD_CONSTRUCTOR(register_alttp_itemswitch)
{
    (void)snes_mod_register_activation_plugin("alttp.itemswitch", ItemSwitchActivate);
}
