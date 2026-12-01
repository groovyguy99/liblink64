// liblink64 core: ROM (decompressed here), state image, call helpers and global init.
//
// liblink64 does not boot the game. It resumes from a state image taken between two frames of the real
// game (an 8 MB RDRAM dump in the recomp's word-native layout, tools/ootmem.py dump) and calls the game's
// own per-frame code directly on a single thread.
#include "link64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

Link64Global g_link64;

void link64_log(const char* fmt, ...) {
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_link64.log) g_link64.log(buf); else { fputs(buf, stderr); fputc('\n', stderr); }
}

#define RD (g_link64.rdram)
uint32_t link64_r32(uint32_t a) { return *(uint32_t*)(RD + (a & 0xFFFFFC)); }
void link64_w32(uint32_t a, uint32_t v) { *(uint32_t*)(RD + (a & 0xFFFFFC)) = v; }
float link64_rf(uint32_t a) { float f; memcpy(&f, RD + (a & 0xFFFFFC), 4); return f; }
void link64_wf(uint32_t a, float f) { memcpy(RD + (a & 0xFFFFFC), &f, 4); }
uint16_t link64_r16(uint32_t a) { return *(uint16_t*)(RD + ((a ^ 2) & 0xFFFFFE)); }
void link64_w16(uint32_t a, uint16_t v) { *(uint16_t*)(RD + ((a ^ 2) & 0xFFFFFE)) = v; }
uint8_t link64_r8(uint32_t a) { return RD[(a ^ 3) & 0xFFFFFF]; }
void link64_w8(uint32_t a, uint8_t v) { RD[(a ^ 3) & 0xFFFFFF] = v; }

recomp_func_t* get_function(int32_t vram);

static int g_depth;
void link64_call_args(uint32_t vram, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    recomp_context* ctx = &g_link64.ctx;
    gpr sp = ctx->r29, ra = ctx->r31;
    if (g_depth == 0) ctx->r29 = (gpr)(int32_t)LINK64_STACK_TOP;
    else ctx->r29 = (gpr)(int32_t)(((uint32_t)ctx->r29 - 0x40) & ~7u);
    ctx->r4 = (gpr)(int32_t)a0; ctx->r5 = (gpr)(int32_t)a1; ctx->r6 = (gpr)(int32_t)a2; ctx->r7 = (gpr)(int32_t)a3;
    ctx->r31 = 0;
    g_depth++;
    get_function((int32_t)vram)(g_link64.rdram, ctx);
    g_depth--;
    if (g_depth) { ctx->r29 = sp; ctx->r31 = ra; }
}
void link64_call(uint32_t vram) { link64_call_args(vram, 0, 0, 0, 0); }

static void ctx_reset(void) {
    memset(&g_link64.ctx, 0, sizeof g_link64.ctx);
    g_link64.ctx.f_odd = &g_link64.ctx.f0.u32h;
    g_link64.ctx.status_reg = 0x3400FF01;
    g_link64.ctx.mips3_float_mode = 0;
}

// The game reads its files by VROM address (DmaMgr). The ROM as sold has most files Yaz0-compressed at other
// ROM offsets, so it is unpacked here once: every file is placed at its VROM address, uncompressed, and
// dmadata says so. That is also the layout the recompiled sections' ROM addresses refer to.
#define OOT_DMADATA 0x7430u
static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put_be32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static int yaz0(const uint8_t* src, size_t src_size, size_t off, uint8_t* out, uint32_t out_size) {
    if (off + 16 > src_size || memcmp(src + off, "Yaz0", 4)) return 0;
    uint32_t size = be32(src + off + 4);
    if (size > out_size) size = out_size;
    size_t s = off + 16; uint32_t d = 0;
    while (d < size && s < src_size) {
        uint8_t code = src[s++];
        for (int bit = 0; bit < 8 && d < size; bit++) {
            if (code & (0x80 >> bit)) { if (s >= src_size) return 0; out[d++] = src[s++]; continue; }
            if (s + 1 >= src_size) return 0;
            uint8_t b1 = src[s], b2 = src[s + 1]; s += 2;
            uint32_t dist = ((uint32_t)(b1 & 0xF) << 8 | b2) + 1, n = b1 >> 4;
            if (n == 0) { if (s >= src_size) return 0; n = src[s++] + 0x12; } else n += 2;
            if (dist > d) return 0;
            for (uint32_t k = 0; k < n && d < size; k++, d++) out[d] = out[d - dist];
        }
    }
    return 1;
}

static int load_rom(const uint8_t* rom, size_t size) {
    if (size < 0x1000000 || (size & 3)) { link64_log("rom too small"); return 0; }
    uint8_t* z = (uint8_t*)malloc(size);
    uint32_t magic = (uint32_t)rom[0] << 24 | rom[1] << 16 | rom[2] << 8 | rom[3];
    for (size_t i = 0; i < size; i += 4) {
        uint8_t* o = z + i; const uint8_t* s = rom + i;
        if (magic == 0x80371240) { o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = s[3]; }
        else if (magic == 0x37804012) { o[0] = s[1]; o[1] = s[0]; o[2] = s[3]; o[3] = s[2]; }
        else if (magic == 0x40123780) { o[0] = s[3]; o[1] = s[2]; o[2] = s[1]; o[3] = s[0]; }
        else { link64_log("unknown rom format"); free(z); return 0; }
    }
    if (memcmp(z + 0x20, "THE LEGEND OF ZELDA", 19) || memcmp(z + 0x3C, "ZLE", 3) || z[0x3F] != 0) {
        link64_log("this is not Ocarina of Time NTSC-U 1.0 (%.20s %.4s v%d)", z + 0x20, z + 0x3B, z[0x3F]);
        free(z); return 0;
    }
    if (be32(z + 0x10) != 0xEC7011B7u) // CRC1 of NTSC-U 1.0; a decompressed copy is accepted too
        link64_log("note: rom CRC %08X (not the retail one); trying it anyway", be32(z + 0x10));
    // Already decompressed (dmadata says every file is uncompressed at its VROM)?
    uint32_t out_size = 0; int compressed = 0, nfiles = 0;
    for (uint32_t e = OOT_DMADATA; e + 16 <= size; e += 16, nfiles++) {
        uint32_t vs = be32(z + e), ve = be32(z + e + 4), rs = be32(z + e + 8), re = be32(z + e + 12);
        if (vs == 0 && ve == 0 && e != OOT_DMADATA) break;
        if (ve > out_size) out_size = ve;
        if (rs != 0xFFFFFFFFu && (re != 0 || rs != vs)) compressed = 1;
    }
    if (!compressed) { g_link64.rom = z; g_link64.rom_size = (uint32_t)size; return 1; }
    out_size = (out_size + 0xFFFF) & ~0xFFFFu;
    uint8_t* out = (uint8_t*)calloc(1, out_size);
    for (int k = 0; k < nfiles; k++) {
        const uint8_t* e = z + OOT_DMADATA + k * 16;
        uint32_t vs = be32(e), ve = be32(e + 4), rs = be32(e + 8), re = be32(e + 12);
        if (rs == 0xFFFFFFFFu || ve <= vs || ve > out_size) continue;
        if (re == 0) { if (rs + (ve - vs) <= size) memcpy(out + vs, z + rs, ve - vs); }
        else if (!yaz0(z, size, rs, out + vs, ve - vs)) {
            link64_log("bad compressed file at %08X", rs); free(z); free(out); return 0;
        }
    }
    for (int k = 0; k < nfiles; k++) {
        uint8_t* e = out + OOT_DMADATA + k * 16;
        const uint8_t* src = z + OOT_DMADATA + k * 16;
        uint32_t vs = be32(src), ve = be32(src + 4), rs = be32(src + 8);
        put_be32(e, vs); put_be32(e + 4, ve); put_be32(e + 8, rs == 0xFFFFFFFFu ? rs : vs); put_be32(e + 12, 0);
    }
    free(z);
    g_link64.rom = out; g_link64.rom_size = out_size;
    link64_log("rom: %d files unpacked (%u bytes)", nfiles, out_size);
    return 1;
}

LINK64_API void link64_register_debug_print_function(Link64DebugPrintFunc f) { g_link64.log = f; }
// The callbacks are copied: the host may pass a temporary struct.
static Link64Collision g_col_copy;
LINK64_API void link64_set_collision(const Link64Collision* col, void* user) {
    if (col) { g_col_copy = *col; g_link64.col = &g_col_copy; } else g_link64.col = 0;
    g_link64.col_user = user;
}

void link64_engine_init(void);
void link64_render_init(uint8_t* texture_out);
void link64_collision_init(void);

LINK64_API int link64_global_init(const uint8_t* rom, size_t rom_size, const uint8_t* state, size_t state_size,
                                uint8_t* texture_out) {
    if (g_link64.initialized) link64_global_terminate();
    if (state_size != LINK64_GAME_RAM_SIZE) { link64_log("state image must be 8 MB (got %zu)", state_size); return 0; }
    if (!load_rom(rom, rom_size)) return 0;
    g_link64.rdram = (uint8_t*)calloc(1, LINK64_RDRAM_SIZE);
    memcpy(g_link64.rdram, state, LINK64_GAME_RAM_SIZE);
    g_link64.state_copy = (uint8_t*)malloc(LINK64_GAME_RAM_SIZE);
    memcpy(g_link64.state_copy, state, LINK64_GAME_RAM_SIZE);
    ctx_reset();
    g_link64.initialized = 1;
    link64_engine_init();
    link64_render_init(texture_out);
    link64_collision_init();
    { void link64_audio_init(void); link64_audio_init(); }
    return 1;
}

LINK64_API void link64_global_terminate(void) {
    free(g_link64.rdram); free(g_link64.rom); free(g_link64.state_copy);
    Link64DebugPrintFunc log = g_link64.log;
    memset(&g_link64, 0, sizeof g_link64);
    g_link64.log = log;
}
