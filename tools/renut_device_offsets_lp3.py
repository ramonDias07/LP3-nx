#!/usr/bin/env python3
"""lp3-nx (2026-11-24): Renut's Direct3D device offsets, from Beautiful Katamari's layout (XDK 2.0.5632, what the base's
code carries, each literal annotated `katamari-nx: X->Y` with Y the Katamari value) to Lost Planet 3's (XDK 2.0.21250).

The table KAT_TO_21250 is read from pacman-nx (e8bc3cdd), whose title update 3 is built with the same XDK: each of its
lines that carries `katamari-nx: X->Y`, `pacman-nx: Y->P` and `tu3: P->F` gives Y -> F (112 Katamari values, none mapped
two ways). pacman-nx measured those zones on its own two D3D libraries (tools/tu_offset_delta.py, docs/pacman-notes.md "A
newer XDK") and checked them against nights-nx's d3d.h (21173), Peggle 2 (21256) and Sonic Transformed (21119): the
device of 21250 has their layout. This game's D3D (D3D9LTCG 2.0.21250) is checked against it by the code itself:
tools/d3d_anchor.py find-offsets looks for the functions that store to those offsets (docs/lp3-notes.md).

Every line with a `katamari-nx` note and a literal equal to a Y is rewritten (the literal keeps its spelling) and gets
`(lp3: Y->F)` appended; lines already carrying `lp3:` are skipped. Literals with no table entry are listed.

  python -I tools/renut_device_offsets_lp3.py [--dry-run]
"""
import argparse
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')
KAT_TO_21250 = {
    0x2DF4: 0x2FA0, 0x2E24: 0x2FD0, 0x2E28: 0x2FD8, 0x2E30: 0x2FE8, 0x2E40: 0x2FF8, 0x2E44: 0x2FFC, 0x2E48: 0x3000,
    0x2E4C: 0x3004, 0x2E5C: 0x3014, 0x2E60: 0x3018, 0x2E64: 0x301C, 0x2E6C: 0x3024, 0x2E70: 0x3028, 0x2E74: 0x302C,
    0x2E8C: 0x2A70, 0x2EA6: 0x3044, 0x2EC0: 0x305E, 0x2EDA: 0x2A8A, 0x2EF4: 0x3078, 0x2F93: 0x3113, 0x2F98: 0x3118,
    0x2F9C: 0x311C, 0x2FB0: 0x3130, 0x2FB4: 0x3134, 0x2FC8: 0x3148, 0x2FCC: 0x314C, 0x2FCE: 0x314E, 0x2FD0: 0x3150,
    0x2FD4: 0x3154, 0x2FD5: 0x3155, 0x2FD6: 0x3156, 0x2FD8: 0x3158, 0x2FDC: 0x315C, 0x2FE0: 0x3160, 0x3088: 0x3208,
    0x308C: 0x320C, 0x3090: 0x3210, 0x30A0: 0x3220, 0x30A4: 0x3224, 0x30E8: 0x3268, 0x30F8: 0x3278, 0x3160: 0x32E0,
    0x3164: 0x32E4, 0x3168: 0x32E8, 0x316C: 0x32EC, 0x3170: 0x32F0, 0x3174: 0x32F4, 0x317C: 0x32FC, 0x318C: 0x330C,
    0x3190: 0x3310, 0x3198: 0x3318, 0x319C: 0x331C, 0x31A0: 0x3320, 0x31A4: 0x3324, 0x31A8: 0x3328, 0x31AC: 0x332C,
    0x31B0: 0x3330, 0x31C4: 0x3344, 0x31C8: 0x3348, 0x32B8: 0x3438, 0x3330: 0x34B0, 0x336C: 0x34EC, 0x3370: 0x34F0,
    0x3374: 0x34F4, 0x337C: 0x3504, 0x3380: 0x3508, 0x3390: 0x3518, 0x3394: 0x351C, 0x33A0: 0x3520, 0x3474: 0x3614,
    0x34A8: 0x3650, 0x34AC: 0x3654, 0x34B0: 0x3658, 0x34B4: 0x3660, 0x34B8: 0x3664, 0x34CC: 0x3678, 0x34D0: 0x367C,
    0x34D4: 0x3680, 0x34D8: 0x3684, 0x3504: 0x36B0, 0x3510: 0x36BC, 0x3530: 0x36DC, 0x3584: 0x3730, 0x39D0: 0x3B7C,
    0x39D4: 0x3B80, 0x39D8: 0x3B84, 0x3A28: 0x3BD4, 0x3A2C: 0x3BD8, 0x3A30: 0x3BDC, 0x3A38: 0x3BE4, 0x3A40: 0x3BEC,
    0x3A44: 0x3BF0, 0x3A48: 0x3BF4, 0x3A64: 0x3C10, 0x3A84: 0x3C30, 0x4098: 0x4248, 0x412C: 0x42DC, 0x4130: 0x42E0,
    0x4140: 0x42F0, 0x5404: 0x55B4, 0x540C: 0x55C0, 0x5410: 0x55C4, 0x5414: 0x55C8, 0x5418: 0x55CC, 0x541C: 0x55D0,
    0x5420: 0x55D4, 0x5438: 0x55EC, 0x54A8: 0x5CF0, 0x56E4: 0x5F2C, 0x56E8: 0x5F30, 0x56F8: 0x5F48, 0x5700: 0x6080,
}
ONE = re.compile(r'(0x[0-9A-Fa-f]+|\d+)->(0x[0-9A-Fa-f]+|\d+)')
KN = re.compile(r'katamari-nx: ?((?:(?:0x[0-9A-Fa-f]+|\d+)->(?:0x[0-9A-Fa-f]+|\d+)(?:, ?)?)+)')


def respell(old, new):
    return ('0x%X' % new) if old.lower().startswith('0x') else str(new)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    changed = 0
    missing = []
    for d, _, fs in os.walk(GPU):
        for f in sorted(fs):
            if not f.endswith(('.cpp', '.h', '.inc')):
                continue
            p = os.path.join(d, f)
            t = open(p, encoding='utf-8', errors='surrogateescape', newline='').read()
            lines = t.split('\n')
            dirty = False
            for i, line in enumerate(lines):
                if 'lp3:' in line:
                    continue
                code, sep, comment = line.partition('//')
                m = KN.search(comment)
                if not m:
                    continue
                notes = []
                for xs, ys in ONE.findall(m.group(1)):
                    x, y = int(xs, 0), int(ys, 0)
                    if x >= 0x10000:  # a guest data address: tools/d3d_data_addrs_lp3.py
                        continue
                    new = KAT_TO_21250.get(y)
                    if new is None:
                        missing.append('%s:%d: %s' % (os.path.relpath(p, GPU), i + 1, ys))
                        continue
                    rx = re.compile(r'(?<![0-9A-Za-z_.])' + re.escape(ys) + r'(?:[uU])?(?![0-9A-Za-z_.])')
                    if rx.search(code):
                        code = rx.sub(respell(ys, new), code, count=1)
                        notes.append('%s->%s' % (ys, respell(ys, new)))
                if notes:
                    cr = '\r' if line.endswith('\r') else ''
                    lines[i] = code + sep + comment.rstrip('\r') + ' (lp3: ' + ', '.join(notes) + ')' + cr
                    dirty = True
                    changed += 1
            if dirty and not a.dry_run:
                open(p, 'w', encoding='utf-8', errors='surrogateescape', newline='').write('\n'.join(lines))
    print('%d lines rewritten; %d literals with no table entry' % (changed, len(missing)))
    print('\n'.join(missing))


if __name__ == '__main__':
    main()
