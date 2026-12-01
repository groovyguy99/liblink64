// liblink64 renderer. Ocarina of Time draws Link (Player_Draw through Actor_Draw) into the frame's F3DEX2
// POLY_OPA / POLY_XLU display lists. liblink64 remembers the part of those lists written for Link, his
// held/thrown items and the effect pools, then interprets it on the CPU into world-space triangles, like
// libsm64 hands out Mario's geometry. OoT folds the camera into the projection matrix, so modelview
// matrices are already model -> world. Textures go through an emulated 4 KB TMEM into one RGBA atlas.
#include "link64_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>


// ---- texture atlas ---------------------------------------------------------------------------------------
typedef struct { uint32_t hash; uint16_t x, y, w, h; uint8_t cms, cmt; } AtlasEntry;
static uint8_t* g_atlas;          // LINK64_TEXTURE_WIDTH * HEIGHT * 4
static uint8_t* g_atlas_out;      // host copy (may be NULL)
static AtlasEntry g_entries[256];
static int g_entry_count;
static int g_shelf_x, g_shelf_y, g_shelf_h;
static int g_atlas_gen;
#define WHITE_X 0
#define WHITE_Y 0

static void atlas_reset(void) {
    memset(g_atlas, 0, LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) memset(g_atlas + (y * LINK64_TEXTURE_WIDTH + x) * 4, 0xFF, 4);
    g_entry_count = 0;
    g_shelf_x = 6; g_shelf_y = 0; g_shelf_h = 4;
}

static const AtlasEntry* atlas_add(uint32_t hash, int w, int h, const uint8_t* rgba) {
    for (int i = 0; i < g_entry_count; i++)
        if (g_entries[i].hash == hash && g_entries[i].w == w && g_entries[i].h == h) return &g_entries[i];
    if (g_entry_count >= 256) return NULL;
    int pw = w + 2, ph = h + 2;  // 1px clamp border
    if (g_shelf_x + pw > LINK64_TEXTURE_WIDTH) { g_shelf_x = 0; g_shelf_y += g_shelf_h; g_shelf_h = 0; }
    if (g_shelf_y + ph > LINK64_TEXTURE_HEIGHT) return NULL;
    AtlasEntry* e = &g_entries[g_entry_count++];
    e->hash = hash; e->w = (uint16_t)w; e->h = (uint16_t)h;
    e->x = (uint16_t)(g_shelf_x + 1); e->y = (uint16_t)(g_shelf_y + 1);
    for (int y = -1; y <= h; y++) for (int x = -1; x <= w; x++) {
        int sx = x < 0 ? 0 : x >= w ? w - 1 : x, sy = y < 0 ? 0 : y >= h ? h - 1 : y;
        memcpy(g_atlas + ((e->y + y) * LINK64_TEXTURE_WIDTH + e->x + x) * 4, rgba + (sy * w + sx) * 4, 4);
    }
    g_shelf_x += pw; if (ph > g_shelf_h) g_shelf_h = ph;
    g_atlas_gen++;
    if (g_atlas_out) memcpy(g_atlas_out, g_atlas, LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4);
    return e;
}

// ---- RDP state ---------------------------------------------------------------------------------------------
typedef struct { uint8_t fmt, siz, pal, cms, cmt, masks, maskt, shifts, shiftt; uint16_t line, tmem, uls, ult, lrs, lrt; } Tile;
static uint8_t g_tmem[4096];
static Tile g_tiles[8];
static uint32_t g_timg_addr; static uint8_t g_timg_siz; static uint16_t g_timg_w;
static uint32_t g_segments[16];

static uint32_t seg_addr(uint32_t a) {
    if (a >= 0x80000000u && a < 0x80800000u) return a;
    uint32_t s = (a >> 24) & 0x0F;
    return 0x80000000u | ((g_segments[s] + (a & 0x00FFFFFF)) & 0x007FFFFF);
}
static uint8_t rb(uint32_t a) { return link64_r8(a); }

static void load_block(int tile, uint32_t lrs, uint32_t dxt) {
    Tile* t = &g_tiles[tile];
    uint32_t bytes = ((lrs + 1) << g_timg_siz) >> 1;
    if (g_timg_siz == 3) bytes = (lrs + 1) * 4;
    uint32_t dst = t->tmem * 8;
    for (uint32_t i = 0; i < bytes && dst + i < 4096; i++) {
        uint32_t word = i / 8, line = dxt ? (word * dxt) >> 11 : 0;
        uint32_t d = dst + i;
        if (line & 1) d ^= 4;  // odd lines are stored 32-bit swapped
        if (d < 4096) g_tmem[d] = rb(g_timg_addr + i);
    }
}
static void load_tile(int tile, uint32_t uls, uint32_t ult, uint32_t lrs, uint32_t lrt) {
    Tile* t = &g_tiles[tile];
    uint32_t x0 = uls >> 2, y0 = ult >> 2, x1 = lrs >> 2, y1 = lrt >> 2;
    uint32_t src_stride = (g_timg_w << g_timg_siz) >> 1, row_bytes = ((x1 - x0 + 1) << g_timg_siz) >> 1;
    for (uint32_t y = y0; y <= y1; y++)
        for (uint32_t i = 0; i < row_bytes; i++) {
            uint32_t d = t->tmem * 8 + (y - y0) * t->line * 8 + i;
            if ((y - y0) & 1) d ^= 4;
            if (d < 4096) g_tmem[d] = rb(g_timg_addr + y * src_stride + ((x0 << g_timg_siz) >> 1) + i);
        }
}
static void load_tlut(int tile, uint32_t count) {
    Tile* t = &g_tiles[tile];
    for (uint32_t i = 0; i < (count + 1) * 2; i++) {
        uint32_t d = t->tmem * 8 + i;
        if (d < 4096) g_tmem[d] = rb(g_timg_addr + i);
    }
}

static uint32_t c5to8(uint32_t v) { return (v << 3) | (v >> 2); }
static void rgba16(uint16_t c, uint8_t* o) { o[0] = c5to8(c >> 11); o[1] = c5to8((c >> 6) & 31); o[2] = c5to8((c >> 1) & 31); o[3] = (c & 1) ? 255 : 0; }

// Decode the texture a tile describes out of TMEM. Returns hash.
static uint32_t decode_tile(const Tile* t, int w, int h, uint8_t* out) {
    uint32_t hash = 2166136261u;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t rowb = t->tmem * 8 + y * t->line * 8;
        uint8_t* o = out + (y * w + x) * 4;
        uint32_t sw = (y & 1) ? 4 : 0;
        uint8_t px[4] = { 255, 255, 255, 255 };
        switch (t->siz) {
        case 0: { // 4-bit
            uint8_t b = g_tmem[((rowb + x / 2) ^ sw) & 4095];
            uint8_t v = (x & 1) ? (b & 15) : (b >> 4);
            if (t->fmt == 2) { // CI4
                uint32_t p = 0x800 + t->pal * 32 + v * 2;
                rgba16((uint16_t)((g_tmem[p & 4095] << 8) | g_tmem[(p + 1) & 4095]), px);
            } else if (t->fmt == 3) { uint8_t i = (v >> 1) * 255 / 7; px[0] = px[1] = px[2] = i; px[3] = (v & 1) ? 255 : 0; }
            else { uint8_t i = v * 17; px[0] = px[1] = px[2] = px[3] = i; }
            break; }
        case 1: { // 8-bit
            uint8_t v = g_tmem[((rowb + x) ^ sw) & 4095];
            if (t->fmt == 2) {
                uint32_t p = 0x800 + v * 2;
                rgba16((uint16_t)((g_tmem[p & 4095] << 8) | g_tmem[(p + 1) & 4095]), px);
            } else if (t->fmt == 3) { px[0] = px[1] = px[2] = (v >> 4) * 17; px[3] = (v & 15) * 17; }
            else { px[0] = px[1] = px[2] = px[3] = v; }
            break; }
        case 2: { // 16-bit
            uint32_t a = (rowb + x * 2) ^ sw;
            uint16_t v = (uint16_t)((g_tmem[a & 4095] << 8) | g_tmem[(a + 1) & 4095]);
            if (t->fmt == 3) { px[0] = px[1] = px[2] = v >> 8; px[3] = v & 255; }
            else rgba16(v, px);
            break; }
        default: { // 32-bit RGBA: RG in low TMEM half, BA in high half
            uint32_t a = (t->tmem * 8 + y * t->line * 8 / 2 + x * 2) ^ sw;
            px[0] = g_tmem[a & 2047]; px[1] = g_tmem[(a + 1) & 2047];
            px[2] = g_tmem[(a & 2047) + 2048]; px[3] = g_tmem[((a + 1) & 2047) + 2048];
            break; }
        }
        memcpy(o, px, 4);
        for (int k = 0; k < 4; k++) hash = (hash ^ px[k]) * 16777619u;
    }
    return hash;
}

// ---- RSP state (F3DEX2) ---------------------------------------------------------------------------------
typedef struct { float pos[3], nrm[3], col[4], s, t; } Vtx;
static float g_mtx_stack[16][16];
static int g_mtx_sp;
static float g_mv[16];
static Vtx g_vtx[64];
static uint32_t g_geom_mode;
static float g_tex_scale_s, g_tex_scale_t; static int g_tex_tile, g_tex_on;
static float g_prim[4], g_env[4];
static int g_comb_prim, g_comb_env, g_comb_tex = 1, g_comb_shade = 1;
static const AtlasEntry* g_cur_tex; static int g_cur_tex_valid;
static int g_cur_w, g_cur_h; static float g_cur_uls, g_cur_ult;
static int g_cur_cms, g_cur_cmt;
static uint32_t g_rdphalf1;
static Link64GeometryBuffers* g_out;
static int g_tex_dirty;
static int g_dl_cmds;
static int env_on(const char* n) { return getenv(n) != 0; }

static void mtx_read(uint32_t a, float* m) {
    for (int i = 0; i < 16; i++) {
        int16_t ip = (int16_t)link64_r16(a + i * 2);
        uint16_t fp = link64_r16(a + 32 + i * 2);
        m[i] = (float)ip + (float)fp / 65536.0f;
    }
}
static void mtx_mul(const float* a, const float* b, float* o) { // o = a * b (row vectors)
    float r[16];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
        r[i * 4 + j] = s;
    }
    memcpy(o, r, sizeof r);
}

static void update_texture(void) {
    g_cur_tex_valid = 0;
    if (!g_tex_on) return;
    Tile* t = &g_tiles[g_tex_tile];
    int w = ((t->lrs - t->uls) >> 2) + 1, h = ((t->lrt - t->ult) >> 2) + 1;
    // The RDP clamps at the tile size, then wraps at the mask: a tile larger than its mask repeats.
    int cms = t->cms, cmt = t->cmt;
    if (t->masks && (1 << t->masks) < w) { w = 1 << t->masks; cms &= ~2; }
    if (t->maskt && (1 << t->maskt) < h) { h = 1 << t->maskt; cmt &= ~2; }
    if (w <= 0 || h <= 0 || w > 256 || h > 256) return;
    static uint8_t buf[256 * 256 * 4];
    uint32_t hash = decode_tile(t, w, h, buf);
    hash ^= (uint32_t)(w * 131 + h);
    g_cur_tex = atlas_add(hash, w, h, buf);
    if (!g_cur_tex) return;
    ((AtlasEntry*)g_cur_tex)->cms = (uint8_t)cms; ((AtlasEntry*)g_cur_tex)->cmt = (uint8_t)cmt;
    g_cur_cms = cms; g_cur_cmt = cmt;
    g_cur_w = w; g_cur_h = h;
    g_cur_uls = t->uls / 4.0f; g_cur_ult = t->ult / 4.0f;
    g_cur_tex_valid = 1;
}

static void emit_tri(int a, int b, int c) {
    if (!g_out || g_out->num_triangles >= LINK64_MAX_TRIANGLES) return;
    if (a >= 64 || b >= 64 || c >= 64) return;
    const int saved_valid = g_cur_tex_valid;
    if (!g_comb_tex) g_cur_tex_valid = 0;
    int idx[3] = { a, b, c };
    int n = g_out->num_triangles;
    float u[3], v[3];
    for (int k = 0; k < 3; k++) {
        const Vtx* p = &g_vtx[idx[k]];
        u[k] = p->s * g_tex_scale_s / 32.0f - g_cur_uls;
        v[k] = p->t * g_tex_scale_t / 32.0f - g_cur_ult;
    }
    if (g_cur_tex_valid) {
        float mu = fminf(u[0], fminf(u[1], u[2])), mv = fminf(v[0], fminf(v[1], v[2]));
        float pu = (g_cur_cms & 2) ? 0 : (g_cur_cms & 1) ? 2.0f * g_cur_w : (float)g_cur_w;
        float pv = (g_cur_cmt & 2) ? 0 : (g_cur_cmt & 1) ? 2.0f * g_cur_h : (float)g_cur_h;
        float ou = pu > 0 ? floorf(mu / pu) * pu : 0, ov = pv > 0 ? floorf(mv / pv) * pv : 0;
        for (int k = 0; k < 3; k++) { u[k] -= ou; v[k] -= ov; }
    }
    if (g_out->tex_index) g_out->tex_index[n] = g_cur_tex_valid ? (int16_t)(g_cur_tex - g_entries) : -1;
    for (int k = 0; k < 3; k++) {
        const Vtx* p = &g_vtx[idx[k]];
        int o = (n * 3 + k) * 3;
        if (g_out->tex_st) { g_out->tex_st[(n * 3 + k) * 2] = g_cur_tex_valid ? u[k] : 0; g_out->tex_st[(n * 3 + k) * 2 + 1] = g_cur_tex_valid ? v[k] : 0; }
        memcpy(&g_out->position[o], p->pos, 12);
        memcpy(&g_out->normal[o], p->nrm, 12);
        float col[3];
        for (int i = 0; i < 3; i++)
            col[i] = (g_comb_shade ? p->col[i] : 1.0f) * (g_comb_prim ? g_prim[i] : 1.0f) * (g_comb_env ? g_env[i] : 1.0f);
        memcpy(&g_out->color[o], col, 12);
        if (g_out->alpha) g_out->alpha[n * 3 + k] = p->col[3] * (g_comb_prim ? g_prim[3] : 1.0f);
        int uo = (n * 3 + k) * 2;
        if (g_cur_tex_valid) {
            float uu = fminf(fmaxf(u[k], 0), (float)g_cur_w), vv = fminf(fmaxf(v[k], 0), (float)g_cur_h);
            g_out->uv[uo] = (g_cur_tex->x + uu) / LINK64_TEXTURE_WIDTH;
            g_out->uv[uo + 1] = (g_cur_tex->y + vv) / LINK64_TEXTURE_HEIGHT;
        } else {
            g_out->uv[uo] = (WHITE_X + 2.0f) / LINK64_TEXTURE_WIDTH;
            g_out->uv[uo + 1] = (WHITE_Y + 2.0f) / LINK64_TEXTURE_HEIGHT;
        }
    }
    g_out->num_triangles++;
    g_cur_tex_valid = saved_valid;
}

#define G_LIGHTING    0x00020000u
#define G_TEXTURE_GEN 0x00040000u

static void load_vertices(uint32_t addr, int v0, int n) {
    for (int i = 0; i < n && v0 + i < 64 && v0 + i >= 0; i++) {
        uint32_t a = addr + i * 16;
        float x = (int16_t)link64_r16(a), y = (int16_t)link64_r16(a + 2), z = (int16_t)link64_r16(a + 4);
        Vtx* o = &g_vtx[v0 + i];
        for (int j = 0; j < 3; j++) o->pos[j] = x * g_mv[j] + y * g_mv[4 + j] + z * g_mv[8 + j] + g_mv[12 + j];
        o->s = (int16_t)link64_r16(a + 8); o->t = (int16_t)link64_r16(a + 10);
        uint8_t r = rb(a + 12), g = rb(a + 13), b = rb(a + 14), al = rb(a + 15);
        if (g_geom_mode & G_LIGHTING) {
            float nx = (int8_t)r, ny = (int8_t)g, nz = (int8_t)b, w[3];
            for (int j = 0; j < 3; j++) w[j] = nx * g_mv[j] + ny * g_mv[4 + j] + nz * g_mv[8 + j];
            float l = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]); if (l < 1e-6f) l = 1;
            for (int j = 0; j < 3; j++) o->nrm[j] = w[j] / l;
            for (int j = 0; j < 3; j++) o->col[j] = 1.0f;
            if (g_geom_mode & G_TEXTURE_GEN) {
                o->s = (o->nrm[0] * 0.5f + 0.5f) * 32768.0f;
                o->t = (-o->nrm[1] * 0.5f + 0.5f) * 32768.0f;
            }
        } else {
            o->nrm[0] = 0; o->nrm[1] = 1; o->nrm[2] = 0;
            o->col[0] = r / 255.0f; o->col[1] = g / 255.0f; o->col[2] = b / 255.0f;
        }
        o->col[3] = al / 255.0f;
    }
}

static void tri(uint32_t w) {
    if (g_tex_dirty) { update_texture(); g_tex_dirty = 0; }
    emit_tri(((w >> 16) & 0xFF) / 2, ((w >> 8) & 0xFF) / 2, (w & 0xFF) / 2);
}

static void run_dl(uint32_t addr, int depth) {
    if (depth > 16) return;
    for (int guard = 0; guard < 40000; guard++, addr += 8) {
        if (++g_dl_cmds > 400000) return;
        uint32_t hi = link64_r32(addr), lo = link64_r32(addr + 4);
        uint8_t op = hi >> 24;
        switch (op) {
        case 0x01: { // G_VTX
            int n = (hi >> 12) & 0xFF, v0 = ((hi >> 1) & 0x7F) - n;
            load_vertices(seg_addr(lo), v0, n); break; }
        case 0x05: tri(hi); break;                    // G_TRI1
        case 0x06: tri(hi); tri(lo); break;           // G_TRI2
        case 0x07: tri(hi); tri(lo); break;           // G_QUAD
        case 0xDA: { // G_MTX: params are (flags ^ G_MTX_PUSH): bit0 nopush, bit1 load, bit2 projection
            uint8_t p = hi & 0xFF;
            if (p & 4) break;  // projection (OoT folds the view into it): ignored, modelviews are model->world
            float m[16]; mtx_read(seg_addr(lo), m);
            if (!(p & 1) && g_mtx_sp < 15) memcpy(g_mtx_stack[g_mtx_sp++], g_mv, sizeof g_mv);
            if (p & 2) memcpy(g_mv, m, sizeof m); else mtx_mul(m, g_mv, g_mv);
            break; }
        case 0xD8: { int k = lo / 64; if (k < 1) k = 1; while (k-- > 0 && g_mtx_sp > 0) memcpy(g_mv, g_mtx_stack[--g_mtx_sp], sizeof g_mv); break; }
        case 0xDE: { // G_DL
            uint32_t target = seg_addr(lo);
            if (((hi >> 16) & 0xFF) == 1) { addr = target - 8; break; }   // branch
            run_dl(target, depth + 1);
            break; }
        case 0xE1: g_rdphalf1 = lo; break;
        case 0x04: // G_BRANCH_Z: the near (detailed) model
            if (g_rdphalf1) { addr = seg_addr(g_rdphalf1) - 8; }
            break;
        case 0xDF: return; // G_ENDDL
        case 0xDB: // G_MOVEWORD
            if (((hi >> 16) & 0xFF) == 6) g_segments[((hi & 0xFFFF) / 4) & 15] = lo & 0x00FFFFFF;
            break;
        case 0xD7: // G_TEXTURE
            g_tex_scale_s = (lo >> 16) / 65536.0f; g_tex_scale_t = (lo & 0xFFFF) / 65536.0f;
            g_tex_tile = (hi >> 8) & 7; g_tex_on = (hi >> 1) & 0x7F; g_tex_dirty = 1; break;
        case 0xD9: g_geom_mode = (g_geom_mode & (hi & 0x00FFFFFF)) | lo; break; // G_GEOMETRYMODE
        case 0xFA: for (int i = 0; i < 4; i++) g_prim[i] = ((lo >> (24 - 8 * i)) & 0xFF) / 255.0f; break;
        case 0xFB: for (int i = 0; i < 4; i++) g_env[i] = ((lo >> (24 - 8 * i)) & 0xFF) / 255.0f; break;
        case 0xFC: { // G_SETCOMBINE (cycle 0 colour): a b c d. 1 TEXEL0 2 TEXEL1 3 PRIM 4 SHADE 5 ENV
            uint32_t a0 = (hi >> 20) & 15, c0 = (hi >> 15) & 31, b0 = (lo >> 28) & 15, d0 = (lo >> 15) & 7;
            // the 2-cycle second stage often carries the shade/prim multiply: look at cycle 1 too
            uint32_t a1 = (hi >> 5) & 15, c1 = hi & 31, b1 = (lo >> 24) & 15, d1 = (lo >> 6) & 7;
            #define USES(x) (a0 == (x) || b0 == (x) || c0 == (x) || d0 == (x) || a1 == (x) || b1 == (x) || c1 == (x) || d1 == (x))
            g_comb_prim = USES(3);
            g_comb_env = USES(5);
            g_comb_shade = USES(4);
            g_comb_tex = (a0 == 1 || a0 == 2 || b0 == 1 || b0 == 2 || c0 == 1 || c0 == 2 || c0 == 8 || c0 == 9 || d0 == 1 || d0 == 2);
            #undef USES
            break; }
        case 0xFD: g_timg_addr = seg_addr(lo); g_timg_siz = (hi >> 19) & 3; g_timg_w = (hi & 0xFFF) + 1; break;
        case 0xF5: { Tile* t = &g_tiles[(lo >> 24) & 7];
            t->fmt = (hi >> 21) & 7; t->siz = (hi >> 19) & 3; t->line = (hi >> 9) & 0x1FF; t->tmem = hi & 0x1FF;
            t->pal = (lo >> 20) & 15; t->cmt = (lo >> 18) & 3; t->maskt = (lo >> 14) & 15; t->shiftt = (lo >> 10) & 15;
            t->cms = (lo >> 8) & 3; t->masks = (lo >> 4) & 15; t->shifts = lo & 15; g_tex_dirty = 1; break; }
        case 0xF2: { Tile* t = &g_tiles[(lo >> 24) & 7];
            t->uls = (hi >> 12) & 0xFFF; t->ult = hi & 0xFFF; t->lrs = (lo >> 12) & 0xFFF; t->lrt = lo & 0xFFF; g_tex_dirty = 1; break; }
        case 0xF3: load_block((lo >> 24) & 7, (lo >> 12) & 0xFFF, lo & 0xFFF); g_tex_dirty = 1; break;
        case 0xF4: load_tile((lo >> 24) & 7, (hi >> 12) & 0xFFF, hi & 0xFFF, (lo >> 12) & 0xFFF, lo & 0xFFF); g_tex_dirty = 1; break;
        case 0xF0: load_tlut((lo >> 24) & 7, (lo >> 14) & 0x3FF); g_tex_dirty = 1; break;
        default: break;
        }
    }
}

// ---- capture -----------------------------------------------------------------------------------------------
// Actor_Draw / Effect_DrawAll / EffectSs_DrawAll are wrapped: for Link (and the things he throws, shoots or
// holds) the part of POLY_OPA / POLY_XLU they wrote is remembered. After the frame those ranges are
// interpreted with the segment table the game had at that point.
#define OOT_GFX_CTX   0x8011F290u
#define OOT_SEGMENTS  0x80120C38u
#define GFX_OPA_P     (OOT_GFX_CTX + 0x2B8 + 8)
#define GFX_XLU_P     (OOT_GFX_CTX + 0x2C8 + 8)
typedef struct { uint32_t start, end; uint32_t seg[16]; int effect; } Range;
#define MAX_RANGES 64
static Range g_ranges[MAX_RANGES]; static int g_nranges;
static int g_capture_effects = 1;

static void range_add(uint32_t s, uint32_t e) {
    if (e <= s || g_nranges >= MAX_RANGES) return;
    Range* r = &g_ranges[g_nranges++];
    r->start = s; r->end = e; r->effect = 0;
    for (int i = 0; i < 16; i++) r->seg[i] = link64_r32(OOT_SEGMENTS + 4 * i);
}

int link64_is_links_actor(uint32_t actor);   // link64_actors.c
static uint32_t g_navi;   // Navi's actor when she was drawn this frame (she is replaced by a white ball)

void link64_render_begin_frame(void) { g_nranges = 0; g_navi = 0; }

void link64_orig_Actor_Draw(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Actor_Draw(uint8_t* rdram, recomp_context* ctx) {
    uint32_t actor = (uint32_t)ctx->r5;
    int mine = link64_is_links_actor(actor);
    uint32_t o0 = link64_r32(GFX_OPA_P), x0 = link64_r32(GFX_XLU_P);
    // the host draws its own shadow: hide OoT's blob/feet shadow while Link's actors draw
    uint32_t shadow = mine ? link64_r32(actor + 0xC0) : 0;
    if (mine) link64_w32(actor + 0xC0, 0);
    // Aiming the bow, slingshot or hookshot puts OoT in first person (Player.unk_6AD, retail 0x69D), and
    // Player_Draw then hides everything but the arms. The host camera stays behind Link, so draw him whole.
    const int is_player = mine && actor == link64_player();
    const uint8_t fp = is_player ? link64_r8(actor + 0x69D) : 0;
    if (fp) link64_w8(actor + 0x69D, 0);
    link64_orig_Actor_Draw(rdram, ctx);
    if (fp) link64_w8(actor + 0x69D, fp);
    if (!mine) return;
    link64_w32(actor + 0xC0, shadow);
    // Navi stays alive (Z-targeting, C-up hints) but her additive glow sprite is not part of the
    // character's mesh; LINK64_DRAW_NAVI=1 keeps it.
    if (link64_r16(actor) == 0x0018 && !env_on("LINK64_DRAW_NAVI")) { g_navi = actor; return; }
    if (env_on("LINK64_DRAWLOG")) link64_log("actor %08X id %04X cat %d", actor, link64_r16(actor), link64_r8(actor + 2));
    range_add(o0, link64_r32(GFX_OPA_P));
    range_add(x0, link64_r32(GFX_XLU_P));
}
void link64_orig_Effect_DrawAll(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void Effect_DrawAll(uint8_t* rdram, recomp_context* ctx) {
    uint32_t o0 = link64_r32(GFX_OPA_P), x0 = link64_r32(GFX_XLU_P);
    link64_orig_Effect_DrawAll(rdram, ctx);
    if (!g_capture_effects) return;
    int n0 = g_nranges;
    range_add(o0, link64_r32(GFX_OPA_P));
    range_add(x0, link64_r32(GFX_XLU_P));
    for (int i = n0; i < g_nranges; i++) g_ranges[i].effect = 1;
}
// Arrows leave an EffectBlure trail drawn in "simple with alt colours" mode (drawMode 1, EffectBlure +0x1A1).
// OoT blends it out to nothing; as host triangles it became a solid green beam, so it is not drawn.
// Sword swings use the smooth mode (2) and keep their trail.
void link64_orig_EffectBlure_Draw(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void EffectBlure_Draw(uint8_t* rdram, recomp_context* ctx) {
    if (link64_r8((uint32_t)ctx->r4 + 0x1A1) == 1) return;
    link64_orig_EffectBlure_Draw(rdram, ctx);
}
// Navi trails KiraKira sparkles (EffectSs type 1). They are additive glows; as host triangles they turned into
// dark specks, so they are skipped. sEffectSsInfo.table is at 0x800E7B40, 0x60 bytes per effect, type at +0x5F.
void link64_orig_EffectSs_Draw(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void EffectSs_Draw(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t fx = link64_r32(0x800E7B40u) + (uint32_t)ctx->r5 * 0x60;
    if (link64_r8(fx + 0x5F) == 1 && !env_on("LINK64_DRAW_NAVI")) return;
    link64_orig_EffectSs_Draw(rdram, ctx);
}
void link64_orig_EffectSs_DrawAll(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void EffectSs_DrawAll(uint8_t* rdram, recomp_context* ctx) {
    uint32_t o0 = link64_r32(GFX_OPA_P), x0 = link64_r32(GFX_XLU_P);
    link64_orig_EffectSs_DrawAll(rdram, ctx);
    if (!g_capture_effects) return;
    int n0 = g_nranges;
    range_add(o0, link64_r32(GFX_OPA_P));
    range_add(x0, link64_r32(GFX_XLU_P));
    for (int i = n0; i < g_nranges; i++) g_ranges[i].effect = 1;
}

void link64_render_init(uint8_t* texture_out) {
    if (!g_atlas) g_atlas = (uint8_t*)malloc(LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4);
    g_atlas_out = texture_out;
    atlas_reset();
    if (g_atlas_out) memcpy(g_atlas_out, g_atlas, LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4);
    g_capture_effects = !env_on("LINK64_NO_EFFECTS");
}

// Effects are drawn for the whole scene at once; keep only the ones around Link (sword sparks, dust, bomb
// smoke), not Navi's sparkles or leftovers somewhere else in the scene.
static void drop_far_effects(Link64GeometryBuffers* out, int from) {
    const uint32_t pl = link64_player();
    if (!pl) return;
    const float px = link64_rf(pl + 0x24), py = link64_rf(pl + 0x28), pz = link64_rf(pl + 0x2C);
    int w = from;
    for (int t = from; t < out->num_triangles; t++) {
        const float* v = out->position + t * 9;
        const float cx = (v[0] + v[3] + v[6]) / 3 - px, cy = (v[1] + v[4] + v[7]) / 3 - py, cz = (v[2] + v[5] + v[8]) / 3 - pz;
        if (cx * cx + cy * cy + cz * cz > 400.f * 400.f) continue;
        if (w != t) {
            memcpy(out->position + w * 9, out->position + t * 9, 9 * sizeof(float));
            if (out->normal) memcpy(out->normal + w * 9, out->normal + t * 9, 9 * sizeof(float));
            if (out->color) memcpy(out->color + w * 9, out->color + t * 9, 9 * sizeof(float));
            if (out->uv) memcpy(out->uv + w * 6, out->uv + t * 6, 6 * sizeof(float));
            if (out->tex_st) memcpy(out->tex_st + w * 6, out->tex_st + t * 6, 6 * sizeof(float));
            if (out->alpha) memcpy(out->alpha + w * 3, out->alpha + t * 3, 3 * sizeof(float));
            if (out->tex_index) out->tex_index[w] = out->tex_index[t];
        }
        w++;
    }
    out->num_triangles = (uint16_t)w;
}

// Navi as the white ball of light she is in OoT: OoT draws her as an additive glow sprite the host cannot
// blend, so a small white sphere (gently pulsing, like her glow) goes in her place.
static void emit_navi(Link64GeometryBuffers* out) {
    static float ico[12][3]; static const int faces[20][3] = {
        {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},{1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
        {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},{4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}};
    static int init; static uint32_t tick;
    if (!init) {
        const float t = 1.618034f, k = 1.0f / sqrtf(1 + t * t);
        const float v[12][3] = {{-1,t,0},{1,t,0},{-1,-t,0},{1,-t,0},{0,-1,t},{0,1,t},{0,-1,-t},{0,1,-t},{t,0,-1},{t,0,1},{-t,0,-1},{-t,0,1}};
        for (int i = 0; i < 12; i++) for (int j = 0; j < 3; j++) ico[i][j] = v[i][j] * k;
        init = 1;
    }
    if (!g_navi || env_on("LINK64_NO_NAVI")) return;
    const float c[3] = { link64_rf(g_navi + 0x24), link64_rf(g_navi + 0x28), link64_rf(g_navi + 0x2C) };
    const float r = 3.2f * (1.0f + 0.08f * sinf((float)(tick++) * 0.35f));
    for (int f = 0; f < 20 && out->num_triangles < LINK64_MAX_TRIANGLES; f++) {
        // each face split into 4 so the ball is round enough up close
        float m[6][3];
        for (int e = 0; e < 3; e++) for (int j = 0; j < 3; j++) {
            m[e][j] = ico[faces[f][e]][j];
            m[3 + e][j] = ico[faces[f][e]][j] + ico[faces[f][(e + 1) % 3]][j];
        }
        for (int e = 3; e < 6; e++) { float l = sqrtf(m[e][0]*m[e][0] + m[e][1]*m[e][1] + m[e][2]*m[e][2]); for (int j = 0; j < 3; j++) m[e][j] /= l; }
        const int sub[4][3] = {{0,3,5},{3,1,4},{5,4,2},{3,4,5}};
        for (int q = 0; q < 4 && out->num_triangles < LINK64_MAX_TRIANGLES; q++) {
            const int n = out->num_triangles++;
            if (out->tex_index) out->tex_index[n] = -1;
            for (int k = 0; k < 3; k++) {
                const float* d = m[sub[q][k] < 3 ? sub[q][k] : sub[q][k]];
                const int o = (n * 3 + k) * 3;
                for (int j = 0; j < 3; j++) { out->position[o + j] = c[j] + d[j] * r; out->normal[o + j] = d[j]; out->color[o + j] = 1.0f; }
                if (out->alpha) out->alpha[n * 3 + k] = 1.0f;
                if (out->tex_st) { out->tex_st[(n * 3 + k) * 2] = 0; out->tex_st[(n * 3 + k) * 2 + 1] = 0; }
                out->uv[(n * 3 + k) * 2] = (WHITE_X + 2.0f) / LINK64_TEXTURE_WIDTH;
                out->uv[(n * 3 + k) * 2 + 1] = (WHITE_Y + 2.0f) / LINK64_TEXTURE_HEIGHT;
            }
        }
    }
}

int link64_render_link(Link64GeometryBuffers* out) {
    out->num_triangles = 0;
    g_out = out;
    g_dl_cmds = 0;
    for (int r = 0; r < g_nranges; r++) {
        Range* rg = &g_ranges[r];
        uint32_t len = rg->end - rg->start;
        if (len > 0x40000 || (rg->start & 7)) continue;
        // terminate the range so the walker stops there
        uint32_t save_hi = link64_r32(rg->end), save_lo = link64_r32(rg->end + 4);
        link64_w32(rg->end, 0xDF000000u); link64_w32(rg->end + 4, 0);
        memcpy(g_segments, rg->seg, sizeof g_segments);
        memset(g_mv, 0, sizeof g_mv); g_mv[0] = g_mv[5] = g_mv[10] = g_mv[15] = 1;
        g_mtx_sp = 0; g_geom_mode = G_LIGHTING;
        g_tex_on = 0; g_tex_dirty = 1; g_comb_prim = 0; g_comb_env = 0; g_comb_tex = 1; g_comb_shade = 1;
        g_rdphalf1 = 0;
        for (int i = 0; i < 4; i++) g_prim[i] = g_env[i] = 1;
        int before = out->num_triangles;
        run_dl(rg->start, 0);
        link64_w32(rg->end, save_hi); link64_w32(rg->end + 4, save_lo);
        if (rg->effect) drop_far_effects(out, before);
        if (env_on("LINK64_DRAWLOG")) link64_log("range %d %08X-%08X: %d tris", r, rg->start, rg->end, out->num_triangles - before);
    }
    emit_navi(out);
    g_out = NULL;
    return out->num_triangles;
}

LINK64_API const uint8_t* link64_texture_atlas(int* generation) {
    if (generation) *generation = g_atlas_gen;
    return g_atlas;
}
LINK64_API int link64_texture_count(void) { return g_entry_count; }
LINK64_API int link64_texture_info(int index, Link64TextureInfo* info) {
    if (index < 0 || index >= g_entry_count || !info) return 0;
    const AtlasEntry* e = &g_entries[index];
    info->atlas_x = e->x; info->atlas_y = e->y; info->width = e->w; info->height = e->h;
    info->wrap_s = e->cms; info->wrap_t = e->cmt; info->hash = e->hash;
    return 1;
}
