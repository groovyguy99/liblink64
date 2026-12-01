"""Decompress an Ocarina of Time NTSC-U 1.0 ROM: every file (Yaz0 or plain) is placed at its VROM
address, and the dmadata table is rewritten to say the files are uncompressed. Same layout the
decompilation's rom_uncompressed has, which is what the symbol tables' section ROM offsets refer to.
usage: decompress_rom.py <in.z64> <out.z64>"""
import sys, struct, hashlib

DMADATA = 0x7430

def yaz0(src, off):
    assert src[off:off+4] == b'Yaz0', hex(off)
    size = struct.unpack_from('>I', src, off + 4)[0]
    out = bytearray(size)
    s, d = off + 16, 0
    while d < size:
        code = src[s]; s += 1
        for bit in range(8):
            if d >= size: break
            if code & (0x80 >> bit):
                out[d] = src[s]; s += 1; d += 1
            else:
                b1, b2 = src[s], src[s+1]; s += 2
                dist = ((b1 & 0xF) << 8 | b2) + 1
                n = b1 >> 4
                if n == 0: n = src[s] + 0x12; s += 1
                else: n += 2
                for _ in range(n):
                    out[d] = out[d - dist]; d += 1
    return bytes(out)

def main():
    rom = open(sys.argv[1], 'rb').read()
    print('md5', hashlib.md5(rom).hexdigest())
    files = []
    i = DMADATA
    while True:
        vs, ve, rs, re_ = struct.unpack_from('>IIII', rom, i)
        if vs == 0 and ve == 0 and i != DMADATA: break
        files.append((vs, ve, rs, re_)); i += 16
    size = max(f[1] for f in files)
    out = bytearray(size)
    for vs, ve, rs, re_ in files:
        if rs == 0xFFFFFFFF: continue
        data = rom[rs:rs + (ve - vs)] if re_ == 0 else yaz0(rom, rs)
        out[vs:vs + len(data)] = data[:ve - vs]
    for k, (vs, ve, rs, re_) in enumerate(files):
        struct.pack_into('>IIII', out, DMADATA + k * 16, vs, ve, vs if rs != 0xFFFFFFFF else rs, 0)
    # CRC left as is: nothing here checks it
    open(sys.argv[2], 'wb').write(out)
    print(len(files), 'files', hex(size), 'bytes')

main()
