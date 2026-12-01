// Bring-up stage: overrides that still pass through to the game, and placeholders for render/audio.
#include "link64_internal.h"
#include <string.h>

#define PASS(name) \
    void link64_orig_##name(uint8_t* rdram, recomp_context* ctx); \
    RECOMP_FUNC void name(uint8_t* rdram, recomp_context* ctx) { link64_orig_##name(rdram, ctx); }

PASS(BgCheck_GetWaterSurface)
PASS(BgCheck_FindWaterBox)
PASS(SurfaceType_GetData)

RECOMP_FUNC void Graph_TaskSet00(uint8_t* rdram, recomp_context* ctx) {}



// There is no 64DD drive. The game's own probe reads the drive's hardware registers.
RECOMP_FUNC void LeoDriveExist(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = 0; }
