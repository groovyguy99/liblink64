// liblink64 engine driver: one game frame per tick on a single thread.
//
// Ocarina of Time's graph thread runs Graph_Update(gfxCtx, gameState) once a frame: it builds the display
// lists, reads the controller (GameState_ReqPadData -> PadMgr_RequestPadData copies gPadMgr.inputs), runs the
// game state's main (Play_Main: Play_Update moves every actor, Play_Draw draws them), hands the frame to the
// RSP (Graph_TaskSet00) and updates the sound requests (Audio_Update). liblink64 calls Graph_Update itself.
// The controller thread is not run: the host's pad is written into gPadMgr.inputs[0] before each frame, with
// press/rel worked out the way PadMgr_UpdateInputs does.
#include "link64_internal.h"
#include <string.h>
#include <math.h>

#define PADMGR_INPUTS (OOT_PAD_MGR + 0x230)   // Input[4]: cur, prev, press, rel (OSContPad 6 bytes each)
#define GS_RUNNING 0x98

uint32_t link64_player(void) {
    // play->actorCtx.actorLists[ACTORCAT_PLAYER].head: actorCtx at +0x1C24, lists at +0x0C (8 bytes each), cat 2
    return link64_r32(OOT_PLAY + 0x1C24 + 0x0C + 2 * 8 + 4);
}

void link64_engine_init(void) {
    link64_overlay_scan_tables();
    link64_log("liblink64: scene %d, player %08X, play main %08X", (int16_t)link64_r16(OOT_PLAY + 0xA4),
               link64_player(), link64_r32(OOT_PLAY + 4));
}

static void write_pad_part(uint32_t a, uint16_t buttons, int8_t x, int8_t y) {
    link64_w16(a, buttons); link64_w8(a + 2, (uint8_t)x); link64_w8(a + 3, (uint8_t)y); link64_w8(a + 4, 0);
}
static int8_t rel_axis(int v) {
    // PadUtils_UpdateRelXY: 7-unit dead zone, saturates at 60
    if (v > 7) return (int8_t)(v < 0x43 ? v - 7 : 0x43 - 7);
    if (v < -7) return (int8_t)(v > -0x43 ? v + 7 : -0x43 + 7);
    return 0;
}
static void write_pad(void) {
    const Link64Pad* p = &g_link64.pad; const Link64Pad* q = &g_link64.prev_pad;
    uint16_t diff = p->buttons ^ q->buttons;
    write_pad_part(PADMGR_INPUTS + 0x0, p->buttons, p->stick_x, p->stick_y);
    write_pad_part(PADMGR_INPUTS + 0x6, q->buttons, q->stick_x, q->stick_y);
    write_pad_part(PADMGR_INPUTS + 0xC, p->buttons & diff, (int8_t)(p->stick_x - q->stick_x), (int8_t)(p->stick_y - q->stick_y));
    write_pad_part(PADMGR_INPUTS + 0x12, q->buttons & diff, rel_axis(p->stick_x), rel_axis(p->stick_y));
    for (int port = 1; port < 4; port++)
        for (int k = 0; k < 0x18; k += 4) link64_w32(PADMGR_INPUTS + port * 0x18 + k, 0);
    g_link64.prev_pad = *p;
}

void link64_runtime_advance_frame(void);
void link64_render_begin_frame(void);
void link64_engine_frame(void) {
    if (!link64_r32(OOT_PLAY + GS_RUNNING)) {
        // scene change (age switch, void-out, respawn after a game over): start Play again like Graph_ThreadEntry
        int link64_restart_play(void); void link64_restore_after_restart(void);
        if (!link64_restart_play()) { static int said; if (!said++) link64_log("play state could not restart"); return; }
        link64_restore_after_restart();
    }
    link64_runtime_advance_frame();
    write_pad();
    link64_render_begin_frame();
    link64_call_args(FN_GRAPH_UPDATE, link64_r32(OOT_PLAY + 0), OOT_PLAY, 0, 0);
    g_link64.frame++;
}

// Stick directions are relative to the host's camera: Player turns the stick angle by this yaw.
void link64_orig_Camera_GetInputDirYaw(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Camera_GetInputDirYaw(uint8_t* rdram, recomp_context* ctx) {
    if (!g_link64.have_cam) { link64_orig_Camera_GetInputDirYaw(rdram, ctx); return; }
    int32_t yaw = (int32_t)lroundf(g_link64.cam_yaw * (32768.0f / 3.14159265f));
    ctx->r2 = (gpr)(int32_t)(int16_t)yaw;
}
