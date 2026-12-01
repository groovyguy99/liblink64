// Makes liblink64's state image from your own Ocarina of Time (USA 1.0) ROM.
//
// It boots the game from its entry point with the state maker OS layer and lets the title screen start. The
// title screen is a running play state, so from there it does what loading a file does: it fills in the save
// (young Link, a mostly complete inventory) and sends Link to the Lost Woods through the game's own scene
// transition. Once Link has stood in the Lost Woods for a while it writes the 8 MB of RDRAM in the layout
// link64_global_init takes. Nothing is drawn or played while it runs.
//
// Usage: link_statemaker <decompressed ROM> <output state image> [max frames]
// The ROM is the decompressed one setup.py makes (recomp/oot.ntsc-1.0.rom_uncompressed.z64).
#include "sm.h"
#include "link64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// liblink64 replaces these functions with host versions; the state maker runs the game's own.
#define FORWARD(name) void link64_orig_##name(uint8_t*, recomp_context*); \
    void name(uint8_t* rdram, recomp_context* ctx) { link64_orig_##name(rdram, ctx); }
FORWARD(DmaMgr_RequestSync)
FORWARD(DmaMgr_RequestAsync)
FORWARD(Graph_TaskSet00)
FORWARD(Camera_GetInputDirYaw)
FORWARD(BgCheck_RaycastDownImpl)
FORWARD(BgCheck_CheckWallImpl)
FORWARD(BgCheck_CheckCeilingImpl)
FORWARD(BgCheck_CheckLineImpl)
FORWARD(BgCheck_SphVsFirstPolyImpl)
FORWARD(BgCheck_GetWaterSurface)
FORWARD(BgCheck_FindWaterBox)
FORWARD(SurfaceType_GetData)
FORWARD(Actor_Draw)
FORWARD(Audio_PlaySfxGeneral)
FORWARD(Audio_QueueSeqCmd)
FORWARD(Effect_DrawAll)
FORWARD(EffectSs_DrawAll)
FORWARD(EffectBlure_Draw)
FORWARD(EffectSs_Draw)

// ---- overlays: the same bookkeeping liblink64 does (see src/link64_runtime.c) ----------------------------
static int32_t g_section_addr[1024];
#define MAX_LOADED 256
typedef struct { int section; uint32_t base, end; } Loaded;
static Loaded g_loaded[MAX_LOADED];
static int g_nloaded;

static recomp_func_t* find_in_section(int s, uint32_t offset) {
    const Link64Section* sec = &link64_sections[s];
    int lo = 0, hi = sec->nfuncs - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t o = sec->funcs[mid].offset;
        if (o == offset) return sec->funcs[mid].func;
        if (o < offset) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}

static void missing(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = 0; }

static recomp_func_t* lookup(uint32_t v) {
    for (int s = 0; s < 3 && s < link64_section_count; s++) {
        const Link64Section* sec = &link64_sections[s];
        if (v >= sec->ram && v < sec->ram + sec->size) {
            recomp_func_t* f = find_in_section(s, v - sec->ram);
            if (f) return f;
        }
    }
    for (int i = g_nloaded - 1; i >= 0; i--) {
        if (v >= g_loaded[i].base && v < g_loaded[i].end) {
            recomp_func_t* f = find_in_section(g_loaded[i].section, v - g_loaded[i].base);
            if (f) return f;
        }
    }
    sm_log("no function at %08X", v);
    return missing;
}

static void register_overlay(uint32_t vrom, uint32_t ram) {
    if (!vrom || !ram) return;
    int s = -1;
    for (int i = 3; i < link64_section_count; i++) if (link64_sections[i].rom == vrom) { s = i; break; }
    if (s < 0) return;
    uint32_t end = ram + link64_sections[s].size;
    int n = 0;
    for (int i = 0; i < g_nloaded; i++) {
        Loaded e = g_loaded[i];
        if (e.section == s || (e.base < end && ram < e.end)) continue;
        g_loaded[n++] = e;
    }
    g_nloaded = n;
    if (g_nloaded < MAX_LOADED) g_loaded[g_nloaded++] = (Loaded){ s, ram, end };
    g_section_addr[s] = (int32_t)ram;
}

// Overlay_Load(vromStart, vromEnd, vramStart, vramEnd, allocatedRamAddr)
void link64_orig_Overlay_Load(uint8_t*, recomp_context*);
void Overlay_Load(uint8_t* rdram, recomp_context* ctx) {
    uint32_t vrom = (uint32_t)ctx->r4, ram = (uint32_t)MEM_W(0x10, ctx->r29);
    link64_orig_Overlay_Load(rdram, ctx);
    register_overlay(vrom, ram);
}

// There is no 64DD drive (the game's probe reads its hardware registers).
void LeoDriveExist(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = 0; }

// liblink64's OS layer calls these; the state maker never does, but the recompiled code links against them.
void link64_missing_function(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = 0; }

// ---- the save ---------------------------------------------------------------------------------------------
#define PLAY_MAIN 0x8009CAC8u            // Play_Main: the play state is running
#define SAVE_GAME_MODE (OOT_SAVE_CONTEXT + 0x135C)
#define LOST_WOODS_ENTRANCE 0x011E       // Lost Woods, coming from Kokiri Forest
#define LOST_WOODS_SCENE 91

static void wbytes(uint32_t a, const uint8_t* b, int n) { for (int i = 0; i < n; i++) sm_w8(a + i, b[i]); }
static void w32(uint32_t a, uint32_t v) { sm_w16(a, (uint16_t)(v >> 16)); sm_w16(a + 2, (uint16_t)v); }

// What loading a file sets up, for young Link with most items (the same set tools/give_all.py gives).
static void fill_save(void) {
    const uint32_t S = OOT_SAVE_CONTEXT;
    w32(S + 0x00, LOST_WOODS_ENTRANCE);
    w32(S + 0x04, 1);                    // linkAge: child
    w32(S + 0x08, 0);                    // cutsceneIndex
    sm_w16(S + 0x0C, 0x4ABC);            // dayTime: morning
    w32(S + 0x10, 0);                    // nightFlag
    wbytes(S + 0x1C, (const uint8_t*)"ZELDAZ", 6);
    static const uint8_t name[8] = { 0xAB, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF };
    wbytes(S + 0x24, name, 8);
    sm_w16(S + 0x2E, 20 * 16); sm_w16(S + 0x30, 20 * 16);   // 20 hearts
    sm_w8(S + 0x32, 2); sm_w8(S + 0x33, 0x60);               // double magic, full
    sm_w16(S + 0x34, 500);                                   // rupees
    sm_w16(S + 0x38, 520);                                   // naviTimer
    sm_w8(S + 0x3A, 1); sm_w8(S + 0x3C, 1); sm_w8(S + 0x3D, 1);
    static const uint8_t equips[12] = { 0x3B, 0x06, 0x0E, 0x02, 0x06, 0x0C, 0x02, 0x11, 0x11, 0x00, 0x00, 0x00 };
    wbytes(S + 0x68, equips, 12);        // B: Kokiri Sword, C: slingshot, ocarina, bombs; Kokiri tunic and boots
    static const uint8_t items[24] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D,
                                       0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x14, 0x1A, 0x15, 0x37, 0x2C };
    wbytes(S + 0x74, items, 24);
    static const uint8_t ammo[16] = { 30, 40, 40, 50, 0, 0, 50, 0, 50, 0, 0, 0, 0, 0, 10, 0 };
    wbytes(S + 0x8C, ammo, 16);
    sm_w16(S + 0x9C, 0x7777);            // every sword, shield, tunic and boots
    w32(S + 0xA0, 3 | 3 << 3 | 3 << 6 | 2 << 9 | 2 << 12 | 3 << 14 | 3 << 17 | 3 << 20);   // upgrades
    w32(S + 0xA4, 0x00FFFFFF);           // quest items
    sm_w8(S + 0xCF, 20);                 // heart pieces
    w32(SAVE_GAME_MODE, 0);              // GAMEMODE_NORMAL (the title screen runs as GAMEMODE_TITLE_SCREEN)
    w32(OOT_SAVE_CONTEXT + 0x1364, 0);   // respawnFlag
}

static void go_to_lost_woods(void) {
    sm_w16(OOT_PLAY + 0x11E1A, LOST_WOODS_ENTRANCE);   // nextEntranceIndex
    sm_w8(OOT_PLAY + 0x11DE8, 1);                      // linkAgeOnLoad: child (the title screen is adult)
    sm_w8(OOT_PLAY + 0x11E15, 0x14);                   // transitionTrigger: start
}

// The retail ROM keeps most files Yaz0-compressed. The recompiled code reads them at their VROM addresses, so every
// file is unpacked to its VROM and dmadata is rewritten to say so (what tools/decompress_rom.py does).
#define OOT_DMADATA 0x7430u
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wr32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void yaz0(const uint8_t* src, uint8_t* out, uint32_t size) {
    uint32_t s = 16, d = 0;
    while (d < size) {
        uint8_t code = src[s++];
        for (int bit = 0; bit < 8 && d < size; bit++) {
            if (code & (0x80 >> bit)) { out[d++] = src[s++]; continue; }
            uint8_t b1 = src[s], b2 = src[s + 1]; s += 2;
            uint32_t dist = ((b1 & 0xFu) << 8 | b2) + 1, n = b1 >> 4;
            if (n == 0) n = src[s++] + 0x12u; else n += 2;
            for (; n && d < size; n--, d++) out[d] = out[d - dist];
        }
    }
}
static void decompress_rom(void) {
    const uint8_t* rom = g_sm.rom;
    uint32_t size = 0, e;
    for (e = OOT_DMADATA;; e += 16) {
        uint32_t vs = rd32(rom + e), ve = rd32(rom + e + 4);
        if (vs == 0 && ve == 0 && e != OOT_DMADATA) break;
        if (ve > size) size = ve;
    }
    uint8_t* out = (uint8_t*)calloc(1, size);
    for (e = OOT_DMADATA;; e += 16) {
        uint32_t vs = rd32(rom + e), ve = rd32(rom + e + 4), rs = rd32(rom + e + 8), re = rd32(rom + e + 12);
        if (vs == 0 && ve == 0 && e != OOT_DMADATA) break;
        if (rs == 0xFFFFFFFFu) continue;
        if (re == 0) memcpy(out + vs, rom + rs, ve - vs);
        else yaz0(rom + rs, out + vs, ve - vs);
    }
    for (e = OOT_DMADATA;; e += 16) {
        uint32_t vs = rd32(out + e), ve = rd32(out + e + 4), rs = rd32(out + e + 8);
        if (vs == 0 && ve == 0 && e != OOT_DMADATA) break;
        wr32(out + e + 8, rs == 0xFFFFFFFFu ? rs : vs); wr32(out + e + 12, 0);
    }
    free(g_sm.rom); g_sm.rom = out; g_sm.rom_size = size;
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: link_statemaker <ROM> <output state image> [max frames]\n"); return 1; }
    int max_frames = argc > 3 ? atoi(argv[3]) : 6000;
    if (!sm_load(argv[1], "The Legend of Zelda: Ocarina of Time (USA)", "CZLE")) return 1;
    // The retail ROM (files compressed) is checked and unpacked; a copy unpacked by tools/decompress_rom.py is taken
    // as it is.
    int compressed = 0;
    for (uint32_t e = OOT_DMADATA; rd32(g_sm.rom + e) || rd32(g_sm.rom + e + 4) || e == OOT_DMADATA; e += 16)
        if (rd32(g_sm.rom + e + 12) != 0) compressed = 1;
    if (compressed) {
        if (!sm_rom_sha1_is("ad69c91157f6705e8ab06c79fe08aad47bb57ba7")) return 1;
        decompress_rom();
    }
    for (int i = 0; i < link64_section_count && i < 1024; i++) g_section_addr[i] = (int32_t)link64_sections[i].ram;
    section_addresses = g_section_addr;
    sm_lookup = lookup;
    sm_ipl3(0x80000400u, 0x800000);
    sm_os_init();
    sm_os_boot(0x80000400u, 0x80400000u);
    int phase = 0, title_frames = 0, ready_frames = 0;
    for (int f = 0; f < max_frames; f++) {
        g_sm.pad.buttons = 0;
        sm_os_retrace();
        uint32_t main_fn = sm_r32(OOT_PLAY + 4);
        uint32_t mode = sm_r32(SAVE_GAME_MODE);
        int scene = (int16_t)sm_r16(OOT_PLAY + 0xA4);
        if (getenv("SM_LOG") && f % 60 == 0)
            sm_log("frame %d phase %d play main %08X game mode %u scene %d transition %u", f, phase, main_fn, mode,
                   scene, sm_r8(OOT_PLAY + 0x11E15));
        if (phase == 0) {
            // Let the title screen run a little, then load the file.
            if (main_fn == PLAY_MAIN && mode == 1 && ++title_frames == 60) {
                fill_save();
                go_to_lost_woods();
                phase = 1;
                sm_log("title screen running at frame %d: loading the file", f);
            }
        } else {
            if (main_fn == PLAY_MAIN && scene == LOST_WOODS_SCENE && sm_r8(OOT_PLAY + 0x11E15) == 0) ++ready_frames;
            else ready_frames = 0;
            if (ready_frames == 200) {
                sm_log("Link has been in the Lost Woods for 200 frames at frame %d", f);
                if (getenv("SM_NOSAVE")) return 0;
                return sm_save_native(argv[2], 0x800000) ? 0 : 1;
            }
        }
    }
    sm_log("Link did not reach the Lost Woods in %d frames", max_frames);
    sm_debug_threads();
    return 1;
}
