#!/usr/bin/env python3
"""lp3-nx (2026-11-24): writes app/config/renut_gpu_funcs.toml, the list of Lost Planet 3's Direct3D functions Renut hooks, from the
live hook lines of app/src/renut_engine/gpu/d3d/hooks/*.cpp (BANJO_RENUT_HOOK / _SHARED / _RAW at this game's addresses, as
tools/renut_hook_remap_lp3.py placed them; the UNHOOKED lines are not in it). tools/post_codegen.py reads the file (direct_calls.py,
inline_leaves.py, flush_mode_flow.py, localize_native.py): a hooked function keeps its weak entry and is not inlined into its callers.
The evidence for each address is in tools/renut_hook_map_lp3.txt.

  python -I tools/renut_gpu_funcs_lp3.py
"""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
LINE = re.compile(r'^\s*(?:BANJO_RENUT_(HOOK|HOOK_SHARED|HOOK_RAW|HOOK_RAW_SHARED)|RENUT_(D3DQUERY_GETDATA_HOOK))\(sub_([0-9A-F]{8})([,)])(.*)$')
NAME = re.compile(r'//\s*([A-Za-z_][\w]*)\s*(?://|$)')


def main():
    rows = {}
    for name in sorted(os.listdir(HOOKS)):
        if not name.endswith('.cpp'):
            continue
        for line in open(os.path.join(HOOKS, name), encoding='utf-8'):
            line = line.rstrip('\r\n')
            m = LINE.match(line)
            if not m:
                continue
            what = m.group(5).split('//')[1].strip() if "//" in m.group(5) else ''
            rows[m.group(3)] = what
    out = ['# lp3-nx (2026-11-24): the Direct3D functions Renut hooks in Lost Planet 3 (XDK 2.0.21250), made by',
           '# tools/renut_gpu_funcs_lp3.py from the hook lines; evidence per address in tools/renut_hook_map_lp3.txt.',
           '# Excluded from direct_calls.py / inline_leaves.py / flush_mode_flow.py (a hooked function is called through its weak entry).',
           '', '[functions]']
    for a in sorted(rows):
        out.append('"0x%s" = {}  # %s' % (a, rows[a]))
    path = os.path.join(ROOT, 'app', 'config', 'renut_gpu_funcs.toml')
    open(path, 'w', encoding='utf-8', newline='').write('\r\n'.join(out) + '\r\n')
    print('%d hooked functions -> %s' % (len(rows), path))


if __name__ == '__main__':
    main()
