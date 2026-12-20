"""lp3-nx (2026-12-18): a player's DKSH cache into the installer's list (lp3_variants.txt), without its binaries.

The cache has only keys (FNV-1a 64 of each variant's GLSL text). A key gets its line '<KEY> <vs|ps>_<HASH> <id>=<v>,...'
when out/deko3d_shaders/variant_keys.json (every variant text hashed before: lists, predictions) names it; each named
line is checked again against the current GLSL (glsl_opt) before it is written. Unnamed keys are listed apart.

    python -I tools/lp3_variants_add_cache.py <list.txt> <cache.bin> <out_list.txt> <unnamed.txt>
"""
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deko3d_variant_cache import fnv1a64, variant_text  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GLSL = [os.path.join(ROOT, 'out', 'deko3d_shaders', 'glsl_opt'), os.path.join(ROOT, 'out', 'deko3d_shaders_all', 'glsl_opt')]
list_path, cache_path, out_path, unnamed_path = sys.argv[1:5]

lines = [ln.rstrip('\n') for ln in open(list_path, encoding='utf-8') if ln.strip()]
have = {int(ln.split()[0], 16) for ln in lines}

data = open(cache_path, 'rb').read()
if data[:4] != b'BDKC':
    raise SystemExit('not a DKSH cache')
keys, at = set(), 24
while at + 16 <= len(data):
    key, size = struct.unpack_from('<QI', data, at)
    if data[at + 12:at + 16] != b'DKSH':
        break
    keys.add(key)
    at += 12 + size
need = keys - have

memo = json.load(open(os.path.join(ROOT, 'out', 'deko3d_shaders', 'variant_keys.json'), encoding='utf-8'))
cand = {}
for k, v in memo.items():
    if v in need and v not in cand:
        cand[v] = k
define_re = re.compile(r'#define SPIRV_CROSS_CONSTANT_ID_(\d+) (\d+)u\n')
# A memo name whose GLSL changed since (the player's installer is older): the same shader and constants, keyed again
# with today's GLSL, which is the key a console with today's shader package looks for.
glsl_text, added, stale, rekeyed, gone, seen = {}, [], 0, 0, 0, set(have)
for key, k in cand.items():
    name, _, defines = k.split('|', 2)
    if name not in glsl_text:
        p = next((os.path.join(g, name) for g in GLSL if os.path.isfile(os.path.join(g, name))), None)
        glsl_text[name] = open(p, 'rb').read().decode('utf-8') if p else None
    text = glsl_text[name]
    if text is None:
        gone += 1
        continue
    now = fnv1a64(variant_text(text, defines).encode('utf-8'))
    if now != key:
        stale += 1
    if now in seen:
        continue
    seen.add(now)
    rekeyed += now != key
    pairs = define_re.findall(defines)
    added.append(f'{now:016X} {name[:-5]} ' + ','.join(f'{i}={v}' for i, v in pairs))
unnamed = sorted(need - set(cand))
print(f'GLSL changed since {stale} (added keyed again {rekeyed}); GLSL file gone {gone}')
out = sorted(lines + added, key=lambda ln: int(ln.split()[0], 16))
open(out_path, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
open(unnamed_path, 'w', encoding='utf-8', newline='\n').write('\n'.join(f'{k:016X}' for k in unnamed) + '\n')
print(f'cache {len(keys)} keys; list {len(have)}; new {len(need)}; added {len(added)}; '
      f'unnamed {len(unnamed)}; out list {len(out)} -> {out_path}')
