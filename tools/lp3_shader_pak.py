#!/usr/bin/env python3
"""lp3-nx (2026-11-27, shader_pak): the SD package of every game shader, read on demand by the NRO
(app/src/renut_engine/gpu/lp3_shader_pak.cpp; docs/diag/shader-pak.md has the format, the memory budget and the tests).

    python -I tools/lp3_shader_pak.py [--batches out/shaders_all_batches] [--out out/shader_pak/shaders_all.pak]
        [--glsl DIR] [--level 19] [--dict-size 131072] [--dict-samples 4000] [--jobs N] [--expect 81969] [--partial]
        [--part-limit BYTES] [--check-table out/lp3_pc_cache/renut_gpu/shader_cache.cpp]
    python -I tools/lp3_shader_pak.py --verify out/shader_pak/shaders_all.pak [--batches ...]

Input: tools/lp3_shaders_all.ps1's batches, out/shaders_all_batches/bNN with done.txt: each one's table
(shader_cache_deko3d.cpp, layout 7: the entries, vertex inputs and literals) and its GLSL for uam (glsl_opt/<vs|ps>_<HASH>.glsl;
--glsl reads them from one folder instead, e.g. the merged out/deko3d_shaders_all/glsl_opt). The SPIR-V is not needed: the
deko3d renderer reads only the GLSL and the table's numbers.
Output: shaders_all.pak (+ shaders_all.pak1, .pak2 ... only if part 0 would pass --part-limit: FAT32 holds files under
4 GiB), checked by reading every record back (the GLSL unpacked and compared with its source by SHA-1, the numbers with
the table), then a summary. --check-table compares the numbers of the shaders also in another table (the NRO's own, from
tools/switch_shaders.ps1) and fails on any difference.

Little endian. Part 0: header (96 bytes)
    "LP3P", u32 version 1, count, parts, dictOffset, dictSize, indexOffset, indexEntrySize 24, dataOffset, pakId,
    totalInputs, totalLiterals, maxInputs, maxLiterals, layout 7, 0, tag[16] PAK_TAG, u64 GLSL bytes, u64 0
  the zstd dictionary (trained on a sample of the GLSL), the index (count x 24 bytes, sorted by hash, unique):
    u64 hash, u32 offset in its part, u32 record size, u32 GLSL size, u16 part, u8 stage (0 vertex, 4 fragment), u8 0
  then records. Part k >= 1: "LP3D", u32 1, u32 k, u32 pakId, 16 bytes 0, then records.
  Record (8-byte aligned): "LP3R", u32 frame size, u64 hash, u32 specConstantsMask, vertexFetchMemoryMask,
    textureFetchMask, memExportConstants[8], floatConstants[8], vertexInputCount, literalCount, shaderFlags, boolMask[8]
    (136 bytes); the vertex inputs (8 bytes: usage, usageIndex, fetchIndex, format, flags, strideDwords, u16
    offsetDwords), the literals (20 bytes: u32 reg, u32 value[4]); the GLSL as one zstd frame with the dictionary.
  pakId: the first 4 bytes (little endian) of the index's SHA-256.
The package is game data: the build tree and the SD card only, never committed or published.
A packer without Python for the release (as the web installers do for deko3d_glsl.bin) is still to be written.
"""
import argparse
import hashlib
import multiprocessing
import os
import re
import struct
import sys
import time

import zstandard

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAK_TAG = b'lp3pak-renut7-1\0'  # lp3_shader_pak.cpp kPakTag: change both when the translator or the GLSL chain changes
LAYOUT = 7  # shader_cache.h kShaderCacheLayout
HEADER = struct.Struct('<4s15I16sQQ')
PART_HEADER = struct.Struct('<4s3I16x')
INDEX = struct.Struct('<QIIIHBB')
RECORD = struct.Struct('<4sIQ3I8I8I3I8I')
INPUT = struct.Struct('<6BH')
LITERAL = struct.Struct('<5I')
FAT32_MAX = 0xFFFFFFFF
# lp3-nx (2026-11-27, review 4): lp3_shader_pak.cpp OpenPak refuses the whole package for an entry past these.
MAX_RECORD = 4 << 20  # record bytes, at most
MAX_GLSL = 16 << 20  # GLSL bytes unpacked, at most (and more than 0)
MAX_COUNT, MAX_PARTS, MAX_DICT = 1 << 22, 64, 4 << 20  # shaders, part files, dictionary bytes
assert HEADER.size == 96 and PART_HEADER.size == 32 and INDEX.size == 24 and RECORD.size == 136
assert INPUT.size == 8 and LITERAL.size == 20


def numbers(line):
    return [int(v, 0) for v in re.findall(r'0x[0-9A-Fa-f]+|\d+', line)]


def read_table(path):
    """{hash: (numbers, inputs, literals)}: numbers = specConstantsMask, vertexFetchMemoryMask, textureFetchMask,
    memExportConstants[8], floatConstants[8], shaderFlags (20 values)."""
    text = open(path, encoding='utf-8').read()
    layout = re.search(r'g_shaderCacheLayout\s*=\s*(\d+)\s*;', text)
    if not layout or int(layout.group(1)) != LAYOUT:
        sys.exit(f'lp3_shader_pak: {path}: not a layout {LAYOUT} table')

    def block(name):
        m = re.search(name + r'\[\]\s*=\s*\{\n(.*?)\n\};', text, re.S)
        if not m:
            sys.exit(f'lp3_shader_pak: {path}: no {name}')
        return [numbers(line) for line in m.group(1).split('\n') if line.strip()]

    entries = block('ShaderCacheEntry g_shaderCacheEntries')
    inputs = block('ShaderVertexInput g_shaderVertexInputs')
    literals = block('ShaderLiteral g_shaderLiterals')
    if any(len(e) != 29 for e in entries) or any(len(i) != 7 for i in inputs) or any(len(l) != 5 for l in literals):
        sys.exit(f'lp3_shader_pak: {path}: rows are not the layout this tool reads')
    out = {}
    for e in entries:
        vi_off, vi_n, lit_off, lit_n = e[24:28]
        if vi_off + vi_n > len(inputs) or lit_off + lit_n > len(literals):
            sys.exit(f'lp3_shader_pak: {path}: entry {e[0]:016X} indexes past its arrays')
        out[e[0]] = (tuple(e[5:24] + [e[28]]), tuple(tuple(i) for i in inputs[vi_off:vi_off + vi_n]),
                     tuple(tuple(l) for l in literals[lit_off:lit_off + lit_n]))
    if len(out) != len(entries):
        sys.exit(f'lp3_shader_pak: {path}: a hash twice in one table')
    return out


def glsl_names(folder):
    """{hash: file name} of the <vs|ps>_<HASH>.glsl in folder."""
    out = {}
    for f in os.listdir(folder):
        if re.fullmatch(r'(vs|ps)_[0-9A-Fa-f]{16}\.glsl', f):
            h = int(f[3:19], 16)
            if h in out:
                sys.exit(f'lp3_shader_pak: {folder}: {out[h]} and {f} have the same hash')
            out[h] = f
    return out


def check_caps(h, record_size, glsl_size, where='lp3_shader_pak'):
    """The NRO's per-entry caps (lp3_shader_pak.cpp OpenPak): one entry past them and it uses no shader of the package."""
    if not 0 < glsl_size <= MAX_GLSL:
        sys.exit(f'{where}: shader {h:016X}: {glsl_size} bytes of GLSL (the NRO reads 1 to {MAX_GLSL})')
    if not RECORD.size <= record_size <= MAX_RECORD:
        sys.exit(f'{where}: shader {h:016X}: a record of {record_size} bytes (the NRO reads {RECORD.size} to {MAX_RECORD})')


def bool_mask(text):
    mask = [0] * 8
    for m in re.finditer(rb'#define SPIRV_CROSS_CONSTANT_ID_(\d+) ', text):
        i = int(m.group(1))
        if 1000 <= i < 1256:
            mask[(i - 1000) // 32] |= 1 << ((i - 1000) % 32)
    return mask


_cctx = None


def _init_worker(dictionary, level):
    global _cctx
    _cctx = zstandard.ZstdCompressor(level=level, dict_data=zstandard.ZstdCompressionDict(dictionary),
                                     write_content_size=True, write_checksum=False)


def _compress(path):
    text = open(path, 'rb').read()
    return len(text), hashlib.sha1(text).digest(), bool_mask(text), _cctx.compress(text)


def gather(a):
    """The shaders, sorted by hash: [(hash, stage, glsl path, numbers, inputs, literals)]."""
    batches = sorted(d for d in os.listdir(a.batches) if re.fullmatch(r'b\d+', d))
    if not batches:
        sys.exit(f'lp3_shader_pak: no batches in {a.batches}')
    shared = glsl_names(a.glsl) if a.glsl else None
    shaders = {}
    used = 0
    for b in batches:
        d = os.path.join(a.batches, b)
        if not os.path.isfile(os.path.join(d, 'done.txt')):
            if not a.partial:
                sys.exit(f'lp3_shader_pak: batch {b} is not done (tools/lp3_shaders_all.ps1); --partial packs the done ones')
            print(f'lp3_shader_pak: batch {b} not done, left out (--partial)')
            continue
        used += 1
        table = read_table(os.path.join(d, 'shader_cache_deko3d.cpp'))
        folder = a.glsl or os.path.join(d, 'glsl_opt')
        names = shared if shared is not None else glsl_names(folder)
        for h, (nums, inputs, literals) in table.items():
            name = names.get(h)
            if not name:
                sys.exit(f'lp3_shader_pak: batch {b}: shader {h:016X} has no GLSL in {folder}')
            row = (h, 4 if name.startswith('ps_') else 0, os.path.join(folder, name), nums, inputs, literals)
            old = shaders.get(h)
            if old and (old[1], old[3], old[4], old[5]) != (row[1], row[3], row[4], row[5]):
                sys.exit(f'lp3_shader_pak: shader {h:016X} is in two batches with different numbers')
            shaders.setdefault(h, row)
        if shared is None and len(names) != len(table):
            sys.exit(f'lp3_shader_pak: batch {b}: {len(names)} GLSL files for {len(table)} table entries')
    rows = [shaders[h] for h in sorted(shaders)]
    if a.limit:  # a test package: every len/limit-th shader, so both stages are in it
        rows = rows[::max(1, len(rows) // a.limit)][:a.limit]
        a.partial = True
    print(f'lp3_shader_pak: {len(rows)} shaders from {used} of {len(batches)} batches '
          f'({sum(1 for r in rows if r[1] == 0)} vertex, {sum(1 for r in rows if r[1] == 4)} pixel)')
    if a.expect and len(rows) != a.expect:
        sys.exit(f'lp3_shader_pak: {len(rows)} shaders, --expect {a.expect}')
    # Without --expect: as many as tools/lp3_shaders_all.ps1's dump has (a batch folder not made yet is not "not done").
    dump = os.path.join(ROOT, 'out', 'renut_shader_dump_all')
    if not a.expect and not a.partial and os.path.isdir(dump):
        n = sum(1 for f in os.listdir(dump) if re.fullmatch(r'(vs|ps)_[0-9A-Fa-f]{16}\.bin', f))
        if n != len(rows):
            sys.exit(f'lp3_shader_pak: {len(rows)} shaders in the batches, {n} in {dump}: not all translated yet '
                     '(--partial packs what there is)')
    return rows


def check_table(rows, path):
    other = read_table(path)
    same = 0
    for h, _, _, nums, inputs, literals in rows:
        if h in other:
            if other[h] != (nums, inputs, literals):
                sys.exit(f'lp3_shader_pak: shader {h:016X} has other numbers in {path} (the NRO would differ)')
            same += 1
    print(f'lp3_shader_pak: --check-table: {same} shaders also in {path}, all with the same numbers; '
          f'{len(other) - same} of its {len(other)} are not in the batches')


def part_name(out, k):
    return out if k == 0 else out + str(k)


def build(a, rows):
    t0 = time.time()
    step = max(1, len(rows) // a.dict_samples)
    samples = [open(r[2], 'rb').read() for r in rows[::step][:a.dict_samples]]
    dictionary = zstandard.train_dictionary(a.dict_size, samples, threads=a.jobs).as_bytes()
    del samples
    print(f'lp3_shader_pak: dictionary {len(dictionary) >> 10} KB from {len(rows[::step][:a.dict_samples])} samples '
          f'({time.time() - t0:.0f} s)')
    count = len(rows)
    dict_off = HEADER.size
    index_off = dict_off + len(dictionary)
    index_off += -index_off % 8
    data_off = index_off + INDEX.size * count
    data_off += -data_off % 8
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    files = [open(part_name(a.out, 0) + '.tmp', 'wb')]
    files[0].write(b'\0' * data_off)
    at = data_off
    index = []
    expected = {}
    totals = dict(inputs=0, literals=0, max_inputs=0, max_literals=0, glsl=0)
    with multiprocessing.Pool(a.jobs, _init_worker, (dictionary, a.level)) as pool:
        for i, (row, (size, sha, mask, frame)) in enumerate(
                zip(rows, pool.imap(_compress, [r[2] for r in rows], chunksize=32))):
            h, stage, _, nums, inputs, literals = row
            rec = bytearray(RECORD.pack(b'LP3R', len(frame), h, *nums[:19], len(inputs), len(literals), nums[19], *mask))
            for v in inputs:
                rec += INPUT.pack(*v)
            for v in literals:
                rec += LITERAL.pack(*v)
            rec += frame
            check_caps(h, len(rec), size)  # review 4: the reader's per-entry caps
            pad = -len(rec) % 8
            if PART_HEADER.size + len(rec) + pad > a.part_limit:
                sys.exit(f'lp3_shader_pak: shader {h:016X}: a record of {len(rec)} bytes passes --part-limit')
            if at + len(rec) + pad > a.part_limit:  # review 3: with its padding
                files.append(open(part_name(a.out, len(files)) + '.tmp', 'wb'))
                files[-1].write(b'\0' * PART_HEADER.size)
                at = PART_HEADER.size
            files[-1].write(rec)
            files[-1].write(b'\0' * pad)
            index.append(INDEX.pack(h, at, len(rec), size, len(files) - 1, stage, 0))
            at += len(rec) + pad
            expected[h] = (sha, stage, nums, inputs, literals, mask)
            totals['inputs'] += len(inputs)
            totals['literals'] += len(literals)
            totals['max_inputs'] = max(totals['max_inputs'], len(inputs))
            totals['max_literals'] = max(totals['max_literals'], len(literals))
            totals['glsl'] += size
            if (i + 1) % 10000 == 0:
                print(f'lp3_shader_pak: {i + 1} of {count} ({time.time() - t0:.0f} s)', flush=True)
    if not 0 < count <= MAX_COUNT or len(files) > MAX_PARTS or len(dictionary) > MAX_DICT:  # review 4: OpenPak's caps
        sys.exit(f'lp3_shader_pak: {count} shaders, {len(files)} parts, a {len(dictionary)}-byte dictionary: past the '
                 'NRO\'s caps (raise --part-limit for fewer parts)')
    index_bytes = b''.join(index)
    pak_id =struct.unpack('<I', hashlib.sha256(index_bytes).digest()[:4])[0]
    f0 = files[0]
    f0.seek(0)
    f0.write(HEADER.pack(b'LP3P', 1, count, len(files), dict_off, len(dictionary), index_off, INDEX.size, data_off,
                         pak_id, totals['inputs'], totals['literals'], totals['max_inputs'], totals['max_literals'],
                         LAYOUT, 0, PAK_TAG, totals['glsl'], 0))
    f0.seek(dict_off)
    f0.write(dictionary)
    f0.seek(index_off)
    f0.write(index_bytes)
    for k, f in enumerate(files):
        if k:
            f.seek(0)
            f.write(PART_HEADER.pack(b'LP3D', 1, k, pak_id))
        f.seek(0, 2)
        size = f.tell()
        f.close()
        if size > a.part_limit or size > FAT32_MAX:
            sys.exit(f'lp3_shader_pak: part {k} is {size} bytes: past --part-limit or FAT32\'s 4 GiB')
    # Whole: into place, and any older part this package does not have removed (the NRO stops at 'parts').
    for k in range(len(files)):
        os.replace(part_name(a.out, k) + '.tmp', part_name(a.out, k))
    k = len(files)
    while os.path.isfile(part_name(a.out, k)):
        os.remove(part_name(a.out, k))
        print(f'lp3_shader_pak: removed the older {part_name(a.out, k)}')
        k += 1
    print(f'lp3_shader_pak: written in {time.time() - t0:.0f} s')
    return expected


def verify(path, expected=None):
    """Every record read back; with 'expected' (hash -> (sha1, stage, numbers, inputs, literals, mask)) each is compared
    with its source too. Returns the summary's figures."""
    t0 = time.time()
    f0 = open(path, 'rb')
    head = HEADER.unpack(f0.read(HEADER.size))
    (magic, version, count, parts, dict_off, dict_size, index_off, entry_size, data_off, pak_id, total_inputs,
     total_literals, max_inputs, max_literals, layout, _, tag, glsl_bytes, _) = head
    if magic != b'LP3P' or version != 1 or tag != PAK_TAG or layout != LAYOUT or entry_size != INDEX.size:
        sys.exit(f'lp3_shader_pak: verify: {path}: not this tool\'s package ({magic}, {version}, {tag}, {layout})')
    if not 0 < count <= MAX_COUNT or not 0 < parts <= MAX_PARTS or dict_size > MAX_DICT:  # review 4: OpenPak's caps
        sys.exit(f'lp3_shader_pak: verify: {count} shaders, {parts} parts, a {dict_size}-byte dictionary: past the NRO\'s caps')
    f0.seek(dict_off)
    dictionary = f0.read(dict_size)
    f0.seek(index_off)
    index_bytes = f0.read(INDEX.size * count)
    if struct.unpack('<I', hashlib.sha256(index_bytes).digest()[:4])[0] != pak_id:
        sys.exit('lp3_shader_pak: verify: the index does not match its pakId')
    files = [f0]
    sizes = [os.path.getsize(path)]
    for k in range(1, parts):
        f = open(part_name(path, k), 'rb')
        if PART_HEADER.unpack(f.read(PART_HEADER.size)) != (b'LP3D', 1, k, pak_id):
            sys.exit(f'lp3_shader_pak: verify: part {k} is not this package\'s')
        files.append(f)
        sizes.append(os.path.getsize(part_name(path, k)))
    if any(s > FAT32_MAX for s in sizes):
        sys.exit('lp3_shader_pak: verify: a part passes 4 GiB (FAT32)')
    dctx = zstandard.ZstdDecompressor(dict_data=zstandard.ZstdCompressionDict(dictionary))
    last = -1
    n_inputs = n_literals = glsl = biggest = 0
    seen = set()
    for i in range(count):
        h, off, size, gsize, part, stage, flags = INDEX.unpack_from(index_bytes, i * INDEX.size)
        if h <= last or part >= parts or off % 8 or off + size > sizes[part] or flags or stage not in (0, 4):
            sys.exit(f'lp3_shader_pak: verify: index entry {i} ({h:016X}) is not sound')
        check_caps(h, size, gsize, 'lp3_shader_pak: verify')  # review 4
        if part == 0 and off < data_off:
            sys.exit(f'lp3_shader_pak: verify: index entry {i} points into the header')
        last = h
        files[part].seek(off)
        rec = files[part].read(size)
        r = RECORD.unpack_from(rec)
        if r[0] != b'LP3R' or r[2] != h:
            sys.exit(f'lp3_shader_pak: verify: record {h:016X} has no head')
        # r: magic, frame size, hash, 3 masks, memExportConstants[8], floatConstants[8] (r[3:22]), vertexInputCount,
        # literalCount, shaderFlags (r[22:25]), boolMask[8] (r[25:33])
        frame_size, vi_n, lit_n = r[1], r[22], r[23]
        nums = r[3:22] + (r[24],)
        mask = list(r[25:33])
        frame_at = RECORD.size + INPUT.size * vi_n + LITERAL.size * lit_n
        if frame_at + frame_size != size or vi_n > max_inputs or lit_n > max_literals:
            sys.exit(f'lp3_shader_pak: verify: record {h:016X} has the wrong sizes')
        inputs = tuple(INPUT.unpack_from(rec, RECORD.size + INPUT.size * j) for j in range(vi_n))
        literals = tuple(LITERAL.unpack_from(rec, RECORD.size + INPUT.size * vi_n + LITERAL.size * j)
                         for j in range(lit_n))
        text = dctx.decompress(rec[frame_at:])
        if len(text) != gsize or bool_mask(text) != mask:
            sys.exit(f'lp3_shader_pak: verify: shader {h:016X}\'s GLSL does not unpack to its record')
        if expected is not None:
            e = expected.get(h)
            if not e or (hashlib.sha1(text).digest(), stage, tuple(nums), inputs, literals, mask) != \
                    (e[0], e[1], tuple(e[2]), tuple(map(tuple, e[3])), tuple(map(tuple, e[4])), e[5]):
                sys.exit(f'lp3_shader_pak: verify: shader {h:016X} differs from its source')
            seen.add(h)
        n_inputs += vi_n
        n_literals += lit_n
        glsl += gsize
        biggest = max(biggest, size)
    if (n_inputs, n_literals, glsl) != (total_inputs, total_literals, glsl_bytes):
        sys.exit('lp3_shader_pak: verify: the header\'s totals disagree with the records')
    if expected is not None and len(seen) != len(expected):
        sys.exit(f'lp3_shader_pak: verify: {len(expected) - len(seen)} shaders packed are not in the index')
    for f in files:
        f.close()
    print(f'lp3_shader_pak: verify: {count} shaders read back and unpacked'
          f'{", each equal to its source" if expected is not None else ""} ({time.time() - t0:.0f} s)')
    return dict(count=count, parts=parts, sizes=sizes, dict_size=dict_size, glsl=glsl, inputs=n_inputs,
                literals=n_literals, max_inputs=max_inputs, max_literals=max_literals, biggest=biggest)


def summary(path, s):
    data = sum(s['sizes'])
    index_kb = (INDEX.size * s['count']) >> 10
    # The NRO's memory with the defaults (lp3_renut_shader_pak_max_loaded 16384, _cache_kb 8192): the index and the
    # dictionary at start, room for the loaded shaders' inputs and literals (twice the average), the frames' budget.
    loaded = min(16384, s['count'])
    room = lambda total, size: min(total, loaded * 2 * -(-total // s['count'])) * size
    room_kb = (room(s['inputs'], INPUT.size) + room(s['literals'], LITERAL.size)) >> 10
    print(f'lp3_shader_pak: SUMMARY {path}: {s["count"]} shaders in {s["parts"]} part(s) '
          f'({", ".join(f"{x / 2**20:.1f} MB" for x in s["sizes"])}; FAT32 limit 4096 MB a file), '
          f'{s["glsl"] / 2**20:.0f} MB of GLSL -> {data / 2**20:.1f} MB ({100 * data / max(1, s["glsl"]):.1f} %), '
          f'average record {data // max(1, s["count"])} bytes, biggest {s["biggest"]}; '
          f'{s["inputs"]} vertex inputs (at most {s["max_inputs"]} a shader), {s["literals"]} literals (at most '
          f'{s["max_literals"]}); NRO memory with the default keys: index {index_kb} KB + dictionary '
          f'{s["dict_size"] >> 10} KB at start, room for inputs and literals {room_kb} KB, about 200 bytes a loaded '
          f'shader, compressed GLSL up to 16384 KB pinned until first use + 8192 KB after')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--batches', default=os.path.join(ROOT, 'out', 'shaders_all_batches'))
    ap.add_argument('--glsl', help='one folder with every <vs|ps>_<HASH>.glsl instead of each batch\'s glsl_opt')
    ap.add_argument('--out', default=os.path.join(ROOT, 'out', 'shader_pak', 'shaders_all.pak'))
    ap.add_argument('--level', type=int, default=19)
    ap.add_argument('--dict-size', type=int, default=131072)
    ap.add_argument('--dict-samples', type=int, default=4000)
    ap.add_argument('--jobs', type=int, default=int(os.environ.get('FILA_JOBS') or 4))
    ap.add_argument('--expect', type=int, default=0, help='fail unless exactly this many shaders are packed')
    ap.add_argument('--partial', action='store_true', help='pack the done batches, leave out the others')
    ap.add_argument('--part-limit', type=int, default=4_000_000_000,
                    help='largest part file in bytes (FAT32 holds 4294967295 at most); a new part starts past it')
    ap.add_argument('--check-table', help='another layout 7 table: its shaders in the batches must have the same numbers')
    ap.add_argument('--verify', metavar='PAK', help='only read back and check this package')
    ap.add_argument('--limit', type=int, default=0, help='a test package of this many shaders (spread over the hashes)')
    a = ap.parse_args()
    if a.part_limit > FAT32_MAX or a.part_limit < (1 << 20):
        sys.exit('lp3_shader_pak: --part-limit must be between 1 MB and 4294967295')
    if a.verify:
        summary(a.verify, verify(a.verify))
        return
    a.jobs = max(1, a.jobs)
    rows = gather(a)
    if a.check_table:
        check_table(rows, a.check_table)
    expected = build(a, rows)
    summary(a.out, verify(a.out, expected))


if __name__ == '__main__':
    main()
