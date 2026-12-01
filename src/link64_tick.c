// liblink64 public API: create / tick / state.
#include "link64_internal.h"
#include <string.h>
#include <math.h>

// Player / Actor offsets of the retail game: the decomp's player.h numbers are for DEBUG_FEATURES builds,
// whose Actor has 0x10 more bytes (dbgPad at 0x13C), so every Player field after the Actor is 0x10 lower here.
#define ACTOR_WORLD_POS   0x24
#define ACTOR_VELOCITY    0x5C
#define ACTOR_SPEED       0x68
#define ACTOR_BGCHECK     0x88
#define ACTOR_YDIST_WATER 0x84
#define ACTOR_SHAPE_ROTY  0xB6
#define ACTOR_WORLD_ROTY  0x32
#define PLAYER_TUNIC      0x13C
#define PLAYER_SWORD      0x13D
#define PLAYER_SHIELD     0x13E
#define PLAYER_BOOTS      0x13F
#define PLAYER_HELD_IA    0x141
#define PLAYER_ACTION     0x664
#define PLAYER_FLAGS1     0x66C
#define PLAYER_FLAGS2     0x670
#define PLAYER_ANIM       (0x1A4 + 0x08)   // skelAnime.animation
#define SAVE_AGE          (OOT_SAVE_CONTEXT + 0x04)
#define SAVE_HEALTH_CAP   (OOT_SAVE_CONTEXT + 0x2E)
#define SAVE_HEALTH       (OOT_SAVE_CONTEXT + 0x30)

void link64_engine_frame(void);
int link64_render_link(Link64GeometryBuffers* geo);
void link64_audio_after_game_tick(void);
void link64_collision_frame(void);

static void read_state(Link64State* s) {
    uint32_t p = link64_player();
    memset(s, 0, sizeof *s);
    if (!p) return;
    for (int i = 0; i < 3; i++) {
        s->position[i] = link64_rf(p + ACTOR_WORLD_POS + 4 * i);
        s->velocity[i] = link64_rf(p + ACTOR_VELOCITY + 4 * i);
    }
    s->face_angle = (int16_t)link64_r16(p + ACTOR_SHAPE_ROTY) * (3.14159265f / 32768.0f);
    s->health = (int16_t)link64_r16(SAVE_HEALTH);
    s->max_health = (int16_t)link64_r16(SAVE_HEALTH_CAP);
    s->action = (int32_t)link64_r32(p + PLAYER_ACTION);
    s->anim = (int32_t)link64_r32(p + PLAYER_ANIM);
    s->flags = link64_r32(p + PLAYER_FLAGS1);
    s->flags2 = link64_r32(p + PLAYER_FLAGS2);
    s->age = (uint8_t)link64_r32(SAVE_AGE);
    s->tunic = link64_r8(p + PLAYER_TUNIC);
    s->sword = link64_r8(p + PLAYER_SWORD);
    s->shield = link64_r8(p + PLAYER_SHIELD);
    s->boots = link64_r8(p + PLAYER_BOOTS);
    s->held_item = link64_r8(p + PLAYER_HELD_IA);
    uint16_t bg = link64_r16(p + ACTOR_BGCHECK);
    s->on_ground = (bg & 1) != 0;          // BGCHECKFLAG_GROUND
    s->in_water = (bg & 0x20) != 0;        // BGCHECKFLAG_WATER
}

LINK64_API int link64_link_create(float x, float y, float z) {
    if (!g_link64.initialized || g_link64.alive) return -1;
    if (!link64_player()) { link64_log("no Player actor in the state image"); return -1; }
    g_link64.alive = 1;
    link64_link_set_position(0, x, y, z);
    return 0;
}
LINK64_API void link64_link_delete(int id) { (void)id; g_link64.alive = 0; }

LINK64_API void link64_link_set_position(int id, float x, float y, float z) {
    (void)id;
    uint32_t p = link64_player();
    if (!p) return;
    float v[3] = { x, y, z };
    for (int i = 0; i < 3; i++) {
        link64_wf(p + ACTOR_WORLD_POS + 4 * i, v[i]);
        link64_wf(p + 0x08 + 4 * i, v[i]);          // home.pos
        link64_wf(p + 0x100 + 4 * i, v[i]);         // prevPos
        link64_wf(p + ACTOR_VELOCITY + 4 * i, 0);
    }
    link64_wf(p + ACTOR_SPEED, 0);
}
LINK64_API void link64_link_set_angle(int id, float radians) {
    (void)id;
    uint32_t p = link64_player();
    if (!p) return;
    int16_t a = (int16_t)lroundf(radians * (32768.0f / 3.14159265f));
    link64_w16(p + ACTOR_SHAPE_ROTY, (uint16_t)a);
    link64_w16(p + ACTOR_WORLD_ROTY, (uint16_t)a);
}
LINK64_API void link64_link_set_health(int id, int hp) {
    (void)id;
    int cap = (int16_t)link64_r16(SAVE_HEALTH_CAP);
    if (hp > cap) hp = cap;
    if (hp < 0) hp = 0;
    link64_w16(SAVE_HEALTH, (uint16_t)hp);
}

static int8_t axis(float v) {
    if (v > 1) v = 1; else if (v < -1) v = -1;
    return (int8_t)lroundf(v * 80.0f);
}

LINK64_API void link64_link_tick(int id, const Link64Inputs* in, Link64State* out, Link64GeometryBuffers* geo) {
    (void)id;
    if (!g_link64.alive) { if (out) read_state(out); if (geo) geo->num_triangles = 0; return; }
    uint16_t b = 0;
    if (in) {
        // N64 buttons: A 8000, B 4000, Z 2000, Start 1000, D 0F00, L 0020, R 0010, C-up 0008, C-down 0004,
        // C-left 0002, C-right 0001
        if (in->button_a) b |= 0x8000;
        if (in->button_b) b |= 0x4000;
        if (in->button_z) b |= 0x2000;
        if (in->button_start) b |= 0x1000;
        if (in->dpad & 1) b |= 0x0800;
        if (in->dpad & 2) b |= 0x0400;
        if (in->dpad & 4) b |= 0x0200;
        if (in->dpad & 8) b |= 0x0100;
        if (in->button_l) b |= 0x0020;
        if (in->button_r) b |= 0x0010;
        if (in->c_up) b |= 0x0008;
        if (in->c_down) b |= 0x0004;
        if (in->c_left) b |= 0x0002;
        if (in->c_right) b |= 0x0001;
        g_link64.pad.buttons = b;
        g_link64.pad.stick_x = axis(in->stick_x);
        g_link64.pad.stick_y = axis(in->stick_y);
        float lx = in->cam_look_x, lz = in->cam_look_z;
        if (lx * lx + lz * lz > 1e-6f) { g_link64.cam_yaw = atan2f(lx, lz); g_link64.have_cam = 1; }
    }
    link64_collision_frame();
    // The magic meter's capacity lives outside the save (gSaveContext.magicCapacity) and is 0 in a state image
    // taken before the meter grew; spells refuse to cast with capacity 0. Give it the save's magic level.
    {
        const int lvl = (int8_t)link64_r8(OOT_SAVE_CONTEXT + 0x32);
        if (lvl > 0 && link64_r8(OOT_SAVE_CONTEXT + 0x3A) && (int16_t)link64_r16(OOT_SAVE_CONTEXT + 0x13F4) == 0)
            link64_w16(OOT_SAVE_CONTEXT + 0x13F4, (uint16_t)(lvl * 0x30));
    }
    // Farore's Wind. Ocarina of Time allows it only in dungeons (interfaceCtx.restrictions.farores, play+0x104F0
    // +0x26B), and a second cast warps to the saved point through a text box and a scene change, neither of
    // which a host world has. The restriction is lifted, and once a cast has finished the saved point
    // (respawn[RESPAWN_MODE_TOP].data, save+0x13B3) is cleared, so every cast is the "set warp point" spell.
    if (link64_r8(OOT_PLAY + 0x104F0 + 0x26B)) link64_w8(OOT_PLAY + 0x104F0 + 0x26B, 0);
    if (link64_player() && !(link64_r32(link64_player() + 0x66C) & 0x10000000u) && (int8_t)link64_r8(OOT_SAVE_CONTEXT + 0x13B3) > 0)
        link64_w8(OOT_SAVE_CONTEXT + 0x13B3, 0);
    { void link64_actors_frame(void); link64_actors_frame(); }
    link64_engine_frame();
    if (getenv("LINK64_MAGICLOG")) link64_log("magic state %d cap %d lvl %d magic %d target %d acq %d btn %02X %02X %02X %02X", (int16_t)link64_r16(OOT_SAVE_CONTEXT + 0x13F0), (int16_t)link64_r16(OOT_SAVE_CONTEXT + 0x13F4), (int8_t)link64_r8(OOT_SAVE_CONTEXT + 0x32), (int8_t)link64_r8(OOT_SAVE_CONTEXT + 0x33), (int16_t)link64_r16(OOT_SAVE_CONTEXT + 0x13F8), link64_r8(OOT_SAVE_CONTEXT + 0x3A), link64_r8(OOT_SAVE_CONTEXT + 0x13E2), link64_r8(OOT_SAVE_CONTEXT + 0x13E3), link64_r8(OOT_SAVE_CONTEXT + 0x13E4), link64_r8(OOT_SAVE_CONTEXT + 0x13E5));
    if (getenv("LINK64_MAGICLOG") && link64_player()) link64_log("player ia %d held %d item %d 6ad %d sf1 %08X act %08X", (int8_t)link64_r8(link64_player() + 0x144), (int8_t)link64_r8(link64_player() + 0x141), (int8_t)link64_r8(link64_player() + 0x142), link64_r8(link64_player() + 0x69D), link64_r32(link64_player() + 0x66C), link64_r32(link64_player() + 0x664));
    link64_audio_after_game_tick();
    if (out) read_state(out);
    if (geo) geo->num_triangles = (uint16_t)link64_render_link(geo);
}
