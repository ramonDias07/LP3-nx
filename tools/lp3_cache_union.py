# lp3-nx: the union of DKSH caches of one tag (records <u64 key, u32 size, DKSH>), first file's record wins on a key.
#   python lp3_cache_union.py <out.bin> <a.bin> <b.bin> [...]
import struct, sys
out_path, ins = sys.argv[1], sys.argv[2:]
tag, recs = None, {}
for p in ins:
    d = open(p, 'rb').read()
    if d[:4] != b'BDKC' or (tag is not None and d[8:24] != tag):
        raise SystemExit(f'{p}: not a cache of the same tag')
    tag = d[8:24]
    at = 24
    while at + 16 <= len(d):
        key, size = struct.unpack_from('<QI', d, at)
        if size < 64 or at + 12 + size > len(d) or d[at + 12:at + 16] != b'DKSH':
            break
        recs.setdefault(key, d[at + 12:at + 12 + size])
        at += 12 + size
out = bytearray(b'BDKC' + struct.pack('<I', 1) + tag)
for k in sorted(recs):
    out += struct.pack('<QI', k, len(recs[k])) + recs[k]
open(out_path + '.tmp', 'wb').write(out)
import os; os.replace(out_path + '.tmp', out_path)
print(f'{out_path}: {len(recs)} variants, {len(out) >> 10} KB')
