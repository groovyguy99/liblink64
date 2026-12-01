// liblink64 actors: what counts as "Link" (Player, Navi, and everything he spawns: arrows, seeds, bombs,
// bombchus, boomerang, hookshot, magic), removal of everything else in the scene, Link's attacks, and
// scene restarts (age change, void-out, death/respawn) handled the way Graph_ThreadEntry does on the console.
#include "link64_internal.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define FN_ACTOR_KILL          0x80020EB4u
#define FN_GAMESTATE_INIT      0x800A0DF8u
#define FN_GAMESTATE_DESTROY   0x800A0EF0u
#define GAMESTATE_TABLE        0x800F1340u
#define GAMESTATE_PLAY         3
#define ACTORCTX_LISTS         (OOT_PLAY + 0x1C24 + 0x0C)
#define ACTOR_NEXT             0x124
#define ACTOR_PARENT           0x118
#define ACTOR_CHILD            0x11C
#define PLAYER_HELD_ACTOR      0x39C
#define PLAYER_MELEE_STATE     0x833
#define PLAYER_MELEE_INFO      0x8A4    // WeaponInfo[3] { s32 active; Vec3f tip; Vec3f base; }

enum { ID_PLAYER = 0x0000, ID_EN_BOM = 0x0010, ID_EN_ARROW = 0x0016, ID_EN_ELF = 0x0018, ID_EN_BOOM = 0x0032,
       ID_EN_M_FIRE1 = 0x0056, ID_EN_M_THUNDER = 0x0057, ID_ARMS_HOOK = 0x0066, ID_MAGIC_WIND = 0x009E,
       ID_MAGIC_FIRE = 0x009F, ID_EN_BOM_CHU = 0x00DA, ID_MAGIC_DARK = 0x00F4, ID_ARROW_FIRE = 0x010A,
       ID_ARROW_ICE = 0x010B, ID_ARROW_LIGHT = 0x010C };

static int is_link_item(uint16_t id) {
    switch (id) {
    case ID_EN_BOM: case ID_EN_ARROW: case ID_EN_ELF: case ID_EN_BOOM: case ID_EN_M_FIRE1: case ID_EN_M_THUNDER:
    case ID_ARMS_HOOK: case ID_MAGIC_WIND: case ID_MAGIC_FIRE: case ID_EN_BOM_CHU: case ID_MAGIC_DARK:
    case ID_ARROW_FIRE: case ID_ARROW_ICE: case ID_ARROW_LIGHT: return 1;
    }
    return 0;
}

int link64_is_links_actor(uint32_t actor) {
    uint32_t pl = link64_player();
    if (!pl || !actor) return 0;
    if (actor == pl) return 1;
    if (link64_r32(pl + PLAYER_HELD_ACTOR) == actor) return 1;
    if (link64_r32(actor + ACTOR_PARENT) == pl) return 1;
    return is_link_item(link64_r16(actor));
}

// Everything that is not Link's leaves the scene: the host world has its own inhabitants.
void link64_actors_frame(void) {
    uint32_t pl = link64_player();
    if (!pl) return;
    for (int cat = 0; cat < 12; cat++) {
        uint32_t a = link64_r32(ACTORCTX_LISTS + cat * 8 + 4);
        for (int guard = 0; a && guard < 400; guard++) {
            uint32_t next = link64_r32(a + ACTOR_NEXT);
            if (!link64_is_links_actor(a) && link64_r32(a + 0x130) /* update */) link64_call_args(FN_ACTOR_KILL, a, 0, 0, 0);
            a = next;
        }
    }
}

// ---- restarts ----------------------------------------------------------------------------------------------
// A scene change ends the play state (running = 0). The console's graph thread then destroys it and starts
// the next game state; here the next one is always Play again, at the same address.
static float g_keep_pos[3], g_keep_yaw; static int g_keep_valid;
int link64_restart_play(void) {
    uint32_t pl = link64_player();
    if (pl) {
        for (int i = 0; i < 3; i++) g_keep_pos[i] = link64_rf(pl + 0x24 + 4 * i);
        g_keep_yaw = (int16_t)link64_r16(pl + 0xB6) * (3.14159265f / 32768.0f);
        g_keep_valid = 1;
    }
    uint32_t ovl = GAMESTATE_TABLE + GAMESTATE_PLAY * 0x30;
    uint32_t gfx = link64_r32(OOT_PLAY + 0);
    uint32_t size = link64_r32(ovl + 0x2C);
    link64_call_args(FN_GAMESTATE_DESTROY, OOT_PLAY, 0, 0, 0);
    for (uint32_t i = 0; i < size; i += 4) link64_w32(OOT_PLAY + i, 0);
    link64_call_args(FN_GAMESTATE_INIT, OOT_PLAY, link64_r32(ovl + 0x18), gfx, 0);
    link64_log("play state restarted (scene %d, age %d)", (int16_t)link64_r16(OOT_PLAY + 0xA4), (int)link64_r32(OOT_SAVE_CONTEXT + 4));
    return link64_player() != 0;
}
// After a restart Link appears at the scene entrance: put him back where the host had him.
void link64_restore_after_restart(void) {
    if (!g_keep_valid) return;
    g_keep_valid = 0;
    link64_link_set_position(0, g_keep_pos[0], g_keep_pos[1], g_keep_pos[2]);
    link64_link_set_angle(0, g_keep_yaw);
}

void link64_fix_age_equipment(void);

LINK64_API void link64_link_set_age(int id, int age) {
    (void)id;
    age = age ? 1 : 0;   // 0 adult, 1 child (LinkAge)
    if (!g_link64.alive || (int)link64_r32(OOT_SAVE_CONTEXT + 4) == age) return;
    link64_w32(OOT_SAVE_CONTEXT + 4, (uint32_t)age);   // Play_Destroy swaps the age's equipment
    link64_w8(OOT_PLAY + 0x11DE8, (uint8_t)age);         // linkAgeOnLoad: Player_Destroy copies it back to the save
    link64_restart_play();
    link64_restore_after_restart();
    link64_fix_age_equipment();
}

// ---- attacks -------------------------------------------------------------------------------------------------
static uint32_t g_swing_id, g_prev_melee;

LINK64_API int link64_get_attacks(int id, Link64Attack* out, int max) {
    (void)id;
    uint32_t pl = link64_player();
    if (!pl || !out || max <= 0 || !g_link64.alive) return 0;
    int n = 0;
    uint8_t melee = link64_r8(pl + PLAYER_MELEE_STATE);
    if (melee && !g_prev_melee) g_swing_id++;
    g_prev_melee = melee;
    if (melee) {
        // Sword / Deku stick / hammer: spheres along each active blade segment (tip..base).
        for (int w = 0; w < 3 && n < max; w++) {
            uint32_t wi = pl + PLAYER_MELEE_INFO + w * 0x1C;
            if (!link64_r32(wi)) continue;
            float a[3], b[3];
            for (int i = 0; i < 3; i++) { a[i] = link64_rf(wi + 4 + 4 * i); b[i] = link64_rf(wi + 0x10 + 4 * i); }
            float d = sqrtf((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2]));
            for (int k = 0; k < 3 && n < max; k++) {
                float t = (k + 0.5f) / 3.0f;
                Link64Attack* o = &out[n++];
                for (int i = 0; i < 3; i++) o->position[i] = b[i] + (a[i] - b[i]) * t;
                o->radius = fmaxf(d / 3.0f, 8.0f);
                o->handle = 0x53000000u | (g_swing_id & 0xFFFFFF);
                // Deku stick and Megaton Hammer swings use the same weapon info but are not blades
                const uint8_t ia = link64_r8(pl + 0x141);   // heldItemAction (retail offset)
                o->kind = (ia == 0x06 || ia == 0x07) ? LINK64_ATTACK_OTHER : LINK64_ATTACK_SWORD;
            }
        }
    }
    for (int cat = 0; cat < 12 && n < max; cat++) {
        uint32_t a = link64_r32(ACTORCTX_LISTS + cat * 8 + 4);
        for (int guard = 0; a && guard < 400 && n < max; guard++, a = link64_r32(a + ACTOR_NEXT)) {
            uint16_t aid = link64_r16(a);
            int kind = 0; float radius = 0;
            switch (aid) {
            case ID_EN_ARROW:   // arrows and seeds stop (speed 0) once they stick in something; then they no longer hit
                if (link64_rf(a + 0x68) != 0.0f) { kind = LINK64_ATTACK_PROJECTILE; radius = 12; }
                break;
            case ID_EN_BOOM: case ID_ARMS_HOOK: kind = LINK64_ATTACK_PROJECTILE; radius = 12; break;
            case ID_EN_BOM:   // the explosion collider is on (AT_ON) only while it blows up
                // actionFunc (retail 0x1F4: Actor is 0x13C without dbgPad) == EnBom_Explode (vram 0x80870D80, relocated by the actor's overlay entry)
                {
                    uint32_t ovl = link64_r32(a + 0x138), fn = 0x80870D80u;
                    if (ovl && link64_r32(ovl + 0x10)) fn = fn - link64_r32(ovl + 0x08) + link64_r32(ovl + 0x10);
                    if (getenv("LINK64_BOMBLOG")) link64_log("bomb %08X timer %d act %08X explode %08X ovl %08X", a, (int16_t)link64_r16(a + 0x1E8), link64_r32(a + 0x1F4), fn, ovl);
                    if (link64_r32(a + 0x1F4) == fn) { kind = LINK64_ATTACK_EXPLOSION; radius = 90; }
                }
                break;
            case ID_EN_M_THUNDER: kind = LINK64_ATTACK_OTHER; radius = 70; break;   // spin attack
            case ID_MAGIC_FIRE: kind = LINK64_ATTACK_OTHER; radius = 220; break;    // Din's Fire
            case ID_EN_M_FIRE1: case ID_ARROW_FIRE: case ID_ARROW_ICE: case ID_ARROW_LIGHT: kind = LINK64_ATTACK_OTHER; radius = 30; break;
            }
            if (!kind) continue;
            Link64Attack* o = &out[n++];
            for (int i = 0; i < 3; i++) o->position[i] = link64_rf(a + 0x24 + 4 * i);
            o->radius = radius;
            o->handle = a;
            o->kind = kind;
        }
    }
    return n;
}

// ---- being hit by the host world --------------------------------------------------------------------------
// The same path an OoT enemy uses (Actor_SetPlayerKnockback): Player_UpdateDamage applies the damage, plays
// the hurt voice / flash / invincibility frames and the knockback animation. Player fields are retail offsets.
LINK64_API void link64_link_hurt(int id, int damage, float from_x, float from_z, int large) {
    (void)id;
    uint32_t pl = link64_player();
    if (!pl || !g_link64.alive) return;
    float dx = link64_rf(pl + 0x24) - from_x, dz = link64_rf(pl + 0x2C) - from_z;
    int16_t rot = (int16_t)lroundf(atan2f(dx, dz) * (32768.0f / 3.14159265f));
    link64_w8(pl + 0x890, (uint8_t)(damage < 0 ? 0 : damage > 255 ? 255 : damage));
    link64_w8(pl + 0x891, (uint8_t)(large ? 2 : 1));     // PLAYER_KNOCKBACK_LARGE / SMALL
    link64_w16(pl + 0x892, (uint16_t)rot);
    link64_wf(pl + 0x894, large ? 8.0f : 4.0f);
    link64_wf(pl + 0x898, large ? 8.0f : 0.0f);
}

// ---- items and equipment (what OoT's pause menu does) --------------------------------------------------------
#define SAVE_BUTTON_ITEMS  (OOT_SAVE_CONTEXT + 0x68)   // equips.buttonItems[4]: B, C-left, C-down, C-right
#define SAVE_C_SLOTS       (OOT_SAVE_CONTEXT + 0x6C)   // equips.cButtonSlots[3]
#define SAVE_EQUIPMENT     (OOT_SAVE_CONTEXT + 0x70)   // equips.equipment: sword | shield << 4 | tunic << 8 | boots << 12
#define SAVE_ITEMS         (OOT_SAVE_CONTEXT + 0x74)   // inventory.items[24]
#define FN_PLAYER_SET_EQUIPMENT_DATA 0x80079764u

// gItemAgeReqs (ovl_kaleido_scope): 0 adult only, 1 child only, 9 either; items 0x00..0x37.
static const uint8_t k_age_req[0x38] = {
    1, 9, 9, 0, 0, 9, 1, 9, 9, 9, 0, 0, 0, 9, 1, 9, 1, 0, 0, 9,
    9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
// gItemSlots (z_inventory.c) for items 0x00..0x37.
static const uint8_t k_item_slot[0x38] = {
    0, 1, 2, 3, 4, 5, 6, 7, 7, 8, 9, 9, 10, 11, 12, 13, 14, 15, 16, 17,
    18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 23, 23, 23, 23, 23, 23, 23,
    23, 23, 23, 23, 23, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22,
};

LINK64_API int link64_link_set_c_item(int id, int button, int item) {
    (void)id;
    if (!g_link64.alive || button < 0 || button > 2 || item < 0 || item >= 0x38) return 0;
    const int age = (int)link64_r32(OOT_SAVE_CONTEXT + 4);   // 0 adult, 1 child
    if (k_age_req[item] != 9 && k_age_req[item] != age) return 0;
    // the slot that already holds it (bottles can be in any of four), else its own slot
    int slot = -1;
    for (int s = 0; s < 24 && slot < 0; s++) if (link64_r8(SAVE_ITEMS + s) == (uint8_t)item) slot = s;
    if (slot < 0) { slot = k_item_slot[item]; link64_w8(SAVE_ITEMS + slot, (uint8_t)item); }
    // an item already on another C button swaps over, as on the pause screen
    for (int b = 0; b < 3; b++)
        if (b != button && link64_r8(SAVE_BUTTON_ITEMS + 1 + b) == (uint8_t)item) {
            link64_w8(SAVE_BUTTON_ITEMS + 1 + b, link64_r8(SAVE_BUTTON_ITEMS + 1 + button));
            link64_w8(SAVE_C_SLOTS + b, link64_r8(SAVE_C_SLOTS + button));
        }
    link64_w8(SAVE_BUTTON_ITEMS + 1 + button, (uint8_t)item);
    link64_w8(SAVE_C_SLOTS + button, (uint8_t)slot);
    return 1;
}

LINK64_API int link64_link_get_c_item(int id, int button) {
    (void)id;
    if (!g_link64.alive || button < 0 || button > 2) return -1;
    const uint8_t it = link64_r8(SAVE_BUTTON_ITEMS + 1 + button);
    return it == 0xFF ? -1 : it;
}

LINK64_API int link64_link_set_equipment(int id, int type, int value) {
    (void)id;
    if (!g_link64.alive || type < 0 || type > 3 || value < 0 || value > 3) return 0;
    const int age = (int)link64_r32(OOT_SAVE_CONTEXT + 4);
    // Kaleido age rules: child: Kokiri sword, Deku or Hylian shield, Kokiri tunic and boots;
    // adult: no Kokiri sword, no Deku shield.
    if (age == 1 && value > 1 && type != 1) return 0;
    if (age == 1 && type == 1 && value > 2) return 0;
    if (age == 0 && (type == 0 || type == 1) && value == 1) return 0;
    uint16_t eq = link64_r16(SAVE_EQUIPMENT);
    eq = (uint16_t)((eq & ~(0xF << (type * 4))) | (value << (type * 4)));
    link64_w16(SAVE_EQUIPMENT, eq);
    if (type == 0) {   // the B button holds the sword
        static const uint8_t swords[4] = { 0xFF, 0x3B, 0x3C, 0x3D };
        link64_w8(SAVE_BUTTON_ITEMS, swords[value]);
    }
    const uint32_t pl = link64_player();
    if (pl) link64_call_args(FN_PLAYER_SET_EQUIPMENT_DATA, OOT_PLAY, pl, 0, 0);
    return 1;
}

// A save that never had the other age leaves that age's equipment empty or child-only (Kokiri sword on adult
// Link). The game avoids it with the Temple of Time cutscene; here: give the age its usual gear.
void link64_fix_age_equipment(void) {
    const int age = (int)link64_r32(OOT_SAVE_CONTEXT + 4);
    const uint16_t eq = link64_r16(SAVE_EQUIPMENT);
    const int sword = eq & 0xF, shield = (eq >> 4) & 0xF, tunic = (eq >> 8) & 0xF, boots = (eq >> 12) & 0xF;
    if (age == 0) {
        if (sword < 2) link64_link_set_equipment(0, 0, 2);     // Master Sword
        if (shield < 2) link64_link_set_equipment(0, 1, 2);    // Hylian Shield
    } else {
        if (sword != 1) link64_link_set_equipment(0, 0, 1);    // Kokiri Sword
        if (shield > 2) link64_link_set_equipment(0, 1, 1);    // Deku Shield
        if (tunic != 1) link64_link_set_equipment(0, 2, 1);
        if (boots != 1) link64_link_set_equipment(0, 3, 1);
    }
    if (tunic == 0) link64_link_set_equipment(0, 2, 1);
    if (boots == 0) link64_link_set_equipment(0, 3, 1);
    // C buttons holding items of the other age are cleared, as Kaleido greys them out
    for (int b = 0; b < 3; b++) {
        const uint8_t it = link64_r8(SAVE_BUTTON_ITEMS + 1 + b);
        if (it < 0x38 && k_age_req[it] != 9 && k_age_req[it] != age) link64_w8(SAVE_BUTTON_ITEMS + 1 + b, 0xFF);
    }
}
