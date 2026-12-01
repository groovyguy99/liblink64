// liblink64 host collision.
//
// Every collision question Ocarina of Time asks goes through five BgCheck "Impl" functions (raycast down,
// wall push-out, ceiling, line test, sphere test). When the host has set collision callbacks these are
// answered by the host instead of the scene: the answer is written as a real CollisionPoly (normal, plane
// distance, three vertices) in a CollisionHeader liblink64 owns, which replaces the scene's static header.
// Everything downstream (slopes, wall yaw, ledge grabs, surface sounds, water) then runs the game's own code.
//
// Water: each frame the host's water height at Link is published as a single water box around him, so
// swimming, diving, wading and the Iron Boots run natively.
//
// Without callbacks (standalone tests) the scene's own collision is used.
#include "link64_internal.h"
#include <math.h>
#include <string.h>

#define A0 ((uint32_t)ctx->r4)
#define A1 ((uint32_t)ctx->r5)
#define A2 ((uint32_t)ctx->r6)
#define A3 ((uint32_t)ctx->r7)
#define STACK_ARG(n) ((uint32_t)MEM_W(0x10 + 4 * (n), ctx->r29))
#define RET(v) (ctx->r2 = (gpr)(int32_t)(v))

#define COLCTX        (OOT_PLAY + 0x7C0)
#define BGCHECK_SCENE 50
#define Y_MIN         (-32000.0f)

#define COL_BASE   0x80880000u
#define COL_HDR    (COL_BASE + 0x000)
#define COL_SURF   (COL_BASE + 0x040)   // 8 surface types (8 bytes each)
#define COL_WATER  (COL_BASE + 0x080)   // 1 water box (0x10)
#define COL_POLY   (COL_BASE + 0x100)   // NPOLY polys (0x10 each)
#define NPOLY      64
#define COL_VTX    (COL_POLY + NPOLY * 0x10)   // 3 vertices per poly (Vec3s)

static uint32_t g_orig_header;
static int g_installed;
static int g_next_poly;
uint32_t g_link64_col_calls;

static int active(void) { return g_link64.col != 0 && g_installed; }
static float rfv(uint32_t a, int i) { return link64_rf(a + 4 * i); }
static void wfv(uint32_t a, int i, float v) { link64_wf(a + 4 * i, v); }
static int16_t s16c(float v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lroundf(v)); }

static void install(void) {
    if (g_installed || !g_link64.col) return;
    g_orig_header = link64_r32(COLCTX);
    // keep the scene's camera data so camera code that reads bgCamList still finds something valid
    uint32_t cams = g_orig_header ? link64_r32(g_orig_header + 0x20) : 0;
    for (uint32_t a = COL_BASE; a < COL_VTX + NPOLY * 3 * 6 + 8; a += 4) link64_w32(a, 0);
    link64_w16(COL_HDR + 0x00, (uint16_t)-32000); link64_w16(COL_HDR + 0x02, (uint16_t)-32000); link64_w16(COL_HDR + 0x04, (uint16_t)-32000);
    link64_w16(COL_HDR + 0x06, 32000); link64_w16(COL_HDR + 0x08, 32000); link64_w16(COL_HDR + 0x0A, 32000);
    link64_w16(COL_HDR + 0x0C, NPOLY * 3);
    link64_w32(COL_HDR + 0x10, COL_VTX);
    link64_w16(COL_HDR + 0x14, NPOLY);
    link64_w32(COL_HDR + 0x18, COL_POLY);
    link64_w32(COL_HDR + 0x1C, COL_SURF);
    link64_w32(COL_HDR + 0x20, cams);
    link64_w16(COL_HDR + 0x24, 0);
    link64_w32(COL_HDR + 0x28, COL_WATER);
    link64_w32(COLCTX, COL_HDR);
    // bounding box: everything is "inside" the scene
    for (int i = 0; i < 3; i++) { wfv(COLCTX + 0x04, i, -32000.0f); wfv(COLCTX + 0x10, i, 32000.0f); }
    g_installed = 1;
}
void link64_collision_init(void) { g_installed = 0; g_next_poly = 0; }

// A poly through point p with unit normal n (a small triangle centred on p, wound counter-clockwise around n).
static uint32_t make_poly(const float p[3], const float n_in[3], int surface) {
    float n[3] = { n_in[0], n_in[1], n_in[2] };
    float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-4f) { n[0] = 0; n[1] = 1; n[2] = 0; len = 1; }
    for (int i = 0; i < 3; i++) n[i] /= len;
    int slot = g_next_poly; g_next_poly = (g_next_poly + 1) % NPOLY;
    uint32_t poly = COL_POLY + slot * 0x10;
    // tangents
    float up[3] = { 0, 1, 0 };
    if (fabsf(n[1]) > 0.9f) { up[0] = 1; up[1] = 0; }
    float t1[3] = { up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0] };
    float l1 = sqrtf(t1[0] * t1[0] + t1[1] * t1[1] + t1[2] * t1[2]);
    for (int i = 0; i < 3; i++) t1[i] /= l1;
    float t2[3] = { n[1] * t1[2] - n[2] * t1[1], n[2] * t1[0] - n[0] * t1[2], n[0] * t1[1] - n[1] * t1[0] };
    const float R = 40.0f;
    float v[3][3];
    for (int k = 0; k < 3; k++) {
        float a = k * (2.0f * 3.14159265f / 3.0f);
        float c = cosf(a) * R, s = sinf(a) * R;
        for (int i = 0; i < 3; i++) v[k][i] = p[i] + t1[i] * c + t2[i] * s;
    }
    uint16_t vi = (uint16_t)(slot * 3);
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 3; i++) link64_w16(COL_VTX + (vi + k) * 6 + i * 2, (uint16_t)s16c(v[k][i]));
    link64_w16(poly + 0x0, (uint16_t)(surface & 7));
    link64_w16(poly + 0x2, vi);
    link64_w16(poly + 0x4, (uint16_t)(vi + 1));
    link64_w16(poly + 0x6, (uint16_t)(vi + 2));
    for (int i = 0; i < 3; i++) link64_w16(poly + 0x8 + i * 2, (uint16_t)s16c(n[i] * 32767.0f));
    link64_w16(poly + 0xE, (uint16_t)s16c(-(n[0] * p[0] + n[1] * p[1] + n[2] * p[2])));
    return poly;
}

static float host_floor(float x, float y, float z, float n[3], int* surf) {
    g_link64_col_calls++;
    n[0] = 0; n[1] = 1; n[2] = 0; *surf = 0;
    if (!g_link64.col->find_floor) return Y_MIN;
    float f = g_link64.col->find_floor(g_link64.col_user, x, y, z, n, surf);
    return f <= -10000.0f ? Y_MIN : f;
}
static float host_ceiling(float x, float y, float z) {
    g_link64_col_calls++;
    if (!g_link64.col->find_ceiling) return 32000.0f;
    float c = g_link64.col->find_ceiling(g_link64.col_user, x, y, z);
    return c >= 10000.0f ? 32000.0f : c;
}
static int host_walls(float p[3], float radius, float n[3]) {
    g_link64_col_calls++;
    n[0] = n[1] = n[2] = 0;
    if (!g_link64.col->resolve_walls) return 0;
    return g_link64.col->resolve_walls(g_link64.col_user, p, radius, n);
}

void link64_collision_frame(void) {
    if (g_link64.col && !g_installed) install();
    if (!g_link64.col && g_installed) { link64_w32(COLCTX, g_orig_header); g_installed = 0; }
    if (!active()) return;
    uint32_t pl = link64_player();
    if (!pl) return;
    float x = link64_rf(pl + 0x24), z = link64_rf(pl + 0x2C);
    float w = g_link64.col->find_water ? g_link64.col->find_water(g_link64.col_user, x, z) : -20000.0f;
    if (w > -10000.0f) {
        link64_w16(COL_WATER + 0x0, (uint16_t)s16c(x - 4000));
        link64_w16(COL_WATER + 0x2, (uint16_t)s16c(w));
        link64_w16(COL_WATER + 0x4, (uint16_t)s16c(z - 4000));
        link64_w16(COL_WATER + 0x6, 8000);
        link64_w16(COL_WATER + 0x8, 8000);
        link64_w32(COL_WATER + 0xC, 0x3Fu << 13);          // all rooms, camera 0, light 0
        link64_w16(COL_HDR + 0x24, 1);
    } else link64_w16(COL_HDR + 0x24, 0);
}

static void out_poly(uint8_t* rdram, uint32_t out_poly_ptr, uint32_t out_bg_ptr, uint32_t poly) {
    if (out_poly_ptr) link64_w32(out_poly_ptr, poly);
    if (out_bg_ptr) link64_w32(out_bg_ptr, BGCHECK_SCENE);
    (void)rdram;
}

// f32 BgCheck_RaycastDownImpl(play, colCtx, xpFlags, outPoly, outBgId, pos, actor, downChkFlags, chkDist)
void link64_orig_BgCheck_RaycastDownImpl(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void BgCheck_RaycastDownImpl(uint8_t* rdram, recomp_context* ctx) {
    if (!active()) { link64_orig_BgCheck_RaycastDownImpl(rdram, ctx); return; }
    uint32_t out_poly_p = A3, out_bg = STACK_ARG(0), pos = STACK_ARG(1);
    float p[3] = { rfv(pos, 0), rfv(pos, 1), rfv(pos, 2) }, n[3]; int surf;
    float y = host_floor(p[0], p[1], p[2], n, &surf);
    if (y <= Y_MIN) { out_poly(rdram, out_poly_p, out_bg, 0); ctx->f0.fl = Y_MIN; return; }
    float hit[3] = { p[0], y, p[2] };
    out_poly(rdram, out_poly_p, out_bg, make_poly(hit, n, surf));
    ctx->f0.fl = y;
}

// s32 BgCheck_CheckWallImpl(colCtx, xpFlags, posResult, posNext, posPrev, radius, outPoly, outBgId, actor,
//                           checkHeight, argA)
void link64_orig_BgCheck_CheckWallImpl(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void BgCheck_CheckWallImpl(uint8_t* rdram, recomp_context* ctx) {
    if (!active()) { link64_orig_BgCheck_CheckWallImpl(rdram, ctx); return; }
    uint32_t res = A2, next = A3, out_poly_p = STACK_ARG(2), out_bg = STACK_ARG(3);
    union { uint32_t u; float f; } radius = { STACK_ARG(1) }, height = { STACK_ARG(5) };
    float p[3] = { rfv(next, 0), rfv(next, 1) + height.f, rfv(next, 2) }, n[3];
    out_poly(rdram, out_poly_p, out_bg, 0);
    int hit = radius.f > 0 && host_walls(p, radius.f, n);
    wfv(res, 0, p[0]); wfv(res, 1, p[1] - height.f); wfv(res, 2, p[2]);
    if (hit) {
        n[1] = 0;     // OoT walls are vertical-ish; the push-out direction is horizontal
        if (n[0] * n[0] + n[2] * n[2] < 1e-6f) { n[0] = rfv(next, 0) - p[0]; n[2] = rfv(next, 2) - p[2]; n[0] = -n[0]; n[2] = -n[2]; }
        float wp[3] = { p[0] - n[0] * radius.f, p[1], p[2] - n[2] * radius.f };
        out_poly(rdram, out_poly_p, out_bg, make_poly(wp, n, 0));
    }
    RET(hit ? 1 : 0);
}

// s32 BgCheck_CheckCeilingImpl(colCtx, xpFlags, outY, pos, checkHeight, outPoly, outBgId, actor)
void link64_orig_BgCheck_CheckCeilingImpl(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void BgCheck_CheckCeilingImpl(uint8_t* rdram, recomp_context* ctx) {
    if (!active()) { link64_orig_BgCheck_CheckCeilingImpl(rdram, ctx); return; }
    uint32_t out_y = A2, pos = A3, out_poly_p = STACK_ARG(1), out_bg = STACK_ARG(2);
    union { uint32_t u; float f; } h = { STACK_ARG(0) };
    float p[3] = { rfv(pos, 0), rfv(pos, 1), rfv(pos, 2) };
    out_poly(rdram, out_poly_p, out_bg, 0);
    link64_wf(out_y, p[1]);
    float c = host_ceiling(p[0], p[1], p[2]);
    if (c < p[1] + h.f) {
        float n[3] = { 0, -1, 0 }, cp[3] = { p[0], c, p[2] };
        out_poly(rdram, out_poly_p, out_bg, make_poly(cp, n, 0));
        link64_wf(out_y, c - h.f);
        RET(1); return;
    }
    RET(0);
}

// s32 BgCheck_CheckLineImpl(colCtx, xpFlags1, xpFlags2, posA, posB, posResult, outPoly, outBgId, actor, chkDist,
//                           bccFlags)   bccFlags: 1 wall, 2 floor, 4 ceiling
void link64_orig_BgCheck_CheckLineImpl(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void BgCheck_CheckLineImpl(uint8_t* rdram, recomp_context* ctx) {
    if (!active()) { link64_orig_BgCheck_CheckLineImpl(rdram, ctx); return; }
    uint32_t pa = A3, pb = STACK_ARG(0), res = STACK_ARG(1), out_poly_p = STACK_ARG(2), out_bg = STACK_ARG(3);
    uint32_t flags = STACK_ARG(6);
    float a[3] = { rfv(pa, 0), rfv(pa, 1), rfv(pa, 2) }, b[3] = { rfv(pb, 0), rfv(pb, 1), rfv(pb, 2) };
    out_poly(rdram, out_poly_p, out_bg, 0);
    wfv(res, 0, b[0]); wfv(res, 1, b[1]); wfv(res, 2, b[2]);
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 0.01f) { RET(0); return; }
    int steps = (int)ceilf(len / 12.0f); if (steps > 32) steps = 32; if (steps < 1) steps = 1;
    float prev[3] = { a[0], a[1], a[2] };
    for (int s = 1; s <= steps; s++) {
        float t = (float)s / steps, q[3] = { a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t };
        float n[3]; int surf;
        if (flags & 2) {
            float top = (prev[1] > q[1] ? prev[1] : q[1]) + 1.0f;
            float fy = host_floor(q[0], top, q[2], n, &surf);
            if (fy > Y_MIN && q[1] <= fy && prev[1] >= fy - 0.5f) {
                float h[3] = { q[0], fy, q[2] };
                wfv(res, 0, h[0]); wfv(res, 1, h[1]); wfv(res, 2, h[2]);
                out_poly(rdram, out_poly_p, out_bg, make_poly(h, n, surf));
                RET(1); return;
            }
        }
        if (flags & 4) {
            float bot = (prev[1] < q[1] ? prev[1] : q[1]) - 1.0f;
            float cy = host_ceiling(q[0], bot, q[2]);
            if (cy < 32000.0f && q[1] >= cy && prev[1] <= cy + 0.5f) {
                float h[3] = { q[0], cy, q[2] }, cn[3] = { 0, -1, 0 };
                wfv(res, 0, h[0]); wfv(res, 1, h[1]); wfv(res, 2, h[2]);
                out_poly(rdram, out_poly_p, out_bg, make_poly(h, cn, 0));
                RET(1); return;
            }
        }
        if (flags & 1) {
            float w[3] = { q[0], q[1], q[2] };
            float r = len / steps * 0.6f; if (r < 4.0f) r = 4.0f;
            if (host_walls(w, r, n)) {
                n[1] = 0;
                float nl = sqrtf(n[0] * n[0] + n[2] * n[2]);
                if (nl < 1e-4f) { n[0] = -d[0]; n[2] = -d[2]; nl = sqrtf(n[0] * n[0] + n[2] * n[2]); if (nl < 1e-4f) { n[0] = 1; nl = 1; } }
                n[0] /= nl; n[2] /= nl;
                float h[3] = { w[0] - n[0] * r, q[1], w[2] - n[2] * r };   // the wall surface itself
                wfv(res, 0, h[0]); wfv(res, 1, h[1]); wfv(res, 2, h[2]);
                out_poly(rdram, out_poly_p, out_bg, make_poly(h, n, 0));
                RET(1); return;
            }
        }
        prev[0] = q[0]; prev[1] = q[1]; prev[2] = q[2];
    }
    RET(0);
}

// s32 BgCheck_SphVsFirstPolyImpl(colCtx, xpFlags, outPoly, outBgId, center, radius, actor, bciFlags)
void link64_orig_BgCheck_SphVsFirstPolyImpl(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void BgCheck_SphVsFirstPolyImpl(uint8_t* rdram, recomp_context* ctx) {
    if (!active()) { link64_orig_BgCheck_SphVsFirstPolyImpl(rdram, ctx); return; }
    uint32_t out_poly_p = A2, out_bg = A3, c = STACK_ARG(0);
    union { uint32_t u; float f; } r = { STACK_ARG(1) };
    float p[3] = { rfv(c, 0), rfv(c, 1), rfv(c, 2) }, w[3] = { p[0], p[1], p[2] }, n[3]; int surf;
    out_poly(rdram, out_poly_p, out_bg, 0);
    if (host_walls(w, r.f, n)) {
        float h[3] = { p[0] - n[0] * r.f, p[1], p[2] - n[2] * r.f };
        out_poly(rdram, out_poly_p, out_bg, make_poly(h, n, 0));
        RET(1); return;
    }
    float fy = host_floor(p[0], p[1] + r.f, p[2], n, &surf);
    if (fy > Y_MIN && p[1] - r.f < fy) {
        float h[3] = { p[0], fy, p[2] };
        out_poly(rdram, out_poly_p, out_bg, make_poly(h, n, surf));
        RET(1); return;
    }
    float cy = host_ceiling(p[0], p[1] - r.f, p[2]);
    if (p[1] + r.f > cy) {
        float h[3] = { p[0], cy, p[2] }, cn[3] = { 0, -1, 0 };
        out_poly(rdram, out_poly_p, out_bg, make_poly(h, cn, 0));
        RET(1); return;
    }
    RET(0);
}
