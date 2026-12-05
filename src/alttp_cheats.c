/*
 * A Link to the Past cheats as a mod (package alttp.cheats).
 *
 * Gameplay-state changes, so this is a regular activation plugin (NOT presentation-only).
 * F9 (or env ALTTP_CHEAT=1, once per start) gives every inventory item while the game is running.
 * Also sets 20 hearts ($7E:F36C) and the half-magic upgrade ($7E:F37B = 1).
 * Inventory bytes live in the WRAM save mirror $7E:F340...; the item menu rebuilds itself from them.
 */
#include <stdlib.h>

#include "mod_runtime.h"
#include "common_rtl.h"
#include "desktop/sdl_compat.h"

static int s_prevKey;
static int s_envDone;

static void Raise(unsigned a, unsigned v) { if (g_ram[a] < v) g_ram[a] = (uint8_t)v; }

/* Module $7E0010: 0x07 dungeon, 0x09 overworld, 0x0B special overworld. */
static int InGame(void)
{
    unsigned m = g_ram[0x10];
    return m == 0x07 || m == 0x09 || m == 0x0B;
}

static void GiveAllItems(void)
{
    static const struct { uint16_t addr; uint8_t val; } kItems[] = {
        { 0xF340, 3 },  /* bow (3 = silver arrows) */
        { 0xF341, 2 },  /* boomerang (2 = magic) */
        { 0xF342, 1 },  /* hookshot */
        { 0xF344, 2 },  /* mushroom/powder */
        { 0xF345, 1 },  /* fire rod */
        { 0xF346, 1 },  /* ice rod */
        { 0xF347, 1 },  /* bombos */
        { 0xF348, 1 },  /* ether */
        { 0xF349, 1 },  /* quake */
        { 0xF34A, 1 },  /* lamp */
        { 0xF34B, 1 },  /* hammer */
        { 0xF34C, 3 },  /* flute (3 = activated) */
        { 0xF34D, 1 },  /* bug net */
        { 0xF34E, 1 },  /* book */
        { 0xF350, 1 },  /* cane of somaria */
        { 0xF351, 1 },  /* cane of byrna */
        { 0xF352, 2 },  /* cape */
        { 0xF353, 2 },  /* mirror */
        { 0xF354, 2 },  /* gloves (2 = titan's mitt) */
        { 0xF355, 1 },  /* boots */
        { 0xF356, 1 },  /* flippers */
        { 0xF357, 1 },  /* moon pearl */
        { 0xF359, 4 },  /* sword (kept if already higher) */
        { 0xF35A, 3 },  /* shield */
        { 0xF35B, 2 },  /* armor (red mail) */
        { 0xF343, 50 }, /* bombs */
        { 0xF377, 70 }, /* arrows */
        { 0xF36E, 0x80 }, /* magic */
    };
    for (unsigned i = 0; i < sizeof kItems / sizeof kItems[0]; i++)
        Raise(kItems[i].addr, kItems[i].val);
    /* bottle selector + 4 bottle slots (2 = empty bottle) */
    Raise(0xF34F, 1);
    for (unsigned a = 0xF35C; a <= 0xF35F; a++)
        if (!g_ram[a]) g_ram[a] = 2;
    /* 20 hearts (8 HP per heart), full health, no leftover heart pieces; half magic cost (1 = half) */
    g_ram[0xF36B] = 0;
    g_ram[0xF36C] = 20 * 8;
    g_ram[0xF36D] = 20 * 8;
    Raise(0xF37B, 1);
    /* rupees: goal + displayed counter */
    g_ram[0xF360] = g_ram[0xF362] = 999 & 0xFF;
    g_ram[0xF361] = g_ram[0xF363] = 999 >> 8;
}

static void OnFrame(void)
{

    const uint8_t *keys = snesrecomp_sdl_get_keyboard_state();
    int down = keys && keys[SDL_SCANCODE_F9];
    int fire = down && !s_prevKey;
    s_prevKey = down;
    if (!s_envDone && getenv("ALTTP_CHEAT") && InGame()) { s_envDone = 1; fire = 1; }
    if (fire && InGame()) GiveAllItems();
}

static void CheatsActivate(void)
{
    s_prevKey = 0;
    (void)snes_mod_register_frame_callback(OnFrame);
}

SNES_MOD_CONSTRUCTOR(register_alttp_cheats)
{
    (void)snes_mod_register_activation_plugin("alttp.cheats", CheatsActivate);
}
