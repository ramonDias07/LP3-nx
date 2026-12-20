"""lp3-nx (2026-12-18): the GLSL of every shader of a shaders_all.pak, back to <vs|ps>_<HASH>.glsl files (the text the
console compiles; the installer's list and deko3d_variant_cache.py key variants by it). Build tree only (game data).

    python -I tools/lp3_pak_glsl.py <shaders_all.pak> <out folder>
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zstandard  # noqa: E402
from lp3_shader_pak import HEADER, INDEX, RECORD, INPUT, LITERAL, part_name  # noqa: E402

pak, out = sys.argv[1:3]
os.makedirs(out, exist_ok=True)
f0 = open(pak, 'rb')
head = HEADER.unpack(f0.read(HEADER.size))
count, parts, dict_off, dict_size, index_off = head[2], head[3], head[4], head[5], head[6]
f0.seek(dict_off)
dctx = zstandard.ZstdDecompressor(dict_data=zstandard.ZstdCompressionDict(f0.read(dict_size)))
f0.seek(index_off)
index = f0.read(INDEX.size * count)
files = [f0] + [open(part_name(pak, k), 'rb') for k in range(1, parts)]
for i in range(count):
    h, off, size, gsize, part, stage, _ = INDEX.unpack_from(index, i * INDEX.size)
    files[part].seek(off)
    rec = files[part].read(size)
    r = RECORD.unpack_from(rec)
    at = RECORD.size + INPUT.size * r[22] + LITERAL.size * r[23]
    text = dctx.decompress(rec[at:])
    if len(text) != gsize:
        sys.exit(f'{h:016X}: GLSL size differs')
    open(os.path.join(out, f'{"vs" if stage == 0 else "ps"}_{h:016X}.glsl'), 'wb').write(text)
print(f'{count} shaders written to {out}')
