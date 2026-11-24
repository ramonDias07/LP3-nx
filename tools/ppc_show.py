#!/usr/bin/env python3
"""lp3-nx: compact listing of whole functions (call targets named from the registration list), for reading D3D code.
  python -I tools/ppc_show.py 823D61F8 [823D63A0 ...] [--n 200]"""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from d3d_anchor import Image
from ppc_mini import Image as PI, decode, text
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
img = Image()
pi = PI(os.path.join(ROOT, 'out', 'renut_image.bin'), 0x82000000)
n = 140
args = sys.argv[1:]
if '--n' in args:
    i = args.index('--n'); n = int(args[i + 1]); del args[i:i + 2]
for a in args:
    s = int(a, 16)
    size = img.size(s)
    print('== %08X size %d callers %d' % (s, size, len(img.callers(s))))
    for k in range(min(size // 4, n)):
        pc = s + 4 * k
        t = text(decode(pi.word(pc), pc))
        m = re.match(r'b(l?) 0x([0-9A-F]{8})', t)
        if m:
            nm = img.names.get(int(m.group(2), 16))
            if nm and nm.startswith('__imp__'):
                t += '   ; ' + nm[6:]
        print('%08X  %s' % (pc, t))
