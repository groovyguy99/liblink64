"""Give Link everything on the running OoTRecompiled.exe (gSaveContext 0x8011A5D0), then optionally warp.
usage: give_all.py [entrance_hex] [age 0 adult|1 child]"""
import sys
args = sys.argv[1:]; sys.argv = ["x", "none"]
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ootmem as m
S = 0x8011A5D0
def wbytes(a, bs):
    for i, b in enumerate(bs): m.wb(a + i, b)
def wh(a, v): wbytes(a, [(v >> 8) & 0xFF, v & 0xFF])
def ww(a, v): wbytes(a, [(v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF])
items = [0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
         0x14, 0x14, 0x1A, 0x15, 0x37, 0x2C]
wbytes(S + 0x74, items)
ammo = [30, 40, 40, 50, 0, 0, 50, 0, 50, 0, 0, 0, 0, 0, 10, 0]
wbytes(S + 0x8C, ammo)
wh(S + 0x9C, 0x7777)
ww(S + 0xA0, 3 | 3 << 3 | 3 << 6 | 2 << 9 | 2 << 12 | 3 << 14 | 3 << 17 | 3 << 20)
ww(S + 0xA4, 0x00FFFFFF)
wh(S + 0x2E, 20 * 16); wh(S + 0x30, 20 * 16)
m.wb(S + 0x32, 2); m.wb(S + 0x33, 0x60); m.wb(S + 0x3A, 1); m.wb(S + 0x3C, 1); m.wb(S + 0x3D, 1)
wh(S + 0x34, 500)
m.wb(S + 0xCF, 20)
print('given')
if args:
    ent = int(args[0], 16)
    if len(args) > 1: ww(S + 0x04, int(args[1]))
    ww(S + 0x08, 0)              # no cutscene
    P = 0x801C84A0
    wh(P + 0x11E1A, ent)
    m.wb(P + 0x11E15, 0x14)
    print('warp', hex(ent))
