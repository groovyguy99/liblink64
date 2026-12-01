# liblink64

Link from *The Legend of Zelda: Ocarina of Time* (N64, NTSC-U 1.0) packaged as a drop-in library, the way
[libsm64](https://github.com/libsm64/libsm64) packages Mario from *Super Mario 64* (and `libjim64` / `librayman64`
package Earthworm Jim and Rayman).

Link runs on Ocarina of Time's own recompiled code (N64Recomp of the uncompressed US 1.0 ROM; recomp project in
`recomp/`, generated C in `gen/`). That includes:
- the whole Player actor: walking, running, rolling, jumping, climbing off ledges, Z-targeting, shield, sword
  combos and spin attack, hurt/knockback, death;
- items, through the game's own item actors: Deku Sticks and Nuts, Slingshot, Bow (and magic arrows),
  Boomerang, Bombs, Bombchus, Hookshot/Longshot, Megaton Hammer, Din's Fire, Farore's Wind, Nayru's Love,
  Ocarina, bottles;
- young and adult Link with the game's age rules for equipment and items;
- animation, his mesh and textures, sword trails and item effects, and Navi;
- his voice and sound effects through the game's own audio engine.

The host supplies only collision, input and a camera direction, then draws the triangles it gets back.

No game data ships here. The user's own ROM is loaded at runtime (`link64_global_init`, the compressed retail
`.z64/.n64/.v64` is fine; it is unpacked in memory), together with an 8 MB state image the library boots from.
`link64-state.bin`, which setup makes from the same ROM, is young Link in the Lost Woods with a mostly complete
inventory.

## Download (no build needed)

The [Releases](https://github.com/groovyguy99/liblink64/releases) page has a ready-made Windows x64 build:
`link64.dll`, `link64.lib`, `include/liblink64.h` and `link_statemaker.exe`. All you need with it is your own
Ocarina of Time (USA) 1.0 ROM.

1. Make the state image from your ROM once: `link_statemaker.exe "Legend of Zelda, The - Ocarina of Time (USA).z64" link64-state.bin`.
   It checks that the ROM is the unmodified US 1.0 release (any byte order), unpacks it in memory and boots it to
   make the image.
2. Link `link64.lib` (or load `link64.dll`) in your game, include `liblink64.h` and pass the ROM and
   `link64-state.bin` to `link64_global_init`.

No compiler, Python or Visual C++ redistributable is needed. To build it yourself instead, see Build below.

## Download (no build needed)

The [Releases](https://github.com/groovyguy99/liblink64/releases) page has a ready-made Windows x64 build:
`link64.dll`, `link64.lib`, `include/liblink64.h` and `link_statemaker.exe`. All you need with it is your own
Ocarina of Time (USA) 1.0 ROM:

1. `link_statemaker.exe "Legend of Zelda, The - Ocarina of Time (USA).z64" link64-state.bin` (once). It checks the
   ROM, unpacks it in memory, boots it and saves young Link in the Lost Woods with every item.
2. Link `link64.lib` (or load `link64.dll`) in your game, include `liblink64.h`, and pass the ROM and
   `link64-state.bin` to `link64_global_init`.

No compiler, Python or Visual C++ redistributable is needed. To build it yourself instead, see Build below.

## API (include/liblink64.h)
| libsm64 | liblink64 |
|---|---|
| `sm64_global_init(rom, texture_out)` | `link64_global_init(rom, size, state_image, size, atlas_out)` (+ `link64_register_debug_print_function`) |
| `sm64_static_surfaces_load` | live callbacks `link64_set_collision(&Link64Collision{find_floor, find_ceiling, resolve_walls, find_water}, user)` |
| `sm64_mario_create(x,y,z)` | `link64_link_create(x,y,z)` / `link64_link_delete` |
| `sm64_mario_tick(id, inputs, state, geometry)` | `link64_link_tick(id, &Link64Inputs, &Link64State, &Link64GeometryBuffers)` (20 Hz, OoT's gameplay rate) |
| `sm64_set_mario_position/angle/health` | `link64_link_set_position`, `link64_link_set_angle`, `link64_link_set_health` |
| (none) | `link64_link_set_age` (0 adult, 1 young), `link64_link_set_c_item`/`get_c_item`, `link64_link_set_equipment` (sword, shield, tunic, boots) |
| (none) | `link64_link_hurt(id, damage, from_x, from_z, large)`: OoT damage + knockback away from a point |
| attack volumes (host-side hit tests) | `link64_get_attacks(id, out, max)`: sword, projectiles, explosions, other (hammer, stick, magic) as position/radius/handle/kind |
| `sm64_audio_tick` | `link64_audio_tick(queued, desired, out)` at `link64_audio_sample_rate()`; `link64_set_volume`, `link64_set_music_volume` (0 = no music, default), `link64_set_ambience` |
| texture atlas | 1024x1024 RGBA atlas + `link64_texture_count/info/atlas` for native N64-style texture pages |

Coordinates are y-up, in OoT units: young Link is about 44 tall, adult Link about 63. `Link64State` gives
position, velocity, facing, health (sixteenths of a heart), the Player action function, animation, both state
flag words, age, equipment, held item, and water/ground flags.

Buttons use the N64 layout:
- A: action (roll, climb, open, talk).
- B: sword; also puts the ocarina away.
- Z: Z-target. R: shield.
- C-left / C-down / C-right: the items set with `link64_link_set_c_item`.

The stick is camera-relative, set with `cam_look_x/z`.

### How it works
- Frames: the game's real `Graph_Update` runs once a tick. The RDP task submit is a no-op, the pad manager
  reads `Link64Inputs`, and DMA reads come straight from the unpacked ROM. Overlays are registered when the game
  loads them, so actor code (items, effects) runs from the same generated C.
- Scene: the state image is a running Lost Woods play state. Every actor that is not Link, Navi or something
  Link spawned is removed. Scene exits are neutralised. Age changes, void-outs and death restart the play state
  the way the console does.
- Collision: the five BgCheck `*Impl` functions, water box and surface lookups are replaced by the host's
  callbacks, so the game's own Player code does its usual floor/wall/ceiling handling on the host world.
- Drawing: the library remembers the part of the frame's POLY_OPA / POLY_XLU lists written for Link, his items
  and the effect pools. It then interprets them on the CPU (F3DEX2, emulated 4 KB TMEM) into world-space
  triangles plus an atlas. OoT folds the camera into the projection, so the modelview matrices are already
  model to world.
- Audio: the game's audio thread synthesis (and its RSP audio microcode, recompiled) runs on the CPU. Only
  Link's own sounds play unless `link64_set_ambience(1)`. Music and fanfares stay off unless the music volume
  is above 0.

## Build
You need Windows, Python 3, git and Visual Studio 2022 or newer with "Desktop development with C++" and
"C++ Clang tools for Windows".

1. `python tools/setup.py "path/to/Legend of Zelda, The - Ocarina of Time (USA).z64"` (once; any byte order).
   It checks the ROM (USA 1.0), unpacks it, builds N64Recomp, generates `gen/`, runs `build.bat`, and then runs
   the state maker: `build/link_statemaker.exe` boots the game with nothing drawn, waits for the title screen,
   loads a file (young Link with most items) and takes Link to the Lost Woods through the game's own scene
   change. After 200 frames there it saves `link64-state.bin`. This takes a few seconds and gives the same
   image every time.
2. `build.bat` rebuilds `build/link64.dll`, `build/link64.lib` and the tests after a change.
3. Check: `build/link64_test.exe recomp/oot.ntsc-1.0.z64 link64-state.bin 200` should print Link standing in
   the Lost Woods (`age 1`, `hp 320/320`) and end with `done`.

- Regenerating `gen/` after a change to the override list: `python tools/gen_recomp.py recomp/RecompiledFuncs gen`.
  Functions in its `OVERRIDES` list are renamed `link64_orig_<name>`, and the library supplies its own `<name>`.
- `tools/statemaker/` is the state maker: a small threaded libultra layer (`sm_runtime.c`) and the steps for
  this game (`link_statemaker.c`). `tools/ootmem.py` and `tools/give_all.py` work on a running OoT Recompiled
  and were used to make the first state image by hand.

Smoke test (run with `build` on PATH):
`build/link64_test.exe <OoT ROM> link64-state.bin 200` walks, rolls and swings. It takes these environment
variables:
- `SCRIPT="S20-40 B50 A60 D80-82"`: frame ranges for S stick forward, X stick right, A, B, Z, R, L,
  D C-left, C C-down, E C-right, U C-up.
- `ITEMAT=<frame> ITEM="0:08,1:0D"`: set C items (hex item ids). `EQUIP="0:2,1:2"`: set equipment.
- `AGEAT=<frame> AGE=0`: age change.
- `HURTAT=<frame> DMG=16 LARGE=1`: hurt.
- `COL=1`: test collision callbacks. `ATK=1`: attack volumes. `BBOX=1`: geometry bounds.
- `OBJ=out.obj`: dump the final frame's triangles. `WAV=out.wav`: dump audio. `EVERY=n`: print interval.

## Example host
The example host integration is in `src/jim/link_player.cpp`:
- **K** or **D-pad Left** turns the character wheel (Banjo → Jim → Rayman → Link). `TOOIE_LINK=1` starts as
  Link, and `TOOIE_LINK_AGE=0` starts as adult.
- **D-pad Right** switches young / adult Link.
- **Keys 1/2/3** (or **D-pad Up / Down** for C-left / C-down) step a C button to the next item Link can use at
  his age.
- One scale for both ages (2.9, `TOOIE_LINK_SCALE`). Young Link is about as tall as Jim, and adult Link stands
  about 1.4 times taller.
- Tooie collision answers his floor and wall queries.
- His sword and items defeat Tooie enemies, and Tooie hits become OoT knockback and lost hearts.
- His sounds play through SDL.
- Pushing the stick all the way while he plays the ocarina also puts it away (in OoT only B does).
- Logs: `TOOIE_LINK_LOG=1`, `TOOIE_LINK_POSLOG=1`, `TOOIE_LINK_SHOTLOG=1`. Test hooks:
  `TOOIE_LINK_TEST_ITEMS="0:08,1:0D"`, `TOOIE_LINK_TEST_HURT=<frame>` (`_EVERY=<n>`).

## Behaviour that differs from the game
- Farore's Wind works anywhere, not only in dungeons. Each cast sets a warp point and the point is cleared once
  the cast ends, so the spell never offers the warp (that needs a text box and a scene change).
- The ocarina plays notes (C buttons / A) but no song does anything, and there is no staff display.
- Arrow trails are not drawn: converted to solid triangles they read as a green laser.
- Navi is drawn as a white glowing ball. Her dark sparkles are left out.
- Level music starts muted. The Lost Woods music the state image was taken in is flushed at start.
- First-person aiming (bow, slingshot, hookshot) still draws Link's body, since the host camera is third person.

## Limits
- One Link per process (the whole OoT runtime is one 8 MB RDRAM image).
- No text boxes, so anything that talks (signs, NPCs, the Farore's Wind warp choice, songs) is not driven.
- No OoT camera: C-up first person, and items whose aim depends on OoT's camera, use the host's direction.
- The host collision exposes only floor, walls, ceiling and water height. No climbable surfaces, hookshot
  targets or ledge grabs on host geometry beyond what those queries give.
- Water: `find_water` is passed to the game, but swimming and Iron Boots on host water have not been tested
  (the example host reports no water).

## Debug environment variables
- `LINK64_DRAWLOG=1`: draw capture. `LINK64_SFXLOG=1`: every sound request.
- `LINK64_MAGICLOG=1`: magic meter and Player item state per frame. `LINK64_BOMBLOG=1`: bomb actors.
- `LINK64_NO_EFFECTS=1`: skip effect pools. `LINK64_NO_NAVI=1` / `LINK64_DRAW_NAVI=1`: Navi off / native Navi
  draw.

## Status
Tested in the harness and in the example host: young and adult movement, sword, shield, age switching,
hurt/knockback, audio, Slingshot, Bow, Boomerang, Hookshot, Bombs, Ocarina and Farore's Wind. The other items
in the list run through the same item code but were not each checked in a host. Not tested: other hosts, water,
more than one Link. ROMs other than NTSC-U 1.0 are refused at init.

## Not in this repository

This repository holds source only. No game data is included, so you need your own copy of the game:

- The ROM is not included.
- The generated C code and the 8 MB state image are not included. `tools/setup.py` makes both from your ROM.
- Builds and the test dumps (textures, sounds, screenshots) are not included.
