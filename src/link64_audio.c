// liblink64 audio: runs Ocarina of Time's own sound engine (the audio thread's synthesis, AudioThread_Update,
// then the audio microcode aspMain recompiled by RSPRecomp) and hands out interleaved stereo s16 PCM, the way
// libsm64's sm64_audio_tick does. Link's sounds (voice, footsteps, sword, items) are started by the game code.
//
// On the console the audio manager thread runs AudioThread_Update once per retrace: it hands the AI the buffer
// synthesized two frames before (osAiSetNextBuffer), synthesizes the next one and returns an RSP audio task.
// liblink64 is single threaded, so that step runs here and the task's microcode runs at once.
//
// What belongs to the character: sound effects whose position is one of Link's actors (Link, Navi, his
// arrows, bombs, boomerang, hookshot...). Level music, fanfares and nature ambience (sequence players 0, 1 and
// 3) are kept silent unless the host asks for them with link64_set_music_volume.
#include "link64_internal.h"
#include <stdlib.h>
#include <string.h>

int link64_rsp_run_audio(uint8_t* rdram, const uint32_t* task);
void link64_rsp_init(void);

#define FN_AUDIO_THREAD_UPDATE 0x800BA5A0u
#define FN_QUEUE_SEQ_CMD       0x800CAA70u

static float g_volume = 1.0f;
static int g_music_on = 0;
static uint32_t g_ai_buf, g_ai_len;
static uint32_t g_queued_bytes;
static int g_ticks_without_audio;
uint32_t g_link64_ai_freq = 32000;

// ---- libultra hooks (called from link64_runtime.c) -------------------------------------------------------
void link64_audio_sp_task(uint32_t task_addr) {
    uint32_t t[16];
    for (int i = 0; i < 16; i++) t[i] = link64_r32(task_addr + i * 4);
    if (t[0] != 2) return;                       // M_AUDTASK only
    t[4] |= 0x80000000u;                         // ucode text
    t[6] |= 0x80000000u;                         // ucode data
    t[12] &= 0x1FFFFFFFu;                        // command list (physical)
    link64_rsp_run_audio(g_link64.rdram, t);
}
void link64_audio_ai_buffer(uint32_t addr, uint32_t len) { g_ai_buf = addr | 0x80000000u; g_ai_len = len; }
uint32_t link64_audio_ai_length(void) { return g_queued_bytes; }

// ---- sequences: music / fanfares / nature ambience ------------------------------------------------------
// SEQCMD word: op << 28 | seqPlayer << 24 | ... ; op 0 play, 1 stop, 2 queue.
void link64_orig_Audio_QueueSeqCmd(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Audio_QueueSeqCmd(uint8_t* rdram, recomp_context* ctx) {
    uint32_t cmd = (uint32_t)ctx->r4, op = cmd >> 28, player = (cmd >> 24) & 0xF;
    if (getenv("LINK64_SFXLOG")) link64_log("seqcmd %08X%s", cmd, (!g_music_on && (op == 0 || op == 2) && player != 2) ? " (blocked)" : "");
    if (!g_music_on && (op == 0 || op == 2) && player != 2) return;   // player 2 carries sound effects
    link64_orig_Audio_QueueSeqCmd(rdram, ctx);
}
static void stop_music(void) {
    for (uint32_t p = 0; p < 4; p++) if (p != 2) link64_call_args(FN_QUEUE_SEQ_CMD, (1u << 28) | (p << 24), 0, 0, 0);
}
LINK64_API void link64_set_music_volume(float v) {
    int on = v > 0.001f;
    if (on == g_music_on) return;
    g_music_on = on;
    if (!on && g_link64.alive) stop_music();
}

// ---- sound effects: only Link's -------------------------------------------------------------------------
// Audio_PlaySfxGeneral(sfxId, Vec3f* pos, token, freqScale*, vol*, reverbAdd*). Actor sounds pass
// &actor->projectedPos (actor + 0xE4); system sounds pass gSfxDefaultPos.
int link64_is_links_actor(uint32_t actor);
int g_link64_all_sounds = 0;
static int pos_is_links(uint32_t pos) {
    uint32_t play = OOT_PLAY;
    for (int cat = 0; cat < 12; cat++) {
        uint32_t a = link64_r32(play + 0x1C24 + 0x0C + cat * 8 + 4);
        for (int guard = 0; a && guard < 200; guard++) {
            if (pos >= a && pos < a + 0x200 && link64_is_links_actor(a)) return 1;
            a = link64_r32(a + 0x124);
        }
    }
    uint32_t pl = link64_player();
    return pl && pos >= pl && pos < pl + 0xA94;   // Player's body parts / sword positions
}
void link64_orig_Audio_PlaySfxGeneral(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Audio_PlaySfxGeneral(uint8_t* rdram, recomp_context* ctx) {
    if (!g_link64_all_sounds && !pos_is_links((uint32_t)ctx->r5)) return;
    if (getenv("LINK64_SFXLOG")) link64_log("sfx %04X", (unsigned)(ctx->r4 & 0xFFFF));
    link64_orig_Audio_PlaySfxGeneral(rdram, ctx);
}
LINK64_API void link64_set_ambience(int on) { g_link64_all_sounds = on != 0; }

// ---- frames ----------------------------------------------------------------------------------------------
// The state image was saved with the Lost Woods music playing. A queued stop only reaches the sequence players
// after the game's Audio_Update and the audio thread's next update, so without this flush the host heard the
// first moments of the song every time Link was picked. Audio made here is thrown away.
#define FN_AUDIO_UPDATE 0x800C3DC8u
static uint32_t run_frame(void);
static void flush_music(void) {
    stop_music();
    for (int i = 0; i < 48; i++) { link64_call(FN_AUDIO_UPDATE); g_queued_bytes = 0; run_frame(); }
    g_ai_len = 0;
}
void link64_audio_init(void) {
    link64_rsp_init();
    g_ticks_without_audio = 0;
    if (!g_music_on) flush_music();
}

static uint32_t run_frame(void) {
    g_ai_len = 0;
    link64_call(FN_AUDIO_THREAD_UPDATE);
    uint32_t task = (uint32_t)g_link64.ctx.r2;
    if (task >= 0x80000000u && task < 0x80800000u) link64_audio_sp_task(task);
    return g_ai_len / 4;
}

// The audio thread empties the game's command queues; when the host never asks for audio, liblink64 runs the
// synthesis itself (output dropped) so they cannot overflow.
void link64_audio_after_game_tick(void) {
    if (++g_ticks_without_audio > 2) { g_queued_bytes = 0; run_frame(); }
}

LINK64_API uint32_t link64_audio_tick(uint32_t num_queued_samples, uint32_t num_desired_samples, int16_t* out) {
    (void)num_desired_samples;
    if (!g_link64.alive || !out) return 0;
    g_ticks_without_audio = 0;
    g_queued_bytes = num_queued_samples * 4;
    uint32_t n = run_frame();
    if (n > 4096) n = 4096;
    for (uint32_t i = 0; i < n * 2; i++) {
        float v = (int16_t)link64_r16(g_ai_buf + i * 2) * g_volume;
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return n;
}
LINK64_API void link64_set_volume(float v) { g_volume = v < 0 ? 0 : v > 4 ? 4 : v; }
LINK64_API uint32_t link64_audio_sample_rate(void) { return g_link64_ai_freq; }
