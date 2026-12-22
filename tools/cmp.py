"""cmp.py a.png b.png out.png: side by side (a | b | differences in red); prints the share of differing pixels."""
import sys, os
sys.path.insert(0, os.path.dirname(__file__)); import png
wa, ha, a = png.read(sys.argv[1]); wb, hb, b = png.read(sys.argv[2])
w, h = min(wa, wb), min(ha, hb); o = bytearray(w * 3 * h * 3); diff = 0
for y in range(h):
    for x in range(w):
        pa = a[(y*wa+x)*3:(y*wa+x)*3+3]; pb = b[(y*wb+x)*3:(y*wb+x)*3+3]
        o[(y*w*3+x)*3:(y*w*3+x)*3+3] = pa; o[(y*w*3+w+x)*3:(y*w*3+w+x)*3+3] = pb
        d = sum(abs(pa[i]-pb[i]) for i in range(3)) > 24; diff += d
        o[(y*w*3+2*w+x)*3:(y*w*3+2*w+x)*3+3] = bytes((255, 0, 0)) if d else bytes(v // 3 for v in pa)
png.write(sys.argv[3], w * 3, h, o); print(f"{os.path.basename(sys.argv[1])}: {100.0*diff/(w*h):.2f}% differ")
