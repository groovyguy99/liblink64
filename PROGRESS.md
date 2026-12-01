# liblink64 progress notes

Goal: a libsm64-style library of Link from Ocarina of Time (NTSC-U 1.0), built from an N64Recomp of the real ROM
plus a game-state image (same approach as librayman64), then tested in Music\TestReTooie at Jim's size and added
to the character wheel (Banjo / Jim / Rayman / Link).

## Inputs
- ROM: Documents\Legend of Zelda, The - Ocarina of Time (USA).z64 (md5 5bd1fe107bf8106b2ab6650abecd54d6)
- recomp/oot.ntsc-1.0.rom_uncompressed.z64 (tools/decompress_rom.py; vrom == rom)
- recomp/RecompiledFuncs (13343 funcs, 472 sections, recomp_overlays.inl), src/rsp/aspMain.cpp
- Decomp Music\oot-decomp; OoT Recompiled release Music\OoTRecompiled-0.6.2\OoT-Recompiled-0.6.2-share
- tools/ootmem.py (live RDRAM of OoTRecompiled.exe: status/peek/pokew/pokeb/dump/load), tools/give_all.py
- tests/child_lw.bin: 8 MB state image (child Link)

## Key addresses (NTSC 1.0)
gSaveContext 0x8011A5D0, gActorOverlayTable 0x800E8530 (0x20 each), gGameStateOverlayTable 0x800F1340,
gKaleidoMgrOverlayTable 0x800FE480, gEffectSsOverlayTable 0x800E7C40, Overlay_Load 0x800CCBB8,
DmaMgr_RequestSync 0x80000DF0 / Async 0x80000D28, Graph_Update 0x800A1688, Graph_TaskSet00 0x800A1354,
PadMgr_RequestPadData 0x800A279C, Camera_GetInputDirYaw 0x80049708, Audio_Update 0x800C3DC8,
Play_Main 0x8009CAC8, Play_Draw 0x8009C0A8, Play_Update 0x8009AF1C, PlayState 0x801C84A0 (gfxCtx 0x8011F290),
Link actor = rw(play+0x1C24+0x20).

## Design
- Overlays: section_addresses[] = loaded base; loaded overlays found at init from the overlay tables and
  registered on Overlay_Load; get_function looks up static sections then loaded overlays.
- Frame: Graph_Update with TaskSet00 no-op, PadMgr override; DMA from the decompressed ROM.
- Collision: BgCheck *Impl overrides -> host callbacks. Camera_GetInputDirYaw -> host yaw.
- Draw: capture Link's DL (Actor_Draw of player) and convert to triangles like librayman64.

## 2026-11-27 bring-up log
- First build OK (build.bat → build/link64.dll, link64_test.exe). aspMain entry renamed aspMain_run.
- ROM check: header game code at 0x3C is "ZLE" (0x3B is media 'C', not 'N'). ROM unpack: 1510 files, 55 MB.
- link64_test on tests/child_lw.bin (Lost Woods, scene 91): real Graph_Update frames run; stick walks Link
  (+z 8.25/frame), action funcs change (idle 803975EC → run 80398BC0/8039C718); walking ~300 units forward
  reaches the Lost Woods exit (stateFlags1 0x20000001) and the play state stops running — native behaviour.
  The host build must neutralise scene exits (play->transitionTrigger / Player exit handling).
- RETAIL OFFSETS: decomp player.h is for DEBUG_FEATURES (Actor has dbgPad[0x10] at 0x13C). In retail every
  Player field after the Actor is 0x10 lower: tunic 0x13C, sword 0x13D, shield 0x13E, boots 0x13F,
  heldItemAction 0x141, skelAnime 0x1A4 (anim +8), actionFunc 0x664, stateFlags1 0x66C, stateFlags2 0x670,
  invincibilityTimer 0xA68. Check every other decomp struct for DEBUG_FEATURES ifdefs before using offsets.
- Next: collision callbacks (BgCheck Impl overrides), exits off, render capture, audio, attacks, age switch.

## 2026-11-28 .. 2026-11-30 (summary; see README.md for the current state)
- Collision callbacks, scene exits off, render capture + atlas, audio (game synthesis + recompiled RSP audio
  microcode), attacks, age switch, C items and equipment, hurt/knockback: all in and used by the Tooie host.
- Host scale is 2.9 for both ages, so adult Link stands about 1.4 times taller than young Link, as in OoT.
- Link vanished while aiming the bow/slingshot/hookshot: Player+0x69D (first-person flag) is now cleared while
  Actor_Draw runs for him (link64_render.c).
- Bow "green laser": arrow trails (EffectBlure drawMode 1) are skipped by the EffectBlure_Draw override.
- Navi drawn as a white glowing ball, and her dark sparkles filtered (EffectSs_Draw override).
- Lost Woods music snippet on start: flush_music() in link64_audio.c runs Audio_Update 48 frames at init.
- Ocarina "stuck pose": OoT only leaves the ocarina on B (C buttons play notes). Harness shows B exits. The
  Tooie host also maps a full stick push to B while stateFlags2 bit 27 is set.
- Farore's Wind did nothing: Lost Woods sets interfaceCtx.restrictions.farores (play+0x104F0+0x26B), which
  disables the C button (buttonStatus 0xFF). link64_tick.c clears the restriction each frame and clears
  respawn[TOP].data (save+0x13B3) after each cast, so every cast is a "set point" cast and never asks to warp.
  Harness: two casts in a row, magic 96 -> 84 each, no scene change. Tooie jimtests/l9.txt: same.
