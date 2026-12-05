/*
 * A Link to the Past — per-game runtime glue.
 *
 * THIS FILE IS THE PORT. Everything else the scaffold produced is layout,
 * build wiring, and packaging; this is where the actual work happens.
 *
 * The framework does not, and cannot, drive an arbitrary SNES game on its
 * own. Two responsibilities always land on the game host:
 *
 *   1. Deciding what "one frame" means for THIS title, and returning from
 *      run_frame() at that boundary. A real ROM's reset vector never
 *      returns — it enters a main loop that waits on vblank — so somebody
 *      has to choose the yield point.
 *   2. Delivering NMI/IRQ at the hardware edge (see
 *      snesrecomp/docs/FRAME_MODEL_HOSTS.md).
 *
 * A new port starts on the framework's beam-aligned driver
 * (runner/src/beam_frame_driver.h): one frame is one PPU field, cut at the
 * beam's vblank edge; interrupts -- raster splits and a coprocessor's IRQ
 * line -- are taken where the beam latches them; parked time still runs the
 * beam, APU and coprocessors; and the field is rasterized from the raster
 * journal with real HDMA. It is the framework's, so a fix to it reaches this
 * port on a submodule pull.
 *
 * This file used to hold its own copy of a simpler driver: frames measured
 * from wherever the CPU last stopped, NMI delivered at an arbitrary beam
 * position, the field drawn with end-of-frame register state. A game that
 * uploads in vblank between INIDISP=$80 and $0F flickered black, and one
 * that chains raster splits fell apart. Replace these calls only for what
 * the driver does not do; MetalWarriorsSNESRecomp's src/mw_rtl.c and
 * GundamWingEndlessDuelSNESRecomp's src/game_rtl.c are developed examples of
 * title-specific drivers.
 */

#include "game_rtl.h"

#include "beam_frame_driver.h"
#include "snes/ppu.h"
#include "common_rtl.h"
#include "cpu_state.h"
#include "snes/interp_bridge.h"
#include "alttp_widescreen.h"
#include "alttp_minimap.h"
#include "alttp_ui.h"
#include <stdio.h>
#include <string.h>

/* The German release is PAL; its region check reads $213F bit 4. */
/* The NMI tail ($00:82CE) and the IRQ handler ($00:8329) swap to the Triforce
 * thread's stack and RTI into it. That thread is driven by AlttpRunPolySlice
 * instead, so skip the swap: pull the interrupted context's own registers and
 * RTI straight back. Entered with m=0,x=0 (REP #$30 already executed). */
static void AlttpSkipThreadSwap(CpuState *cpu, uint32_t pc24)
{
    (void)cpu;
    interp_bridge_pre_opcode_redirect((pc24 & 0xFFFF) == 0x82CE ? 0x0082D7u : 0x008332u);
}

/* Text box position: $0C:E68A picks $7925 (top) or $7A44 (bottom) from Link's screen Y and stores it
 * in $1CD2. Hooked right after that STA ($0C:E6A1): always use the bottom position. */
static void AlttpTextBoxBottom(CpuState *cpu, uint32_t pc24)
{
    (void)cpu; (void)pc24;
    g_ram[0x1CD2] = 0x44;
    g_ram[0x1CD3] = 0x7A;
}

/* Sprite_PrepOamCoord ($06:E42A / $06:E44B): sprite X relative to the screen is in $00 / $02; the stock
 * CMP #$0170 after ADC #$40 culls everything outside 256 px + a 64 px band. Widen both limits by the
 * 16:9 side margin (71 px) and replace Carry (hook sits on the following branch, $06:E42F / $06:E450). */
static void AlttpSpriteCull(CpuState *cpu, uint32_t pc24)
{
    if (!AlttpWsActive()) return;
    const int extra = (kAlttpWsFrameWidth - 256) / 2;
    int a = (pc24 & 0xFFFF) == 0xE42F ? 0x00 : 0x02;
    uint16_t x = (uint16_t)(g_ram[a] | (g_ram[a + 1] << 8));
    int outside = (uint16_t)(x + 0x40 + extra) >= (uint16_t)(0x170 + extra * 2);
    cpu->_flag_C = outside;
    if (outside) cpu->P |= 0x01; else cpu->P &= (uint8_t)~0x01;
}

/* Overworld sprite activation loads sprites when their 16 px block enters a thin ring just outside the
 * 256 px view ($09:C5E3 vertical edge columns, $09:C622 top/bottom rows, $09:C586 whole area on load).
 * In 16:9 sprites in the extra side margin were therefore only loaded when walking close. Shift the
 * ring outward by 72 px per side (reference: zelda3 kFeatures0_ExtendScreen64). */
enum { kProxExtra = 72 };
static int s_bigPending;
static void AlttpProxWiden(CpuState *cpu, uint32_t pc24)
{
    if (!AlttpWsActive()) return;
    switch (pc24 & 0xFFFF) {
    case 0xC596: {                       /* ActivateAllProxima: before PHY, after LDY #$15 */
        int e2 = (g_ram[0xE2] | (g_ram[0xE3] << 8)) - kProxExtra;
        g_ram[0xE2] = (uint8_t)e2; g_ram[0xE3] = (uint8_t)(e2 >> 8);
        cpu->Y = 0x15 + kProxExtra * 2 / 16;
        break; }
    case 0xC5FA: {                       /* ActivateWhenProximal: x in $0E, Y=1 left edge */
        int x = g_ram[0x0E] | (g_ram[0x0F] << 8);
        x += cpu->Y ? -kProxExtra : kProxExtra;
        g_ram[0x0E] = (uint8_t)x; g_ram[0x0F] = (uint8_t)(x >> 8);
        break; }
    case 0xC648: s_bigPending = 1; break; /* ActivateWhenProximalBig: before LDX #$15 */
    case 0xC64A:                          /* loop head, first pass only */
        if (s_bigPending) {
            int x = (g_ram[0x0E] | (g_ram[0x0F] << 8)) - kProxExtra;
            g_ram[0x0E] = (uint8_t)x; g_ram[0x0F] = (uint8_t)(x >> 8);
            cpu->X = 0x15 + kProxExtra * 2 / 16;
            s_bigPending = 0;
        }
        break;
    }
}

/* Dungeon map screen (module 0xE sub 3): the game flashes the floor-list highlight (cyan 32x16 box of sprites,
 * tiles 55/56, shown on alternating frames, sometimes on several floors) and draws a red corner bracket
 * (tile 0, palette 6) for Link's position on the other floor. Hooked at the NMI entry ($00:80C9), before the
 * OAM buffer ($0800 low, $0A00 high table) is DMAed: drop the red bracket and show a steady highlight on Link's
 * floor only. Link's head icon (tile 0, attr 0x3E) sits at that floor's row. */
static void AlttpMapOamFix(CpuState *cpu, uint32_t pc24)
{
    (void)cpu; (void)pc24;
    if (g_ram[0x10] != 0x0E || g_ram[0x11] != 3) return;
    int headY = -1;
    for (int i = 0; i < 128; i++) {
        uint8_t *o = &g_ram[0x800 + 4 * i];
        int hx = (g_ram[0xA00 + (i >> 2)] >> ((i & 3) * 2)) & 1;
        if (hx || o[1] >= 224) continue;
        if (o[2] == 0 && o[3] == 0x3E) headY = o[1];
        else if (o[2] == 0 && (o[3] & 0x0E) == 0x0C) o[1] = 240;                  /* red bracket */
        else if ((o[2] == 55 || o[2] == 56) && o[0] >= 32 && o[0] < 80) o[1] = 240; /* floor highlight */
    }
    if (headY < 0) return;
    int fr[8], nf = 0;
    for (int i = 127; i >= 0 && nf < 8; i--)
        if (g_ram[0x800 + 4 * i + 1] >= 224) fr[nf++] = i;
    if (nf < 8) return;
    int k = 0;
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 4; c++) {
            int i = fr[k++];
            uint8_t *o = &g_ram[0x800 + 4 * i];
            o[0] = (uint8_t)(40 + 8 * c);
            o[1] = (uint8_t)(headY + 8 * r);
            o[2] = (uint8_t)((c == 0 || c == 3) ? 55 : 56);
            o[3] = (uint8_t)(0x3D | (c == 3 ? 0x40 : 0) | (r ? 0x80 : 0));
            g_ram[0xA00 + (i >> 2)] &= (uint8_t)~(3 << ((i & 3) * 2));
        }
}

static void GameInitialize(void)
{
    interp_bridge_add_pre_opcode_hook(0x09C596, AlttpProxWiden);
    interp_bridge_add_pre_opcode_hook(0x09C5FA, AlttpProxWiden);
    interp_bridge_add_pre_opcode_hook(0x09C648, AlttpProxWiden);
    interp_bridge_add_pre_opcode_hook(0x09C64A, AlttpProxWiden);
    interp_bridge_add_pre_opcode_hook(0x06E42F, AlttpSpriteCull);
    interp_bridge_add_pre_opcode_hook(0x06E450, AlttpSpriteCull);
    g_snes_ppu_report_pal = 1;
    interp_bridge_add_pre_opcode_hook(0x0082CE, AlttpSkipThreadSwap);
    interp_bridge_add_pre_opcode_hook(0x008329, AlttpSkipThreadSwap);
    interp_bridge_add_pre_opcode_hook(0x0CE6A1, AlttpTextBoxBottom);
    interp_bridge_add_pre_opcode_hook(0x0080C9, AlttpMapOamFix);
}

/* Intro (module 0): the original draws the Triforce polyhedron in a second
 * thread on its own stack ($09:F81D, D=$1F00), entered by the NMI tail. Here
 * the thread switch is cut short (an IRQ is already pending when the NMI tail
 * returns into the thread, so its first instruction never runs). The thread
 * would therefore never clear the latch $1F00 and never draw: the intro hangs
 * and shows an undrawn bitmap buffer. Mirror the thread's loop body once per
 * host frame, run through the interpreter (reference: ZeldaRunPolyLoop in
 * mstan/ZeldaAlttPSNESRecomp):
 *   if ($1F00 == 0) return;  if ($1F0C != 0) return;
 *   JSL $09FD04; JSR $F83D; JSR $F864; JSR $F8FB; JSR $FA4F;
 *   $1F00 = 0; $1F0C = $FF */
static void AlttpRunPolySlice(void)
{
    if (g_ram[0x10] != 0) return;
    if (g_ram[0x1F00] == 0) return;
    if (g_ram[0x1F0C] != 0) return;

    cpu_mirrors_to_p(&g_cpu);
    const CpuState main_cpu = g_cpu;

    g_cpu.S = 0x1F3E;
    g_cpu.D = 0x1F00;
    g_cpu.DB = 0x09;
    g_cpu.PB = 0x09;
    g_cpu.P = 0x30; /* m=1, x=1 */
    cpu_p_to_mirrors(&g_cpu);

    static const uint32_t kEntries[] = { 0x09FD04, 0x09F83D, 0x09F864, 0x09F8FB, 0x09FA4F };
    for (unsigned i = 0; i < sizeof(kEntries) / sizeof(kEntries[0]); i++) {
        /* Each routine ends in RTS/RTL without a pushed return address and so
         * pops past the thread stack top; reset S or the next call pushes into
         * the direct page ($1F43/$1F44 hold the face pointer). */
        g_cpu.S = 0x1F3E;
        if (interp_bridge_run(&g_cpu, kEntries[i]) != 1) {
            fprintf(stderr, "[alttp] poly slice: routine %06X did not return cleanly\n", kEntries[i]);
            break;
        }
    }

    const uint64_t cycles = g_cpu.cycles;
    const uint64_t master_cycles = g_cpu.master_cycles;
    const uint64_t coproc = g_cpu.coprocessor_master_cycles;
    const uint8 open_bus = g_cpu.open_bus;
    g_cpu = main_cpu;
    g_cpu.cycles = cycles;
    g_cpu.master_cycles = master_cycles;
    g_cpu.coprocessor_master_cycles = coproc;
    g_cpu.open_bus = open_bus;

    g_ram[0x1F00] = 0x00;
    g_ram[0x1F0C] = 0xFF;
}

void GameRunOneFrame(void)
{
    AlttpRunPolySlice();
    snes_beam_frame_driver_run_frame();
}

void GameDrawPpuFrame(void)
{
    /* PreparePpuFrame already ran PpuSetExtraSpace (policies reset). */
    AlttpWsApplyPolicy(g_ppu);
    snes_beam_frame_driver_draw_ppu_frame();
    AlttpUiDraw(g_ppu);
    AlttpMinimapDraw(g_ppu);
    AlttpUiFinish(g_ppu);
}

void GameSessionReset(void)
{
    /* Rematch / soft-return: clear anything that must not survive a new
     * session. recomp-ai-rules/NETPLAY.md §3 — sticky state that "has always
     * been fine" is the usual desync culprit, because single-player never
     * re-enters the boot path twice in one process. */
    snes_beam_frame_driver_reset();
}

const RtlGameInfo kGameInfo = {
    .title = "alinktothepast",
    .initialize = &GameInitialize,
    .run_frame = &GameRunOneFrame,
    .draw_ppu_frame = &GameDrawPpuFrame,
    .save_name_prefix = "save",
    .session_reset = &GameSessionReset,
    .hardware_reset = &GameSessionReset,
    .state_save_extra = &snes_beam_frame_driver_state_save,
    .state_load_extra = &snes_beam_frame_driver_state_load,
    .on_state_loaded = &snes_beam_frame_driver_state_loaded,
    .snapshot_guard_identity = &snes_beam_frame_driver_state_identity,
    .snapshot_preflight = &snes_beam_frame_driver_state_preflight,
};
