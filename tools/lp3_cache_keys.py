# lp3-nx: how many DKSH cache keys (FNV-1a 64 of each variant's GLSL text) two caches share. A check that a PC-built
# cache uses the same GLSL texts as the console's (a different text gives a different key: the console never finds it).
#   python lp3_cache_keys.py <new.bin> <old.bin> [...more old]
import struct, sys


def keys(path):
    data = open(path, 'rb').read()
    if data[:4] != b'BDKC':
        raise SystemExit(f'{path}: not a DKSH cache')
    out, off = set(), 24
    while off + 12 <= len(data):
        key, size = struct.unpack_from('<QI', data, off)
        out.add(key)
        off += 12 + size
    return out, data[8:24].rstrip(b'\0').decode(errors='replace')


new, tag = keys(sys.argv[1])
print(f'{sys.argv[1]}: {len(new)} keys, tag {tag}')
for p in sys.argv[2:]:
    old, otag = keys(p)
    both = len(new & old)
    print(f'{p}: {len(old)} keys, tag {otag}; shared {both} ({100.0 * both / max(1, len(old)):.1f} % of it); '
          f'only in it {len(old - new)}')
