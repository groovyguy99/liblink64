"""Live RDRAM access to a running OoTRecompiled.exe (N64ModernRuntime: rdram words native-endian;
byte at vaddr lives at base + ((vaddr ^ 3) - 0x80000000)).
  ootmem.py status                    play state, scene, link position
  ootmem.py peek <addr> [n]           n words
  ootmem.py pokew <addr> <word>
  ootmem.py pokeb <addr> <byte>...
  ootmem.py dump <out.bin> [mb]       mb MB (default 16) word-native layout
  ootmem.py load <in.bin>             write a dump back (8 MB)"""
import ctypes, ctypes.wintypes as wt, sys, struct, subprocess, os
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
out = subprocess.check_output(['tasklist', '/FI', 'IMAGENAME eq OoTRecompiled.exe', '/FO', 'CSV', '/NH']).decode()
if 'OoT' not in out: sys.exit('not running')
pid = int(out.split(',')[1].strip('"'))
h = k32.OpenProcess(0x0438, False, pid)
class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_uint64), ('AllocationBase', ctypes.c_uint64), ('AllocationProtect', wt.DWORD),
                ('PartitionId', wt.WORD), ('RegionSize', ctypes.c_uint64), ('State', wt.DWORD), ('Protect', wt.DWORD), ('Type', wt.DWORD)]
def read(addr, n):
    buf = ctypes.create_string_buffer(n); got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_uint64(addr), buf, n, ctypes.byref(got)): return None
    return buf.raw[:got.value]
def write(addr, data):
    got = ctypes.c_size_t()
    return k32.WriteProcessMemory(h, ctypes.c_uint64(addr), data, len(data), ctypes.byref(got))
here = os.path.dirname(os.path.abspath(__file__))
rom = open(os.path.join(here, '..', 'recomp', 'oot.ntsc-1.0.rom_uncompressed.z64'), 'rb').read()
MAGIC = struct.pack('<II', *struct.unpack('>II', rom[0xA87000:0xA87008]))
addr = 0; mbi = MBI(); base = None
while k32.VirtualQueryEx(h, ctypes.c_uint64(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
    if mbi.State == 0x1000 and mbi.RegionSize >= 0x800000 and mbi.Protect in (4, 0x40):
        if read(mbi.BaseAddress + 0x110A0, 8) == MAGIC: base = mbi.BaseAddress; break
    addr = mbi.BaseAddress + mbi.RegionSize
if base is None: sys.exit('rdram not found')
def rw(a): return struct.unpack('<I', read(base + (a - 0x80000000), 4))[0]
def ww(a, v): write(base + (a - 0x80000000), struct.pack('<I', v & 0xFFFFFFFF))
def rb(a): return read(base + ((a ^ 3) - 0x80000000), 1)[0]
def wb(a, v): write(base + ((a ^ 3) - 0x80000000), bytes([v & 0xFF]))
def rh(a): return (rb(a) << 8) | rb(a + 1)
def rf(a): return struct.unpack('<f', read(base + (a - 0x80000000), 4))[0]
if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'dump':
        mb = int(sys.argv[3]) if len(sys.argv) > 3 else 16
        open(sys.argv[2], 'wb').write(read(base, mb << 20)); print('dumped', mb, 'MB')
    elif cmd == 'load':
        d = open(sys.argv[2], 'rb').read(); write(base, d); print('loaded', len(d))
    elif cmd == 'peek':
        a = int(sys.argv[2], 16); n = int(sys.argv[3]) if len(sys.argv) > 3 else 4
        for i in range(n): print(f'{a+4*i:08X}: {rw(a+4*i):08X}')
    elif cmd == 'pokew': ww(int(sys.argv[2], 16), int(sys.argv[3], 16))
    elif cmd == 'pokeb':
        a = int(sys.argv[2], 16)
        for i, v in enumerate(sys.argv[3:]): wb(a + i, int(v, 16))
    elif cmd == 'status':
        sc = 0x8011A5D0
        print('base %X entrance %04X age %d scene? ' % (base, rh(sc + 0), rw(sc + 4)))
