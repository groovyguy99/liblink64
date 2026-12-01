#pragma once
#include "recomp.h"
#include "../include/liblink64.h"
#include <stdint.h>
#include <stddef.h>

// The state image is the game's 8 MB RDRAM. liblink64 gives the recompiled code a 16 MB RDRAM and keeps its
// own private area (PI handle, scratch, display lists, stack) above 0x80800000. Overlays are linked at
// 0x808xxxxx but never run there: the game loads them into its arena below 0x80800000.
#define LINK64_RDRAM_SIZE    0x1000000u
#define LINK64_GAME_RAM_SIZE 0x800000u
#define LINK64_PIHANDLE_ADDR 0x80800000u
#define LINK64_ADDR_SCRATCH  0x80800200u
#define LINK64_ADDR_DL       0x80810000u
#define LINK64_FRAMEBUFFER   0x80C00000u
#define LINK64_STACK_TOP     0x80FFFF00u

// Recompiled sections (gen/link64_sections.c): 0 makerom, 1 boot, 2 code are fixed in RAM; 3.. are overlays.
typedef struct { uint32_t offset; recomp_func_t* func; } Link64FuncOfs;
typedef struct { uint32_t rom, ram, size; const Link64FuncOfs* funcs; int nfuncs; } Link64Section;
extern const Link64Section link64_sections[];
extern const int link64_section_count;
void link64_missing_function(uint8_t* rdram, recomp_context* ctx);
// Overlays: the game loaded (or just loaded) section `index` at `ram`. Returns the section index or -1.
int link64_overlay_register_vrom(uint32_t vrom, uint32_t ram);
void link64_overlay_scan_tables(void);

typedef struct { uint16_t buttons; int8_t stick_x, stick_y; } Link64Pad;

typedef struct {
    uint8_t* rdram;                    // recomp layout (native-endian words), 16 MB
    uint8_t* rom; uint32_t rom_size;   // decompressed big-endian z64 (vrom == rom)
    recomp_context ctx;
    Link64Pad pad, prev_pad;
    const Link64Collision* col;
    void* col_user;
    Link64DebugPrintFunc log;
    int initialized;
    uint8_t* state_copy;               // pristine state image (recomp layout, 8 MB)
    int alive;
    float cam_yaw;                     // host camera yaw (radians, 0 = looking along +Z)
    int have_cam;
    uint32_t frame;
} Link64Global;
extern Link64Global g_link64;

void link64_log(const char* fmt, ...);
int link64_mq_send(uint8_t* rdram, uint32_t mq, uint32_t msg);
void link64_call(uint32_t vram);
void link64_call_args(uint32_t vram, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);

uint32_t link64_r32(uint32_t a); void link64_w32(uint32_t a, uint32_t v);
float link64_rf(uint32_t a); void link64_wf(uint32_t a, float f);
static inline uint32_t link64_fbits(float f) { union { float f; uint32_t u; } v; v.f = f; return v.u; }
uint16_t link64_r16(uint32_t a); void link64_w16(uint32_t a, uint16_t v);
uint8_t link64_r8(uint32_t a); void link64_w8(uint32_t a, uint8_t v);

// ---- Ocarina of Time (NTSC-U 1.0) ------------------------------------------------------------------------
#define OOT_SAVE_CONTEXT     0x8011A5D0u
#define OOT_PAD_MGR          0x8011D500u
#define OOT_PLAY             0x801C84A0u
#define OOT_ACTOR_OVL_TABLE  0x800E8530u
#define OOT_GAMESTATE_OVL    0x800F1340u
#define OOT_KALEIDO_OVL      0x800FE480u
#define OOT_EFFECTSS_OVL     0x800E7C40u
#define FN_GRAPH_UPDATE      0x800A1688u
uint32_t link64_player(void);          // Player actor (play->actorCtx.actorLists[ACTORCAT_PLAYER].head)
