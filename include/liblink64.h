// liblink64: Link from The Legend of Zelda: Ocarina of Time (N64, NTSC-U 1.0) as a library, in the manner of
// libsm64. The game's own recompiled code runs Link (player actor, items, animations, sounds); the host
// supplies input, collision and a camera direction, and draws the triangles the library returns.
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef _WIN32
#  ifdef LIBLINK64_BUILD
#    define LINK64_API __declspec(dllexport)
#  else
#    define LINK64_API __declspec(dllimport)
#  endif
#else
#  define LINK64_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*Link64DebugPrintFunc)(const char* msg);

// Host collision, in library units (= Ocarina of Time units; Link is about 50 tall as a child, 70 as an adult).
// Y is up.
typedef struct {
    // Highest floor at or below y at (x,z). Returns its height (<= -10000 for none), normal and surface kind.
    float (*find_floor)(void* user, float x, float y, float z, float normal[3], int* surface);
    // Lowest ceiling at or above y. Returns its height (>= 10000 for none).
    float (*find_ceiling)(void* user, float x, float y, float z);
    // Push the sphere (p, radius) out of walls. Returns 1 and the pushed position/normal if it touched one.
    int (*resolve_walls)(void* user, float p[3], float radius, float normal[3]);
    // Water surface height at (x,z) or <= -10000 for none.
    float (*find_water)(void* user, float x, float z);
} Link64Collision;
#define LINK64_SURFACE_DEFAULT 0
#define LINK64_SURFACE_WATER   1
#define LINK64_SURFACE_DEATH   2
#define LINK64_SURFACE_SLIDE   3

// N64 controller, the way Ocarina of Time reads it.
typedef struct {
    float stick_x, stick_y;       // -1..1, stick_y up = forward (camera relative)
    float cam_look_x, cam_look_z; // camera forward on the ground plane (host camera)
    uint8_t button_a;             // action (roll, climb, open, talk)
    uint8_t button_b;             // sword
    uint8_t button_z;             // Z-target
    uint8_t button_r;             // shield
    uint8_t button_l;
    uint8_t button_start;
    uint8_t c_left, c_down, c_right; // item buttons
    uint8_t c_up;                    // first-person view
    uint8_t dpad;                    // raw D-pad bits (1 up, 2 down, 4 left, 8 right), unused by the game
} Link64Inputs;

typedef struct {
    float position[3];
    float velocity[3];          // units per tick
    float face_angle;           // radians, 0 = +Z
    int16_t health, max_health; // sixteenths of a heart
    int32_t action;             // Player action function (changes with each move)
    int32_t anim;               // current animation (segment address)
    uint32_t flags;             // Player stateFlags1
    uint32_t flags2;            // Player stateFlags2
    uint8_t age;                // 0 adult, 1 child
    uint8_t sword, shield, tunic, boots; // sword = B item (0x3B Kokiri, 0x3C Master, 0x3D Biggoron, 0xFF none); shield 0 none, 1 Deku, 2 Hylian, 3 Mirror; tunic/boots 0 Kokiri, 1 Goron/Iron, 2 Zora/Hover
    uint8_t held_item;          // item action in hand (PLAYER_IA_*)
    uint8_t in_water, on_ground;
} Link64State;

typedef struct {
    // num_triangles*3 vertices, world space (library units, Y up).
    float* position;   // xyz
    float* normal;     // xyz
    float* color;      // rgb 0..1
    float* uv;         // atlas uv 0..1
    int16_t* tex_index; // optional: per triangle texture index (link64_texture_info) or -1 = untextured
    float* tex_st;      // optional: per vertex texel coordinates inside that texture
    float* alpha;       // optional: per vertex 0..1
    uint16_t num_triangles;
} Link64GeometryBuffers;

#define LINK64_TEXTURE_WIDTH  1024
#define LINK64_TEXTURE_HEIGHT 1024
#define LINK64_MAX_TRIANGLES  4096
typedef struct {
    uint16_t atlas_x, atlas_y, width, height;
    uint8_t wrap_s, wrap_t;
    uint32_t hash;
} Link64TextureInfo;

LINK64_API void link64_register_debug_print_function(Link64DebugPrintFunc f);
// rom: Ocarina of Time NTSC-U 1.0 (.z64/.n64/.v64, compressed as sold); state: liblink64 state image.
// texture_out: RGBA8 atlas LINK64_TEXTURE_WIDTH x LINK64_TEXTURE_HEIGHT (may be NULL). Returns 1 on success.
LINK64_API int link64_global_init(const uint8_t* rom, size_t rom_size, const uint8_t* state, size_t state_size,
                                  uint8_t* texture_out);
LINK64_API void link64_global_terminate(void);
LINK64_API void link64_set_collision(const Link64Collision* col, void* user);

LINK64_API int link64_link_create(float x, float y, float z);
LINK64_API void link64_link_delete(int id);
LINK64_API void link64_link_set_position(int id, float x, float y, float z);
LINK64_API void link64_link_set_angle(int id, float radians);
LINK64_API void link64_link_tick(int id, const Link64Inputs* in, Link64State* out, Link64GeometryBuffers* geo);
// 0 adult, 1 child. Takes effect at once (equipment follows the age, as in the game).
LINK64_API void link64_link_set_age(int id, int age);
LINK64_API void link64_link_set_health(int id, int hp);
// Pause-menu equivalents. button 0 C-left, 1 C-down, 2 C-right; item = OoT ItemID (0x00 Deku Stick ..
// 0x37 Claim Check). Returns 0 if the item is not usable at Link's current age (as the pause screen refuses it).
LINK64_API int link64_link_set_c_item(int id, int button, int item);
LINK64_API int link64_link_get_c_item(int id, int button);   // -1 = empty
// type 0 sword (1 Kokiri, 2 Master, 3 Biggoron), 1 shield (1 Deku, 2 Hylian, 3 Mirror), 2 tunic (1 Kokiri,
// 2 Goron, 3 Zora), 3 boots (1 Kokiri, 2 Iron, 3 Hover). Age rules as in the game; returns 1 if equipped.
LINK64_API int link64_link_set_equipment(int id, int type, int value);
LINK64_API void link64_link_hurt(int id, int damage, float from_x, float from_z, int large); // damage 32 = one heart (OoT halves it); knockback away from (from_x, from_z); large = knocked down

// Attacks: Link's live hit volumes (sword, items, projectiles), library units. handle identifies the volume.
typedef struct { float position[3]; float radius; uint32_t handle; int kind; } Link64Attack;
#define LINK64_ATTACK_SWORD      1
#define LINK64_ATTACK_PROJECTILE 2  // arrow, slingshot seed, boomerang, hookshot tip
#define LINK64_ATTACK_EXPLOSION  3  // bomb, bombchu
#define LINK64_ATTACK_OTHER      4  // hammer, Deku stick, magic
#define LINK64_MAX_ATTACKS 16
LINK64_API int link64_get_attacks(int id, Link64Attack* out, int max);

// Audio (like sm64_audio_tick): interleaved stereo s16 at link64_audio_sample_rate().
LINK64_API uint32_t link64_audio_tick(uint32_t num_queued_samples, uint32_t num_desired_samples, int16_t* out);
LINK64_API uint32_t link64_audio_sample_rate(void);
LINK64_API void link64_set_volume(float volume);          // 1.0 = as on the console
LINK64_API void link64_set_music_volume(float volume);    // 0 (default): no level music / fanfares / ambience
LINK64_API void link64_set_ambience(int on);              // 1: also sounds not made by Link (default 0)

LINK64_API int link64_texture_count(void);
LINK64_API int link64_texture_info(int index, Link64TextureInfo* info);
LINK64_API const uint8_t* link64_texture_atlas(int* generation);

#ifdef __cplusplus
}
#endif
