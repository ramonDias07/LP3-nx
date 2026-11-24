#!/usr/bin/env python3
"""lp3-nx (2026-11-24): a small analysis library and CLI for finding Renut's Direct3D functions in an Xbox 360 image
with no reference game's image at hand (tools/d3d_match.py and tools/d3d_propagate.py need one). It reads only the
image dump (out/renut_image.bin, REXGLUE_DUMP_IMAGE) and the generated registration list (app/generated/renut_register.cpp:
one `SetFunction(0xADDR, name)` per function, imports included), so it is safe while a build rewrites the generated tree.

What it gives (the anchors pacman-nx's tools gave by pairing, here from the image alone):
  * functions and their sizes (next function's start), the import thunks by name (__imp__VdSwap -> 0x83665C74);
  * callers and callees (the `bl` and tail `b` instructions of the image);
  * the render and sampler state tables ({getter, setter, default} records, 12 bytes each), found by shape;
  * a listing (tools/ppc_mini.py's decoder).

  python -I tools/d3d_anchor.py callers __imp__VdSwap
  python -I tools/d3d_anchor.py callees 0x823E1A00
  python -I tools/d3d_anchor.py tables
  python -I tools/d3d_anchor.py dis 0x823E1A00 [count]
"""
import os
import re
import struct
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE = 0x82000000
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


class Image:
    def __init__(self, image=None, register=None):
        image = image or os.path.join(ROOT, 'out', 'renut_image.bin')
        register = register or os.path.join(ROOT, 'app', 'generated', 'renut_register.cpp')
        self.raw = open(image, 'rb').read()
        self.w = np.frombuffer(self.raw, dtype='>u4')
        self.names = {}          # address -> name
        self.addr = {}           # name -> address
        pat = re.compile(r'SetFunction\(0x([0-9A-Fa-f]{8}),\s*(\w+)\)')
        for line in open(register, errors='replace'):
            m = pat.search(line)
            if m:
                a = int(m.group(1), 16)
                self.names[a] = m.group(2)
                self.addr[m.group(2)] = a
        self.code_starts = sorted(a for a, n in self.names.items() if n.startswith('sub_'))
        self.starts_arr = np.array(self.code_starts, dtype=np.int64)
        self.imports = {a: n for a, n in self.names.items() if n.startswith('__imp__')}
        self._calls = None

    def word(self, a):
        return int(self.w[(a - BASE) >> 2])

    def func_of(self, a):
        """Start of the function containing address a (or None)."""
        i = int(np.searchsorted(self.starts_arr, a, side='right')) - 1
        return int(self.starts_arr[i]) if i >= 0 else None

    def size(self, s):
        i = int(np.searchsorted(self.starts_arr, s))
        if i + 1 < len(self.starts_arr):
            return int(self.starts_arr[i + 1]) - s
        return 0

    def words(self, s, n=None):
        n = n if n is not None else self.size(s) // 4
        o = (s - BASE) >> 2
        return [int(x) for x in self.w[o:o + n]]

    # ---- the call graph: every bl / b of the code range, with the function it sits in
    def calls(self):
        """(sites, targets, kinds): arrays of the address of each b/bl instruction in the code, its target and 1 for bl."""
        if self._calls is None:
            lo, hi = self.code_starts[0], max(self.code_starts) + 0x1000
            o0, o1 = (lo - BASE) >> 2, min((hi - BASE) >> 2, len(self.w))
            w = self.w[o0:o1].astype(np.int64)
            idx = np.nonzero((w >> 26) == 18)[0]
            ww = w[idx]
            li = ww & 0x03FFFFFC
            li = np.where(li & 0x02000000, li - 0x04000000, li)
            ab = (ww >> 1) & 1
            site = BASE + 4 * (idx + o0)
            tgt = np.where(ab == 1, li, site + li) & 0xFFFFFFFF
            self._calls = (site, tgt, ww & 1)
        return self._calls

    def callers(self, target, links_only=False):
        site, tgt, lk = self.calls()
        m = tgt == target
        if links_only:
            m &= lk == 1
        return [(int(s), int(lk_)) for s, lk_ in zip(site[m], lk[m])]

    def callers_funcs(self, target, links_only=False):
        out = {}
        for s, lk in self.callers(target, links_only):
            f = self.func_of(s)
            out.setdefault(f, []).append(s)
        return out

    def callees(self, s):
        e = s + self.size(s)
        site, tgt, lk = self.calls()
        m = (site >= s) & (site < e)
        return [(int(a), int(t), int(l)) for a, t, l in zip(site[m], tgt[m], lk[m])]

    def name(self, a):
        return self.names.get(a, 'sub_%08X' % a)

    # ---- state tables
    def state_tables(self, lo=0x82E00000, min_run=15):
        """Runs of {code, code, value} 12-byte records in the data (not the code): returns [(addr, count)]."""
        o0 = (lo - BASE) >> 2
        w = self.w[o0:].astype(np.int64)
        isc = (w >= BASE) & (w < self.code_starts[-1] + 0x2000) & ((w & 3) == 0)
        ok = isc[:-2] & isc[1:-1] & (w[:-2] != w[1:-1])
        runs, i, n = [], 0, len(ok)
        okl = ok.tolist()
        while i < n:
            if okl[i]:
                j = i
                while j < n and okl[j]:
                    j += 3
                c = (j - i) // 3
                if c >= min_run:
                    runs.append((BASE + 4 * (o0 + i), c))
                i = j
            else:
                i += 1
        return runs

    def table(self, addr, n):
        w = self.words(addr, 3 * n) if False else [int(x) for x in self.w[(addr - BASE) >> 2:((addr - BASE) >> 2) + 3 * n]]
        return [(w[3 * i], w[3 * i + 1], w[3 * i + 2]) for i in range(n)]


def parse_addr(x, img):
    if x.startswith('__imp__') or x.startswith('sub_'):
        return img.addr[x] if x in img.addr else int(x[4:], 16)
    return int(x, 16)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    cmd = sys.argv[1]
    img = Image()
    if cmd == 'callers':
        for x in sys.argv[2:]:
            t = parse_addr(x, img)
            print('callers of %s (%08X)' % (x, t))
            for f, sites in sorted(img.callers_funcs(t).items()):
                print('  %s +%X  %s' % (img.name(f), sites[0] - f, ' '.join('%08X' % s for s in sites)))
    elif cmd == 'callees':
        s = parse_addr(sys.argv[2], img)
        for a, t, l in img.callees(s):
            print('  %08X %s %s' % (a, 'bl' if l else 'b ', img.name(t)))
    elif cmd == 'tables':
        for a, c in img.state_tables():
            print('%08X x%d' % (a, c))
    elif cmd == 'dis':
        from ppc_mini import Image as PI, decode, text
        s = parse_addr(sys.argv[2], img)
        n = int(sys.argv[3]) if len(sys.argv) > 3 else img.size(s) // 4
        os.system('"%s" -I "%s" %s 0x%X %d' % (sys.executable, os.path.join(ROOT, 'tools', 'ppc_dis.py'), '', s, n))


if __name__ == '__main__':
    main()
