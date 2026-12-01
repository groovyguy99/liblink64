// liblink64 - minimal single-threaded N64 OS layer for the recompiled Ocarina of Time code.
//
// liblink64 does not boot the game. It resumes from a game-state image (link64_state.bin) taken
// between two frames of the real game, and calls the game's own per-frame functions directly.
// The libultra calls those functions make are served here: message queues complete immediately,
// PI DMA copies straight out of the ROM image, the controller reads the host's input, and
// video / RSP / interrupt calls are no-ops.

#include "link64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int32_t g_section_addresses[1024];
int32_t* section_addresses = g_section_addresses;

#define A0 ((uint32_t)ctx->r4)
#define A1 ((uint32_t)ctx->r5)
#define A2 ((uint32_t)ctx->r6)
#define A3 ((uint32_t)ctx->r7)
#define STACK_ARG(n) ((uint32_t)MEM_W(0x10 + 4 * (n), ctx->r29))
#define RET(v) (ctx->r2 = (gpr)(int32_t)(v))

static uint64_t g_count;

// ---- libultra message queues (OSMesgQueue in RDRAM) -------------------------------------------
// +0 mtqueue, +4 fullqueue, +8 validCount, +0xC first, +0x10 msgCount, +0x14 msg array
int link64_mq_send(uint8_t* rdram, uint32_t mq, uint32_t msg) {
    if (!mq) return -1;
    int32_t valid = MEM_W(0x8, (gpr)(int32_t)mq), count = MEM_W(0x10, (gpr)(int32_t)mq);
    if (count <= 0 || valid >= count) return -1;
    int32_t first = MEM_W(0xC, (gpr)(int32_t)mq);
    uint32_t arr = (uint32_t)MEM_W(0x14, (gpr)(int32_t)mq);
    MEM_W(4 * ((first + valid) % count), (gpr)(int32_t)arr) = (int32_t)msg;
    MEM_W(0x8, (gpr)(int32_t)mq) = valid + 1;
    return 0;
}

static int mq_recv(uint8_t* rdram, uint32_t mq, uint32_t out) {
    int32_t valid = MEM_W(0x8, (gpr)(int32_t)mq);
    if (valid <= 0) return -1;
    int32_t first = MEM_W(0xC, (gpr)(int32_t)mq), count = MEM_W(0x10, (gpr)(int32_t)mq);
    uint32_t arr = (uint32_t)MEM_W(0x14, (gpr)(int32_t)mq);
    if (out) MEM_W(0, (gpr)(int32_t)out) = MEM_W(4 * first, (gpr)(int32_t)arr);
    MEM_W(0xC, (gpr)(int32_t)mq) = (first + 1) % count;
    MEM_W(0x8, (gpr)(int32_t)mq) = valid - 1;
    return 0;
}

void osCreateMesgQueue_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mq = A0;
    MEM_W(0x0, (gpr)(int32_t)mq) = 0;
    MEM_W(0x4, (gpr)(int32_t)mq) = 0;
    MEM_W(0x8, (gpr)(int32_t)mq) = 0;
    MEM_W(0xC, (gpr)(int32_t)mq) = 0;
    MEM_W(0x10, (gpr)(int32_t)mq) = (int32_t)A2;
    MEM_W(0x14, (gpr)(int32_t)mq) = (int32_t)A1;
}
void osSendMesg_recomp(uint8_t* rdram, recomp_context* ctx) { RET(link64_mq_send(rdram, A0, A1)); }
void osRecvMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    int r = mq_recv(rdram, A0, A1);
    if (r != 0 && A2 /* OS_MESG_BLOCK */) {
        // Nothing can arrive in a single-threaded runtime; report once per queue address.
        static uint32_t last;
        { static int n; if (n++ < 4) link64_log("blocking osRecvMesg on empty queue %08X (continuing)", A0); }
        if (A1) MEM_W(0, (gpr)(int32_t)A1) = 0;
        r = 0;
    }
    RET(r);
}
void osSetEventMesg_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetEvent_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- threads: liblink64 never runs other game threads ------------------------------------------
void osCreateThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osStartThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDequeueThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDispatchThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osEnqueueAndYield_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDisableInt_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osRestoreInt_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSetIntMask_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x3FFF01); }
void __osGetCause_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osInitialize_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osCreatePiManager_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osCreateViManager_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- time ---------------------------------------------------------------------------------------
void link64_runtime_advance_frame(void) { g_count += 46875000ull / 30; }
void osGetCount_recomp(uint8_t* rdram, recomp_context* ctx) { g_count += 10; RET((uint32_t)g_count); }
void osGetTime_recomp(uint8_t* rdram, recomp_context* ctx) {
    g_count += 10;
    ctx->r2 = (gpr)(int32_t)(uint32_t)(g_count >> 32);
    ctx->r3 = (gpr)(int32_t)(uint32_t)g_count;
}

// ---- caches / addresses --------------------------------------------------------------------------
void osWritebackDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osWritebackDCacheAll_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osInvalDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osInvalICache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osVirtualToPhysical_recomp(uint8_t* rdram, recomp_context* ctx) { RET(A0 & 0x1FFFFFFF); }

// ---- PI: ROM DMA straight from the ROM image -------------------------------------------------------
static void rom_copy(uint8_t* rdram, uint32_t dram, uint32_t dev, uint32_t size) {
    dev &= 0x0FFFFFFF;
    dram &= 0x00FFFFFF;
    for (uint32_t i = 0; i < size; i++) {
        uint32_t d = dram + i;
        if (d >= LINK64_RDRAM_SIZE) break;
        rdram[d ^ 3] = (dev + i < g_link64.rom_size) ? g_link64.rom[dev + i] : 0;
    }
}
void osCartRomInit_recomp(uint8_t* rdram, recomp_context* ctx) {
    // OSPiHandle in liblink64's private RAM: +0xC baseAddress (KSEG1 cart).
    uint32_t h = LINK64_PIHANDLE_ADDR;
    for (int i = 0; i < 0x74; i += 4) MEM_W(i, (gpr)(int32_t)h) = 0;
    MEM_W(0xC, (gpr)(int32_t)h) = (int32_t)0xB0000000u;
    RET(h);
}
void osPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (mb, pri, direction, devAddr, vAddr, nbytes, mq)
    uint32_t mb = A0, dir = A2, dev = A3, vaddr = STACK_ARG(0), n = STACK_ARG(1), mq = STACK_ARG(2);
    if (dir == 0) rom_copy(rdram, vaddr, dev, n);
    link64_mq_send(rdram, mq, mb);
    RET(0);
}
void osEPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (handle, OSIoMesg* mb, direction): mb +4 retQueue, +8 dramAddr, +0xC devAddr, +0x10 size
    uint32_t mb = A1, dir = A2;
    uint32_t mq = (uint32_t)MEM_W(0x4, (gpr)(int32_t)mb);
    uint32_t dram = (uint32_t)MEM_W(0x8, (gpr)(int32_t)mb);
    uint32_t dev = (uint32_t)MEM_W(0xC, (gpr)(int32_t)mb);
    uint32_t size = (uint32_t)MEM_W(0x10, (gpr)(int32_t)mb);
    if (dir == 0) rom_copy(rdram, dram, dev, size);
    link64_mq_send(rdram, mq, mb);
    RET(0);
}
void __osPiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osPiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- SI: controller = host input -------------------------------------------------------------------
static uint32_t g_si_mq;
void osContInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osContSetCh_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osContStartReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    g_si_mq = A0;
    link64_mq_send(rdram, A0, 0);
    RET(0);
}
void osContGetReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    // OSContPad[4]: u16 button, s8 stick_x, s8 stick_y, u8 errno (stride 6)
    uint32_t p = A0;
    for (int c = 0; c < 4; c++) {
        uint32_t a = p + 6 * c;
        const Link64Pad* pad = (c == 0) ? &g_link64.pad : NULL;
        MEM_HU(0, (gpr)(int32_t)a) = pad ? pad->buttons : 0;
        MEM_B(2, (gpr)(int32_t)a) = pad ? pad->stick_x : 0;
        MEM_B(3, (gpr)(int32_t)a) = pad ? pad->stick_y : 0;
        MEM_BU(4, (gpr)(int32_t)a) = (c == 0) ? 0 : 8; // CONT_NO_RESPONSE_ERROR for 2-4
    }
}
void __osSiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osEepromRead_recomp(uint8_t* rdram, recomp_context* ctx) { RET(-1); }
void osEepromWrite_recomp(uint8_t* rdram, recomp_context* ctx) { RET(-1); }
void __osContRamRead_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osContRamWrite_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osPfsSelectBank_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osMotorAccess_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osMotorInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }

// ---- VI / SP / DP / audio interface: the host renders and mixes -----------------------------------------------
void osViBlack_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetMode_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetSpecialFeatures_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSwapBuffer_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViGetCurrentFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(LINK64_FRAMEBUFFER); }
void osViGetNextFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(LINK64_FRAMEBUFFER); }
void link64_audio_sp_task(uint32_t task_addr);
void link64_audio_ai_buffer(uint32_t addr, uint32_t len);
uint32_t link64_audio_ai_length(void);
extern uint32_t g_link64_ai_freq;
void osSpTaskLoad_recomp(uint8_t* rdram, recomp_context* ctx) { link64_audio_sp_task((uint32_t)A0); }
void osSpTaskStartGo_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskYield_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskYielded_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawReadIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawWriteIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osDpSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiGetLength_recomp(uint8_t* rdram, recomp_context* ctx) { RET(link64_audio_ai_length()); }
void osAiGetStatus_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiSetFrequency_recomp(uint8_t* rdram, recomp_context* ctx) { g_link64_ai_freq = (uint32_t)A0; RET(A0); }
void osAiSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { link64_audio_ai_buffer((uint32_t)A0, (uint32_t)A1); RET(0); }

// ---- recompiler support: function lookup across the fixed sections and the overlays the game loaded ----------
// Sections 0-2 (makerom, boot, code) never move. Every other section is an overlay: the game loads it into
// its arena with Overlay_Load and relocates its data there. The recompiled code reaches overlay addresses
// through section_addresses[], and indirect calls (actor update/draw functions, etc.) come here with the
// relocated address.
#define LINK64_MAX_LOADED 256
typedef struct { int section; uint32_t base, end; } Loaded;
static Loaded g_loaded[LINK64_MAX_LOADED];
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

static void reset_section_addresses(void) {
    for (int i = 0; i < link64_section_count && i < 1024; i++) section_addresses[i] = (int32_t)link64_sections[i].ram;
}

int link64_overlay_register_vrom(uint32_t vrom, uint32_t ram) {
    static int ready;
    if (!ready) { ready = 1; reset_section_addresses(); }
    if (!vrom || !ram) return -1;
    int s = -1;
    for (int i = 3; i < link64_section_count; i++) if (link64_sections[i].rom == vrom) { s = i; break; }
    if (s < 0) return -1;
    uint32_t end = ram + link64_sections[s].size;
    // forget overlays this one replaces (same section, or overlapping RAM)
    int n = 0;
    for (int i = 0; i < g_nloaded; i++) {
        Loaded e = g_loaded[i];
        if (e.section == s || (e.base < end && ram < e.end)) continue;
        g_loaded[n++] = e;
    }
    g_nloaded = n;
    if (g_nloaded < LINK64_MAX_LOADED) g_loaded[g_nloaded++] = (Loaded){ s, ram, end };
    section_addresses[s] = (int32_t)ram;
    return s;
}

static void scan_table(uint32_t table, int count, int stride, int vrom_ofs, int ram_ofs) {
    for (int i = 0; i < count; i++) {
        uint32_t e = table + (uint32_t)(i * stride);
        uint32_t ram = link64_r32(e + ram_ofs), vrom = link64_r32(e + vrom_ofs);
        if (ram && vrom) link64_overlay_register_vrom(vrom, ram);
    }
}

void link64_overlay_scan_tables(void) {
    g_nloaded = 0;
    reset_section_addresses();
    scan_table(OOT_ACTOR_OVL_TABLE, 471, 0x20, 0x00, 0x10);
    scan_table(OOT_EFFECTSS_OVL, 37, 0x1C, 0x00, 0x10);
    scan_table(OOT_KALEIDO_OVL, 2, 0x1C, 0x04, 0x00);
    scan_table(OOT_GAMESTATE_OVL, 6, 0x30, 0x04, 0x00);
    link64_log("overlays loaded in the state image: %d", g_nloaded);
}

recomp_func_t* get_function(int32_t vram) {
    uint32_t v = (uint32_t)vram;
    for (int s = 0; s < 3; s++) {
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
    static uint32_t last_missing;
    if (v != last_missing) { last_missing = v; link64_log("no function at %08X", v); }
    return link64_missing_function;
}

// Overlay_Load(vromStart, vromEnd, vramStart, vramEnd, allocatedRamAddr): the game's loader (DMA + relocation),
// then remember where the overlay's code now lives.
void link64_orig_Overlay_Load(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Overlay_Load(uint8_t* rdram, recomp_context* ctx) {
    uint32_t vrom = A0, ram = STACK_ARG(0);
    link64_orig_Overlay_Load(rdram, ctx);
    link64_overlay_register_vrom(vrom, ram);
}

// DmaMgr_RequestSync(ram, vrom, size) / DmaMgr_RequestAsync(req, ram, vrom, size, unk, queue, msg):
// the decompressed ROM has vrom == rom, so both are plain copies.
RECOMP_FUNC void DmaMgr_RequestSync(uint8_t* rdram, recomp_context* ctx) {
    rom_copy(rdram, A0, A1, A2);
    RET(0);
}
RECOMP_FUNC void DmaMgr_RequestAsync(uint8_t* rdram, recomp_context* ctx) {
    uint32_t req = A0, ram = A1, vrom = A2, size = A3, queue = STACK_ARG(1), msg = STACK_ARG(2);
    // DmaRequest: +0 vromAddr, +4 dramAddr, +8 size, +0x18 notifyQueue, +0x1C notifyMsg
    MEM_W(0x0, (gpr)(int32_t)req) = (int32_t)vrom;
    MEM_W(0x4, (gpr)(int32_t)req) = (int32_t)ram;
    MEM_W(0x8, (gpr)(int32_t)req) = (int32_t)size;
    MEM_W(0x18, (gpr)(int32_t)req) = (int32_t)queue;
    MEM_W(0x1C, (gpr)(int32_t)req) = (int32_t)msg;
    rom_copy(rdram, ram, vrom, size);
    if (queue) link64_mq_send(rdram, queue, msg);
    RET(0);
}

// ---- 64-bit helpers and other libultra calls N64Recomp leaves to the runtime ------------------------------------
#define U64_ARG(hi, lo) (((uint64_t)(uint32_t)(hi) << 32) | (uint32_t)(lo))
void __ull_div_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t a = U64_ARG(ctx->r4, ctx->r5), b = U64_ARG(ctx->r6, ctx->r7), r = b ? a / b : 0;
    ctx->r2 = (gpr)(int32_t)(r >> 32); ctx->r3 = (gpr)(int32_t)r;
}
void __ll_div_recomp(uint8_t* rdram, recomp_context* ctx) {
    int64_t a = (int64_t)U64_ARG(ctx->r4, ctx->r5), b = (int64_t)U64_ARG(ctx->r6, ctx->r7), r = b ? a / b : 0;
    ctx->r2 = (gpr)(int32_t)((uint64_t)r >> 32); ctx->r3 = (gpr)(int32_t)r;
}
void __ll_mul_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t r = U64_ARG(ctx->r4, ctx->r5) * U64_ARG(ctx->r6, ctx->r7);
    ctx->r2 = (gpr)(int32_t)(r >> 32); ctx->r3 = (gpr)(int32_t)r;
}
void __ull_rem_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t a = U64_ARG(ctx->r4, ctx->r5), b = U64_ARG(ctx->r6, ctx->r7), r = b ? a % b : 0;
    ctx->r2 = (gpr)(int32_t)(r >> 32); ctx->r3 = (gpr)(int32_t)r;
}
void __ull_to_d_recomp(uint8_t* rdram, recomp_context* ctx) { ctx->f0.d = (double)U64_ARG(ctx->r4, ctx->r5); }
void __ull_to_f_recomp(uint8_t* rdram, recomp_context* ctx) { ctx->f0.fl = (float)U64_ARG(ctx->r4, ctx->r5); }
void osEPiReadIo_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (handle, devAddr, u32* data)
    uint32_t dev = A1 & 0x0FFFFFFF, v = 0;
    for (int i = 0; i < 4; i++) v = (v << 8) | (dev + i < g_link64.rom_size ? g_link64.rom[dev + i] : 0);
    MEM_W(0, (gpr)(int32_t)A2) = (int32_t)v;
    RET(0);
}
void osEPiWriteIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osGetMemSize_recomp(uint8_t* rdram, recomp_context* ctx) { RET(LINK64_GAME_RAM_SIZE); }
void osLeoDiskInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osStopThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osStopTimer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void link64_missing_function(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void do_break(uint32_t vram) { link64_log("break at %08X", vram); }
void switch_error(const char* func, uint32_t vram, uint32_t jtbl) {
    link64_log("switch error in %s at %08X (table %08X)", func, vram, jtbl);
}
void pause_self(uint8_t* rdram) { link64_log("pause_self"); }
void recomp_syscall_handler(uint8_t* rdram, recomp_context* ctx, int32_t instruction_vram) {
    link64_log("syscall at %08X", (uint32_t)instruction_vram);
}
void cop0_status_write(recomp_context* ctx, gpr value) { ctx->status_reg = (uint32_t)value; }
gpr cop0_status_read(recomp_context* ctx) { return (gpr)(int32_t)ctx->status_reg; }

// ---- referenced only through the indirect-call table --------------------------------------------------
void osJamMesg_recomp(uint8_t* rdram, recomp_context* ctx) { RET(link64_mq_send(rdram, A0, A1)); }
void osGetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) { RET(10); }
void osSetTimer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osEPiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (handle, direction, devAddr, dramAddr, size)
    if (A1 == 0) rom_copy(rdram, A3, A2, STACK_ARG(0));
    RET(0);
}
void __osSetFpcCsr_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x01000800); }
void __osSpSetPc_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }

// ---- other libultra calls the game makes -----------------------------------------------------------------------------------
void __osEnqueueThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osPopThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osDestroyThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osGetThreadId_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osContStartQuery_recomp(uint8_t* rdram, recomp_context* ctx) { link64_mq_send(rdram, A0, 0); RET(0); }
void osContGetQuery_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (int p = 0; p < 4; p++) {
        uint32_t a = A0 + p * 4;
        MEM_H(0, (gpr)(int32_t)a) = p ? 0 : 0x0005;
        MEM_B(2, (gpr)(int32_t)a) = 0;
        MEM_B(3, (gpr)(int32_t)a) = p ? 8 : 0;
    }
    RET(0);
}
void osContReset_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osMotorStart_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osMotorStop_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
#define PFS_STUB(n) void n##_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
PFS_STUB(osPfsAllocateFile) PFS_STUB(osPfsDeleteFile) PFS_STUB(osPfsFileState) PFS_STUB(osPfsFindFile)
PFS_STUB(osPfsFreeBlocks) PFS_STUB(osPfsInitPak) PFS_STUB(osPfsNumFiles) PFS_STUB(osPfsReadWriteFile)
PFS_STUB(osPfsRepairId)
void osSetTime_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osUnmapTLBAll_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osViSetYScale_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
