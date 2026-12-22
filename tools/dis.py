"""dis.py <game> <main|sub> <start hex> [count]: disassemble the program (needs build/rcinfo.so)."""
import sys, os, ctypes, zipfile
sys.path.insert(0, os.path.dirname(__file__)); import romlayout
game, cpu, start = sys.argv[1], sys.argv[2], int(sys.argv[3], 16); cnt = int(sys.argv[4]) if len(sys.argv) > 4 else 30
rom = romlayout.load(game, cpu, os.path.join(os.path.dirname(__file__), '..', 'roms', game + '.zip'))
lib = ctypes.CDLL(os.path.join(os.path.dirname(__file__), '..', 'build', 'rcinfo.so'))
buf = ctypes.create_string_buffer(rom, len(rom)); lib.rc_set_rom(buf, len(rom)); out = ctypes.create_string_buffer(256)
pc = start
for i in range(cnt):
    n = lib.rc_disasm(pc, out); print(f"{pc:06x}: {rom[pc:pc+n].hex():20s} {out.value.decode()}"); pc += n
