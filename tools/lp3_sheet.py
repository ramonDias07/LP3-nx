"""lp3-nx: contact sheet of a test's L3+R3 frames (1280x720 24-bit BMPs), 4 per row at 320x180, with no labels.
  python -I tools/lp3_sheet.py <logs folder> [first] [last]    -> <logs folder>/quadros_png/folha[_first-last].png"""
import glob, os, struct, sys, zlib
d = sys.argv[1]
fs = [f for f in sorted(glob.glob(os.path.join(d, 'lp3_diag', 'quadros', '*.bmp'))) if os.path.getsize(f) == 2764854]
if len(sys.argv) > 3:
    fs = [f for f in fs if sys.argv[2] <= os.path.basename(f)[8:11] <= sys.argv[3]]
W, H, C = 320, 180, 4
R = (len(fs) + C - 1) // C
img = bytearray(W * C * H * R * 3)
for k, f in enumerate(fs):
    b = open(f, 'rb').read(); ox = (k % C) * W; oy = (k // C) * H
    for y in range(H):
        row = 54 + (719 - y * 4) * 3840
        for x in range(W):
            i = row + x * 12; o = ((oy + y) * W * C + ox + x) * 3
            img[o:o + 3] = bytes((b[i + 2], b[i + 1], b[i]))
raw = b''.join(b'\0' + bytes(img[y * W * C * 3:(y + 1) * W * C * 3]) for y in range(H * R))
ch = lambda t, x: struct.pack('>I', len(x)) + t + x + struct.pack('>I', zlib.crc32(t + x) & 0xffffffff)
name = 'folha' + (f'_{sys.argv[2]}-{sys.argv[3]}' if len(sys.argv) > 3 else '') + '.png'
out = os.path.join(d, 'quadros_png', name)
open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', W * C, H * R, 8, 2, 0, 0, 0))
                      + ch(b'IDAT', zlib.compress(raw, 6)) + ch(b'IEND', b''))
print(out, 'frames:', ' '.join(os.path.basename(f)[8:11] for f in fs))
