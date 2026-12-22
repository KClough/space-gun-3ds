"""Program ROM layouts of the Taito Z sets (as in src/roms.c)."""
import zipfile, os
GAMES = {
    'chasehq': (('b52-130.36', 'b52-136.29', 'b52-131.37', 'b52-129.30'), ('b52-132.39', 'b52-133.55')),
    'nightstr': (('b91-45.bin', 'b91-44.bin', 'b91-43.bin', 'b91-47.bin'), ('b91-39.bin', 'b91-40.bin')),
    'sci': (('c09-37.43', 'c09-38.40', 'c09-42.38', 'c09-39.41'), ('c09-33.6', 'c09-32.5')),
    'spacegun': (('c57-18.62', 'c57-20.74', 'c57-17.59', 'c57-22.73'), ('c57-15+.27', 'c57-16+.29')),
}
def _get(z, name):
    for n in z.namelist():
        if '/' not in n and n.lower() == name.lower(): return z.read(n)
    raise KeyError(name)
def load(game, cpu, zip_path):
    z = zipfile.ZipFile(zip_path); main, sub = GAMES[game]
    files = main if cpu == 'main' else sub
    out = bytearray()
    for i in range(0, len(files), 2):
        e, o = _get(z, files[i]), _get(z, files[i + 1]); part = bytearray(len(e) * 2); part[0::2] = e; part[1::2] = o; out += part
    return bytes(out)
