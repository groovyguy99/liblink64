"""Copy N64Recomp output into gen/ for liblink64.
- functions listed in OVERRIDES are renamed to link64_orig_<name> (the library supplies its own <name>)
- writes gen/link64_sections.c: every section (rom, link vram, size) with its functions sorted by offset.
  Sections 0-2 (makerom, boot, code) are fixed in RAM; the others are overlays the game loads at run time,
  and the runtime looks their functions up by the address the game loaded them at.
Usage: python tools/gen_recomp.py recomp/RecompiledFuncs gen"""
import os, re, sys, glob

OVERRIDES = [
    "Overlay_Load",            # register each overlay the game loads (section_addresses + function lookup)
    "DmaMgr_RequestSync",      # file reads come straight from the decompressed ROM
    "DmaMgr_RequestAsync",
    "Graph_TaskSet00",         # no RDP task: the library walks the display lists itself
    "Camera_GetInputDirYaw",   # stick direction relative to the host's camera
    "BgCheck_RaycastDownImpl", # collision: the host's world instead of the scene's
    "BgCheck_CheckWallImpl",
    "BgCheck_CheckCeilingImpl",
    "BgCheck_CheckLineImpl",
    "BgCheck_SphVsFirstPolyImpl",
    "BgCheck_GetWaterSurface",
    "BgCheck_FindWaterBox",
    "SurfaceType_GetData",
    "Actor_Draw",              # record where Link's display list lands
    "Audio_PlaySfxGeneral",    # only Link's sounds
    "Audio_QueueSeqCmd",       # level music / fanfares / nature ambience stay off unless the host asks
    "Effect_DrawAll",          # sword trails and other Link effects
    "EffectSs_DrawAll",
    "EffectBlure_Draw",        # arrow trails are left out (drawn solid they look like a laser)
    "EffectSs_Draw",           # Navi's dark sparkles are left out
    "LeoDriveExist",           # no 64DD: the drive probe reads hardware registers
]

src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
for f in glob.glob(os.path.join(dst, 'funcs_*.c')): os.remove(f)
renamed = set()
for f in sorted(glob.glob(os.path.join(src, 'funcs_*.c'))):
    s = open(f, encoding='utf8').read()
    for name in OVERRIDES:
        hdr = 'RECOMP_FUNC void %s(uint8_t* rdram, recomp_context* ctx) {' % name
        if hdr in s:
            s = s.replace(hdr, 'RECOMP_FUNC void link64_orig_%s(uint8_t* rdram, recomp_context* ctx) {' % name)
            renamed.add(name)
    open(os.path.join(dst, os.path.basename(f)), 'w', encoding='utf8').write(s)
missing = set(OVERRIDES) - renamed
if missing: sys.exit('override not found: %s' % ', '.join(sorted(missing)))
h = open(os.path.join(src, 'funcs.h'), encoding='utf8').read()
extra = ''.join('void link64_orig_%s(uint8_t* rdram, recomp_context* ctx);\n' % n for n in OVERRIDES)
h = h.replace('#ifdef __cplusplus\n}', extra + '#ifdef __cplusplus\n}', 1) if '#ifdef __cplusplus\n}' in h else h + extra
open(os.path.join(dst, 'funcs.h'), 'w', encoding='utf8').write(h)

inl = open(os.path.join(src, 'recomp_overlays.inl'), encoding='utf8').read()
funcs = {}
for m in re.finditer(r'static FuncEntry (section_(\d+)_\w+)\[\] = \{(.*?)\};', inl, re.S):
    ents = [(int(o, 16), fn) for fn, o in re.findall(r'\{ \.func = (\w+), \.offset = (0x[0-9A-Fa-f]+)', m.group(3))]
    funcs[int(m.group(2))] = (m.group(1), sorted(ents))
table = re.search(r'static SectionTableEntry section_table\[\] = \{(.*?)\n\};', inl, re.S).group(1)
secs = []
for m in re.finditer(r'\.rom_addr = (0x[0-9A-F]+), \.ram_addr = (0x[0-9A-F]+), \.size = (0x[0-9A-F]+), \.funcs = (\w+).*?\.index = (\d+)', table):
    secs.append((int(m.group(5)), int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16)))
secs.sort()
assert [s[0] for s in secs] == list(range(len(secs)))
with open(os.path.join(dst, 'link64_sections.c'), 'w', encoding='utf8') as o:
    o.write('#include "recomp.h"\n#include "funcs.h"\n#include "link64_internal.h"\n')
    for idx, (name, ents) in sorted(funcs.items()):
        o.write('static const Link64FuncOfs %s[] = {\n' % name)
        for off, fn in ents: o.write('    {0x%X, %s},\n' % (off, fn))
        o.write('};\n')
    o.write('const Link64Section link64_sections[] = {\n')
    for idx, rom, ram, size in secs:
        if idx in funcs:
            name, ents = funcs[idx]
            o.write('    {0x%08X, 0x%08X, 0x%X, %s, %d},\n' % (rom, ram, size, name, len(ents)))
        else:
            o.write('    {0x%08X, 0x%08X, 0x%X, 0, 0},\n' % (rom, ram, size))
    o.write('};\nconst int link64_section_count = %d;\n' % len(secs))
print(sum(len(e) for _, e in funcs.values()), 'functions,', len(secs), 'sections,', len(renamed), 'overrides')
