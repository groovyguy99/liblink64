// Record an animation clip of Link for preview cards: clip_dump <rom> <state> <out.clip> <warm ticks> <record ticks> <stick_y> [look_z]
// Each frame is Link's triangles relative to his position, turned so he faces +Z. Format (little endian):
//   "CLIP" u32 ntex, ntex x {u16 w,h, u8 wrap_s,wrap_t, w*h RGBA}, u32 nframes,
//   nframes x {u32 ntris, ntris x {i16 tex, 3 x {f32 pos[3], col[3], st[2]}}}
#include "liblink64.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { (void)m; }
int main(int argc, char** argv) {
    if (argc < 7) { printf("usage: clip_dump rom state out warm record stick_y [look_z]\n"); return 1; }
    size_t rn, sn;
    uint8_t* rom = slurp(argv[1], &rn);
    uint8_t* st = slurp(argv[2], &sn);
    static uint8_t atlas[LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4];
    link64_register_debug_print_function(lg);
    if (!link64_global_init(rom, rn, st, sn, atlas)) return 1;
    int id = link64_link_create(0, 0, 0);
    static float pos[LINK64_MAX_TRIANGLES * 9], nrm[LINK64_MAX_TRIANGLES * 9], col[LINK64_MAX_TRIANGLES * 9], uv[LINK64_MAX_TRIANGLES * 6], tst[LINK64_MAX_TRIANGLES * 6];
    static int16_t ti[LINK64_MAX_TRIANGLES];
    Link64GeometryBuffers g = {0};
    g.position = pos; g.normal = nrm; g.color = col; g.uv = uv; g.tex_index = ti; g.tex_st = tst;
    Link64Inputs in = {0}; Link64State s = {0};
    int warm = atoi(argv[4]), rec = atoi(argv[5]); float sy = (float)atof(argv[6]);
    float lz = argc > 7 ? (float)atof(argv[7]) : 1.f;
    for (int i = 0; i < warm; i++) { in.stick_y = sy; in.cam_look_z = lz; link64_link_tick(id, &in, &s, &g); }
    // record first (the atlas grows while rendering), write textures after
    typedef struct { uint32_t n; int16_t* t; float* v; } Frame;
    Frame* fr = calloc((size_t)rec, sizeof(Frame));
    for (int i = 0; i < rec; i++) {
        in.stick_y = sy; in.cam_look_z = lz;
        link64_link_tick(id, &in, &s, &g);
        const float a = s.face_angle, ca = cosf(a), sa = sinf(a);
        uint32_t n = (uint32_t)g.num_triangles;
        fr[i].n = n; fr[i].t = malloc(n * 2 + 2); fr[i].v = malloc(n * 3 * 8 * 4 + 4);
        for (uint32_t t = 0; t < n; t++) {
            fr[i].t[t] = ti[t];
            for (int k = 0; k < 3; k++) {
                const float* p = pos + (t * 3 + k) * 3;
                float x = p[0] - s.position[0], y = p[1] - s.position[1], z = p[2] - s.position[2];
                float* o = fr[i].v + (t * 3 + k) * 8;
                o[0] = x * ca - z * sa; o[1] = y; o[2] = x * sa + z * ca;
                o[3] = col[(t * 3 + k) * 3]; o[4] = col[(t * 3 + k) * 3 + 1]; o[5] = col[(t * 3 + k) * 3 + 2];
                o[6] = tst[(t * 3 + k) * 2]; o[7] = tst[(t * 3 + k) * 2 + 1];
            }
        }
    }
    FILE* f = fopen(argv[3], "wb");
    fwrite("CLIP", 1, 4, f);
    int gen; const uint8_t* at = link64_texture_atlas(&gen); if (!at) at = atlas;
    uint32_t nt = (uint32_t)link64_texture_count(); fwrite(&nt, 4, 1, f);
    for (uint32_t t = 0; t < nt; t++) {
        Link64TextureInfo x; link64_texture_info((int)t, &x);
        uint16_t w = x.width, h = x.height; uint8_t ws = x.wrap_s, wt = x.wrap_t;
        fwrite(&w, 2, 1, f); fwrite(&h, 2, 1, f); fwrite(&ws, 1, 1, f); fwrite(&wt, 1, 1, f);
        for (int y = 0; y < h; y++) fwrite(at + ((size_t)(x.atlas_y + y) * LINK64_TEXTURE_WIDTH + x.atlas_x) * 4, 4, w, f);
    }
    uint32_t nf = (uint32_t)rec; fwrite(&nf, 4, 1, f);
    for (int i = 0; i < rec; i++) {
        fwrite(&fr[i].n, 4, 1, f);
        for (uint32_t t = 0; t < fr[i].n; t++) { fwrite(&fr[i].t[t], 2, 1, f); fwrite(fr[i].v + t * 24, 4, 24, f); }
    }
    fclose(f);
    printf("wrote %d frames, %u textures, last %d tris, pos %.2f %.2f %.2f\n", rec, nt, g.num_triangles, s.position[0], s.position[1], s.position[2]);
    return 0;
}
