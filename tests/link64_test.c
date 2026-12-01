// Bring-up probe: load ROM + state, run frames with scripted input, print Link's state.
// usage: link64_test <rom> <state> [frames]
#include "../include/liblink64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t* load(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
// COL=1: a flat floor at y=0, a wall at z=WALL, water deeper than y=-1000 beyond x>200 (none here)
static float WALL = 600;
static float ff(void* u, float x, float y, float z, float n[3], int* s) { (void)u; (void)x; (void)z; n[0]=0;n[1]=1;n[2]=0;*s=0; return y >= -5 ? 0.0f : -20000.0f; }
static float fc(void* u, float x, float y, float z) { (void)u; (void)x; (void)y; (void)z; return 20000.0f; }
static int fw(void* u, float p[3], float r, float n[3]) { (void)u; if (p[2] + r > WALL) { p[2] = WALL - r; n[0]=0;n[1]=0;n[2]=-1; return 1; } return 0; }
static float fwat(void* u, float x, float z) { (void)u; (void)x; (void)z; return -20000.0f; }
static void logf_(const char* m) { printf("  | %s\n", m); fflush(stdout); }

int main(int argc, char** argv) {
    if (argc < 3) { printf("usage: link64_test rom state [frames]\n"); return 1; }
    size_t rn, sn; uint8_t* rom = load(argv[1], &rn); uint8_t* st = load(argv[2], &sn);
    int frames = argc > 3 ? atoi(argv[3]) : 120;
    link64_register_debug_print_function(logf_);
    if (!link64_global_init(rom, rn, st, sn, NULL)) { printf("init failed\n"); return 1; }
    if (getenv("COL")) { Link64Collision c = { ff, fc, fw, fwat }; link64_set_collision(&c, NULL); }
    Link64State s; Link64Inputs in; memset(&in, 0, sizeof in);
    static float pos[LINK64_MAX_TRIANGLES * 9], nrm[LINK64_MAX_TRIANGLES * 9], col[LINK64_MAX_TRIANGLES * 9], uv[LINK64_MAX_TRIANGLES * 6];
    static float tst[LINK64_MAX_TRIANGLES * 6], al[LINK64_MAX_TRIANGLES * 3]; static int16_t ti[LINK64_MAX_TRIANGLES];
    Link64GeometryBuffers geo = { pos, nrm, col, uv, ti, tst, al, 0 };
    link64_link_tick(0, &in, &s, NULL);
    printf("start pos %.1f %.1f %.1f\n", s.position[0], s.position[1], s.position[2]);
    if (link64_link_create(s.position[0], s.position[1], s.position[2]) < 0) { printf("create failed\n"); return 1; }
    FILE* wav = getenv("WAV") ? fopen(getenv("WAV"), "wb") : NULL; uint32_t wav_n = 0;
    if (wav) fseek(wav, 44, SEEK_SET);
    for (int f = 0; f < frames; f++) {
        memset(&in, 0, sizeof in);
        in.cam_look_z = 1;
        const char* scr = getenv("SCRIPT");   // e.g. "B30 B31 A50 S20-40 Z60-90" (S = stick forward, held ranges)
        if (!scr) {
            if (f >= 20 && f < 80) in.stick_y = 1;          // walk forward
            if (f == 90) in.button_a = 1;                   // (roll if moving)
            if (f >= 100 && f < 104) in.button_b = 1;       // sword
        } else {
            for (const char* q = scr; *q; ) {
                char k = *q++; int a = (int)strtol(q, (char**)&q, 10), b = a;
                if (*q == '-') { q++; b = (int)strtol(q, (char**)&q, 10); }
                if (f >= a && f <= b) switch (k) {
                    case 'A': in.button_a = 1; break; case 'B': in.button_b = 1; break; case 'Z': in.button_z = 1; break;
                    case 'R': in.button_r = 1; break; case 'L': in.button_l = 1; break; case 'S': in.stick_y = 1; break;
                    case 'X': in.stick_x = 1; break; case 'C': in.c_down = 1; break; case 'D': in.c_left = 1; break;
                    case 'E': in.c_right = 1; break; case 'U': in.c_up = 1; break;
                }
                while (*q == ' ') q++;
            }
        }
        if (getenv("HURTAT") && f == atoi(getenv("HURTAT"))) { link64_link_hurt(0, getenv("DMG") ? atoi(getenv("DMG")) : 16, s.position[0] + 50, s.position[2], getenv("LARGE") != NULL); printf("hurt at f%d\n", f); }
        if (getenv("AGEAT") &&f == atoi(getenv("AGEAT"))) { link64_link_set_age(0, getenv("AGE") ? atoi(getenv("AGE")) : 0); printf("set age at f%d\n", f); }
        // ITEMAT=frame, ITEM="button:item,..." (hex item ids), EQUIP="type:value,..."
        if (getenv("ITEMAT") && f == atoi(getenv("ITEMAT"))) {
            for (const char* q = getenv("ITEM") ? getenv("ITEM") : ""; *q; ) {
                int b = (int)strtol(q, (char**)&q, 10); if (*q == ':') q++;
                int it = (int)strtol(q, (char**)&q, 16); if (*q == ',') q++;
                printf("set C%d = item %02X -> %d\n", b, it, link64_link_set_c_item(0, b, it));
            }
            for (const char* q = getenv("EQUIP") ? getenv("EQUIP") : ""; *q; ) {
                int t = (int)strtol(q, (char**)&q, 10); if (*q == ':') q++;
                int v = (int)strtol(q, (char**)&q, 10); if (*q == ',') q++;
                printf("equip type %d = %d -> %d\n", t, v, link64_link_set_equipment(0, t, v));
            }
        }
        if (getenv("ATK")) { Link64Attack at[16]; int na = link64_get_attacks(0, at, 16); for (int k = 0; k < na; k++) printf("  f%d attack kind %d r %.0f at %.1f %.1f %.1f h %08X\n", f, at[k].kind, at[k].radius, at[k].position[0], at[k].position[1], at[k].position[2], at[k].handle); }
        link64_link_tick(0, &in, &s, &geo);
        if (getenv("BBOX")) {   // geometry box relative to Link: a jump here = Link drawn away from where he is
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (int t = 0; t < geo.num_triangles * 3; t++) for (int k = 0; k < 3; k++) {
                const float v = pos[t * 3 + k] - s.position[k];
                if (v < lo[k]) lo[k] = v; if (v > hi[k]) hi[k] = v;
            }
            printf("f%3d bbox tris %4d x %6.0f..%6.0f y %6.0f..%6.0f z %6.0f..%6.0f act %08X ia %d\n", f, geo.num_triangles,
                   lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], s.action, s.held_item);
        }
        if (wav) { static int16_t ab[8192]; for (int k = 0; k < 2; k++) { uint32_t n = link64_audio_tick(0, 544, ab); fwrite(ab, 4, n, wav); wav_n += n; } }
        if (f % (getenv("EVERY") ? atoi(getenv("EVERY")) : 10) == 0 || f == frames - 1)
            printf("f%3d pos %8.1f %8.1f %8.1f spd %5.2f face %5.2f hp %d/%d act %08X anim %08X fl %08X %08X age %d tris %d ia %d eq %d/%d/%d/%d\n",
                   f, s.position[0], s.position[1], s.position[2], s.velocity[0] * s.velocity[0] + s.velocity[2] * s.velocity[2],
                   s.face_angle, s.health, s.max_health, s.action, s.anim, s.flags, s.flags2, s.age, geo.num_triangles, s.held_item, s.sword, s.shield, s.tunic, s.boots);
    }
    if (getenv("OBJ")) {
        FILE* o = fopen(getenv("OBJ"), "w");
        for (int t = 0; t < geo.num_triangles * 3; t++) fprintf(o, "v %f %f %f %f %f %f\nvt %f %f\n", pos[t*3], pos[t*3+1], pos[t*3+2], col[t*3], col[t*3+1], col[t*3+2], uv[t*2], 1 - uv[t*2+1]);
        for (int t = 0; t < geo.num_triangles; t++) fprintf(o, "f %d/%d %d/%d %d/%d\n", t*3+1, t*3+1, t*3+2, t*3+2, t*3+3, t*3+3);
        fclose(o);
        int g; const uint8_t* a = link64_texture_atlas(&g);
        if (a) { FILE* q = fopen("tests/atlas.rgba", "wb"); fwrite(a, 1, LINK64_TEXTURE_WIDTH * LINK64_TEXTURE_HEIGHT * 4, q); fclose(q); }
        printf("wrote %d tris, %d textures\n", geo.num_triangles, link64_texture_count());
    }
    if (wav) {
        uint32_t rate = link64_audio_sample_rate(), bytes = wav_n * 4;
        uint32_t hdr[11] = { 0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00020001, rate, rate * 4, 0x00100004, 0x61746164, bytes };
        fseek(wav, 0, SEEK_SET); fwrite(hdr, 4, 11, wav); fclose(wav);
        printf("wav %u samples at %u Hz\n", wav_n, rate);
    }
    printf("done\n");
    return 0;
}
