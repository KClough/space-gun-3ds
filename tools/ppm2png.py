# ppm2png.py in.ppm out.png
import sys, os; sys.path.insert(0, os.path.dirname(__file__)); import png
d = open(sys.argv[1], 'rb').read(); parts = d.split(b'\n', 3); w, h = map(int, parts[1].split()); png.write(sys.argv[2], w, h, parts[3][:w * h * 3])
