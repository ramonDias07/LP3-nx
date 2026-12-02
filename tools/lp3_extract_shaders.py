#!/usr/bin/env python3
"""lp3-nx (2026-11-26): every Xbox 360 shader container Lost Planet 3's data files hold, written as
{vs,ps}_<xxh3_64 of the container>.bin (the name Renut's renderer looks shaders up by: XXH3_64 of the whole container,
virtualSize + physicalSize bytes, as D3DDevice_Create{Vertex,Pixel}Shader receives it; shader_library.cpp
HashShaderContainer and CaptureMissingShader), so the shader package no longer depends on what a play-through met.

Where the game keeps them (Unreal Engine 3, package version 860, licensee 97, big-endian):
  - CookedXbox360/*.xxx: 941 packages compressed by chunks (summary's CompressedChunks, each a 0x9E2A83C1 chunk of
    128 KiB LZX blocks) and 28 fully compressed ones (the file is one such chunk; the package inside is plain). Each
    package that draws has one export of class ShaderCache (SeekFreeShaderCache);
  - CookedXbox360/GlobalShaderCache-Xbox360.bin ("GSMB"): the global shaders, not compressed as a file.
  In both, no shader's code is stored plain: the cache starts with the compressed code, a map
    shader type -> { shader id (16 bytes) -> (u16 chunk, u32 offset, u16 length) ; chunks[] }
  where a chunk is <u32 uncompressed size> <u32 stored size> <one XMemCompress LZX stream> and holds containers one
  after the other, up to 32 KiB of them (one LZX frame) in all but 83 chunks of the game (the stored size counts
  9 bytes after the stream: 5 zeros and 4 not initialised).
  The shader records after the map have empty code arrays.
  - the executable: containers stored whole in the image (--image, the decrypted image the code generator dumps).
  Video, audio, the texture file caches (.tfc) and the disc's $SystemUpdate folder (the console's dashboard, with
  shaders of its own) are not read.

Three searches, their results joined, so a layout this parser does not know cannot hide shaders:
  1. structure: the ShaderCache exports (package tables) and the GSMB file, parsed; each shader's (offset, length)
     must be a container of that length;
  2. pattern: every decompressed file is searched for the chunk header (..uncompressed size, stored size, FF, the same
     size) whatever holds it; each hit must decompress and be containers from end to end;
  3. plain: the container magic (0x102A11xx) at any byte, header checked as tools/renut_shader_dump.py does.

LZX: tools/lp3_lzx.c on the SDK's libmspack, built here to out/tools/lp3_lzx.dll (usogeral's llvm-mingw, --cc) when
it is missing or older than its source. XMemCompress's LZX has no padding byte after an uncompressed block of odd
length, which libmspack's lzxd steps over: the build uses a copy of lzxd.c with that skip taken out (lp3_lzx.c).

  python -I tools/lp3_extract_shaders.py [--game <game_root>] [--dump out/renut_shader_dump] [--out <folder>]
                                         [--image out/renut_image.bin] [--jobs N]
Writes only the shaders the dump lacks, to --out (never to the dump), with <out>/index.tsv (every shader found: name,
bytes, whether the dump has it, number of files that hold it, one of them) and <out>/files.tsv (each file's counts);
--membership adds <out>/membership.tsv (each file's shaders, to build a package for some levels only). Prints a
summary. Reads the game files, changes none.
"""
import argparse
import bisect
import ctypes
import multiprocessing
import os
import re
import struct
import subprocess
import sys
import time

import xxhash

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.dirname(ROOT)
PACKAGE_TAG = 0x9E2A83C1
LZX_WINDOW_BITS = 17  # XMemCompress's default context, what UE3 uses
# Not read: video, audio banks and streams, and the texture file caches (compressed mip chunks, no shader code).
SKIPPED_EXTENSIONS = {'.bik', '.wmv', '.bnk', '.stm', '.tfc'}
# Not read either: the console's system update on the disc. Its executables hold the dashboard's shaders (863
# containers stored plain), which the game never creates.
SKIPPED_FOLDERS = {'$systemupdate'}
NAME = re.compile(r'(vs|ps)_([0-9a-f]{16})\.bin')
MAGIC = re.compile(rb'\x10\x2a\x11')
# <u32 uncompressed size < 0x8000> <u32 stored size < 0x10000> FF <u16 the same uncompressed size>
CHUNK = re.compile(rb'\x00\x00([\x00-\x7f].)\x00\x00..\xff\1', re.S)

USOGERAL = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(WORK))), 'usogeral')
DEFAULT_CC = os.path.join(USOGERAL, 'compilacao', 'llvm', 'llvm-mingw-20261020-ucrt-x86_64', 'bin',
                          'x86_64-w64-mingw32-clang.exe')
PADDING_SKIP = '(lzx->block_length & 1))'

g_lzx = None


def build_lzx_dll(dll, cc):
    """out/tools/lp3_lzx.dll from tools/lp3_lzx.c and a copy of the SDK's lzxd.c without the padding skip."""
    source = os.path.join(ROOT, 'tools', 'lp3_lzx.c')
    mspack = os.path.join(ROOT, 'sdk', 'thirdparty', 'libmspack', 'cabextract', 'mspack')
    if os.path.isfile(dll) and os.path.getmtime(dll) >= os.path.getmtime(source):
        return
    if not os.path.isfile(cc):
        sys.exit('lp3_extract_shaders: no C compiler at %s to build %s (--cc)' % (cc, dll))
    with open(os.path.join(mspack, 'lzxd.c'), encoding='latin-1', newline='') as f:
        lzxd = f.read()
    if lzxd.count(PADDING_SKIP) != 1:
        sys.exit("lp3_extract_shaders: the SDK's lzxd.c is not the one this tool knows (padding skip not found)")
    os.makedirs(os.path.dirname(dll), exist_ok=True)
    patched = os.path.join(os.path.dirname(dll), 'lp3_lzxd_xmem.c')
    with open(patched, 'w', encoding='latin-1', newline='') as f:
        f.write("/* lp3-nx: made by tools/lp3_extract_shaders.py from the SDK's lzxd.c; see tools/lp3_lzx.c. */\n"
                + lzxd.replace(PADDING_SKIP, '(lzx->block_length & 1) && 0 /* XMemCompress: no padding */)'))
    run = subprocess.run([cc, '-O2', '-shared', '-w', '-I' + mspack, source, patched, '-o', dll],
                         capture_output=True, text=True)
    if run.returncode or not os.path.isfile(dll):
        sys.exit('lp3_extract_shaders: building %s failed\n%s' % (dll, run.stderr[-2000:]))


def init_worker(dll):
    global g_lzx
    lib = ctypes.CDLL(dll)
    g_lzx = lib.lp3_lzx_decompress
    g_lzx.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int]
    g_lzx.restype = ctypes.c_int


class Malformed(Exception):
    pass


def lzx(data, size):
    out = ctypes.create_string_buffer(size)
    err = g_lzx(data, len(data), out, size, LZX_WINDOW_BITS)
    if err:
        raise Malformed('LZX error %d' % err)
    return out.raw


def compressed_chunk(data, off):
    """One UE3 compressed chunk: tag, block size, compressed size, uncompressed size, the blocks' sizes, the blocks."""
    if off + 16 > len(data):
        raise Malformed('chunk header past the end')
    tag, block, csize, usize = struct.unpack_from('>IIII', data, off)
    if tag != PACKAGE_TAG or not 0 < block <= 0x100000:
        raise Malformed('not a compressed chunk at 0x%X' % off)
    count = (usize + block - 1) // block
    pos = off + 16 + 8 * count
    if pos > len(data):
        raise Malformed('block table past the end')
    out = []
    for i in range(count):
        c, u = struct.unpack_from('>II', data, off + 16 + 8 * i)
        if pos + c > len(data):
            raise Malformed('block past the end')
        out.append(lzx(data[pos:pos + c], u))
        pos += c
    return b''.join(out)


class Package:
    """The tables of a decompressed package this tool needs."""

    def __init__(self, data):
        self.data = data
        pos = 12
        n, = struct.unpack_from('>i', data, pos)
        pos += 4 + (n if n >= 0 else -2 * n)
        self.flags, = struct.unpack_from('>I', data, pos)
        (self.name_count, self.name_offset, self.export_count, self.export_offset, self.import_count,
         self.import_offset) = struct.unpack_from('>6I', data, pos + 4)
        pos += 4 + 44 + 16  # counts and offsets, depends, import/export guids, thumbnails; the package's guid
        generations, = struct.unpack_from('>I', data, pos)
        pos += 4 + 12 * generations
        _engine, _cooker, self.compression, chunks = struct.unpack_from('>4I', data, pos)
        pos += 16
        if chunks > 0x10000:
            raise Malformed('package summary not understood')
        self.chunks = [struct.unpack_from('>4I', data, pos + 16 * i) for i in range(chunks)]

    def decompressed(self):
        if not self.chunks:
            return self.data
        out = bytearray(max(uo + us for uo, us, _co, _cs in self.chunks))
        first = min(uo for uo, _us, _co, _cs in self.chunks)
        out[:first] = self.data[:first]
        for uo, us, co, _cs in self.chunks:
            block = compressed_chunk(self.data, co)
            if len(block) != us:
                raise Malformed('chunk of %d bytes, %d expected' % (len(block), us))
            out[uo:uo + us] = block
        return bytes(out)

    def shader_caches(self):
        """(offset, size) of each export of class ShaderCache."""
        data = self.data
        names = []
        pos = self.name_offset
        for _ in range(self.name_count):
            n, = struct.unpack_from('>i', data, pos)
            pos += 4
            if n >= 0:
                names.append(data[pos:pos + n - 1].decode('latin-1'))
                pos += n
            else:
                names.append(data[pos:pos - 2 * n - 2].decode('utf-16-be', 'replace'))
                pos -= 2 * n
            pos += 8  # flags
        self.names = names
        imports = [names[struct.unpack_from('>i', data, self.import_offset + 28 * i + 20)[0]]
                   for i in range(self.import_count)]
        found = []
        pos = self.export_offset
        for _ in range(self.export_count):
            cls, _sup, _outer, _name, _number, _arch, _flags, size, off, _eflags, gens = struct.unpack_from(
                '>iiiiiiQiiIi', data, pos)
            if not 0 <= gens < 64:
                raise Malformed('export table not understood')
            pos += 48 + 4 * gens + 20
            if cls < 0 and imports[-cls - 1] == 'ShaderCache':
                found.append((off, size))
        return found


def container_size(data, off):
    """Size of the shader container at off (header checked as renut_shader_dump.py's find_shader_headers), or 0."""
    if off + 0x24 > len(data) or data[off:off + 3] != b'\x10\x2a\x11':
        return 0
    virt, phys = struct.unpack_from('>II', data, off + 4)
    ct, dt, so = struct.unpack_from('>III', data, off + 0x10)
    if not (0x24 <= virt < 0x10000 and 0 < phys < 0x100000 and off + virt + phys <= len(data)):
        return 0
    if ct >= virt or dt >= virt or not 0x24 <= so < virt - 8:
        return 0
    poff, psize = struct.unpack_from('>II', data, off + so)
    if poff + psize != phys:
        return 0
    return virt + phys


class Scan:
    def __init__(self):
        self.shaders = {}  # name -> container
        self.stats = dict(containers=0, plain=0, chunks_structure=0, chunks_pattern=0, chunks_both=0, chunks_long=0,
                          caches=0, records=0, bytes=0)
        self.errors = []

    def add(self, blob):
        name = '%s_%s.bin' % ('vs' if blob[3] & 1 else 'ps', xxhash.xxh3_64_hexdigest(blob))
        self.shaders.setdefault(name, blob)
        self.stats['containers'] += 1

    def chunk(self, data, off, where):
        """The code chunk at off: decompressed, and every container in it kept. Returns the plain bytes, or None."""
        usize, stored = struct.unpack_from('>II', data, off)
        if not 0x24 <= usize < 0x100000 or not 7 <= stored < 0x100000 or off + 8 + stored > len(data):
            return None
        try:
            plain = lzx(data[off + 8:off + 8 + stored], usize)
        except Malformed:
            return None
        pos = 0
        blobs = []
        while pos < usize:
            size = container_size(plain, pos)
            if not size:
                return None
            blobs.append(plain[pos:pos + size])
            pos += size
        for blob in blobs:
            self.add(blob)
        return plain

    def cache(self, data, pos, end, key_size, where):
        """The compressed code map at pos. Returns the chunks' offsets."""
        count, = struct.unpack_from('>I', data, pos)
        pos += 4
        if count > 0x10000:
            raise Malformed('%s: shader cache not understood' % where)
        offsets = set()
        for _ in range(count):
            if key_size:
                pos += key_size  # the shader type's name (an index)
            else:
                n, = struct.unpack_from('>i', data, pos)  # the shader type's name (a string)
                if not 0 < n < 0x400:
                    raise Malformed('%s: shader type name not understood' % where)
                pos += 4 + n
            records, = struct.unpack_from('>I', data, pos)
            pos += 4
            if pos + 24 * records + 4 > end:
                raise Malformed('%s: shader records past the end' % where)
            infos = [struct.unpack_from('>HIH', data, pos + 24 * i + 16) for i in range(records)]
            pos += 24 * records
            chunks, = struct.unpack_from('>I', data, pos)
            pos += 4
            plains = []
            for _ in range(chunks):
                if pos + 8 > end:
                    raise Malformed('%s: code chunks past the end' % where)
                stored, = struct.unpack_from('>I', data, pos + 4)
                plain = self.chunk(data, pos, where)
                if plain is None:
                    self.errors.append('%s: code chunk at 0x%X does not decode to shader containers' % (where, pos))
                else:
                    offsets.add(pos)
                plains.append(plain)
                pos += 8 + stored
            for index, offset, length in infos:
                plain = plains[index] if index < len(plains) else None
                if plain is None or container_size(plain, offset) != length:
                    self.errors.append('%s: shader record (chunk %d, offset %d, length %d) is not a container'
                                       % (where, index, offset, length))
            self.stats['records'] += records
        self.stats['caches'] += 1
        return offsets

    def data(self, data, where, package=None):
        self.stats['bytes'] += len(data)
        structure = set()
        try:
            if package is not None:
                for off, size in package.shader_caches():
                    # NetIndex, the property list's end ("None"), an int (10 in every cache), the platform
                    # (2 = Xbox 360), then the compressed code map with the types' names as 4-byte indices.
                    none, _zero, _unknown, platform = struct.unpack_from('>IIIB', data, off + 4)
                    if none >= len(package.names) or package.names[none] != 'None' or platform != 2:
                        raise Malformed('%s: ShaderCache export not understood' % where)
                    structure |= self.cache(data, off + 17, off + size, 4, where)
            elif data[:4] == b'GSMB':
                structure |= self.cache(data, 13, len(data), 0, where)
        except (Malformed, struct.error, IndexError) as e:
            self.errors.append('%s: %s' % (where, e))
        pattern = set()
        spans = []
        for m in CHUNK.finditer(data):
            off = m.start()
            stored, = struct.unpack_from('>I', data, off + 4)
            csize, = struct.unpack_from('>H', data, off + 11)
            if stored != csize + 14:
                continue
            if off in structure or self.chunk(data, off, where) is not None:
                pattern.add(off)
        for off in structure | pattern:
            spans.append((off, off + 8 + struct.unpack_from('>I', data, off + 4)[0]))
        self.stats['chunks_structure'] += len(structure)
        self.stats['chunks_pattern'] += len(pattern)
        self.stats['chunks_both'] += len(structure & pattern)
        # Chunks the pattern cannot see: longer than one LZX frame (32 KiB), so without the FF frame header.
        self.stats['chunks_long'] += sum(struct.unpack_from('>I', data, off)[0] >= 0x8000
                                         for off in structure - pattern)
        # Plain containers. Not the ones inside a code chunk's stream (LZX stores what it cannot shrink as it is, so
        # a container's first bytes can show there, cut short by the stream's own structure).
        spans.sort()
        starts = [s for s, _e in spans]
        for m in MAGIC.finditer(data):
            off = m.start()
            i = bisect.bisect_right(starts, off) - 1
            if i >= 0 and off < spans[i][1]:
                continue
            size = container_size(data, off)
            if size:
                self.add(data[off:off + size])
                self.stats['plain'] += 1

def scan_file(args):
    path, where = args
    scan = Scan()
    try:
        with open(path, 'rb') as f:
            data = f.read()
        package = None
        if len(data) >= 16 and struct.unpack_from('>I', data, 0)[0] == PACKAGE_TAG:
            if struct.unpack_from('>I', data, 4)[0] == 0x20000:  # fully compressed: the file is one chunk
                data = compressed_chunk(data, 0)
            if struct.unpack_from('>I', data, 0)[0] == PACKAGE_TAG:
                package = Package(data)
                data = package.decompressed()
                package.data = data
        scan.data(data, where, package)
    except (Malformed, struct.error, IndexError, OSError) as e:
        scan.errors.append('%s: %s' % (where, e))
    return where, scan.shaders, scan.stats, scan.errors


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--game', default=os.path.join(WORK, 'game_root'), help='the extracted game (read only)')
    ap.add_argument('--image', default=os.path.join(ROOT, 'out', 'renut_image.bin'),
                    help="the executable's decrypted image (codegen.ps1 writes it); skipped if absent")
    ap.add_argument('--dump', default=os.path.join(ROOT, 'out', 'renut_shader_dump'),
                    help='the shader dump the build translates (read only)')
    ap.add_argument('--out', default=os.path.join(WORK, 'diagnostico', 'shaders-extraidos'),
                    help='where the shaders the dump lacks are written')
    ap.add_argument('--captures', nargs='*', default=[],
                    help='folders of console captures: each file is compared byte by byte with the extracted one')
    ap.add_argument('--lzx-dll', default=os.path.join(ROOT, 'out', 'tools', 'lp3_lzx.dll'))
    ap.add_argument('--cc', default=DEFAULT_CC, help='the clang that builds the LZX DLL when needed')
    ap.add_argument('--jobs', type=int, default=1)
    ap.add_argument('--membership', action='store_true', help="write <out>/membership.tsv (each file's shaders)")
    ap.add_argument('--match', default='', help='only the files with this text in their path (to test)')
    ap.add_argument('--list-missing', action='store_true', help='name the dump files the game files do not hold')
    a = ap.parse_args()
    build_lzx_dll(a.lzx_dll, a.cc)
    if os.path.abspath(a.out) == os.path.abspath(a.dump):
        sys.exit('lp3_extract_shaders: --out must not be the dump folder')
    start = time.time()

    files = []
    skipped = 0
    skipped_system = 0
    for folder, dirs, names in os.walk(a.game):
        system = [d for d in dirs if d.lower() in SKIPPED_FOLDERS]
        for d in system:
            dirs.remove(d)
            skipped_system += sum(len(n) for _f, _d, n in os.walk(os.path.join(folder, d)))
        for name in names:
            path = os.path.join(folder, name)
            if a.match.lower() not in path.lower():
                continue
            if os.path.splitext(name)[1].lower() in SKIPPED_EXTENSIONS:
                skipped += 1
                continue
            files.append((path, os.path.relpath(path, a.game)))
    if os.path.isfile(a.image) and a.match.lower() in a.image.lower():
        files.append((a.image, '<image> ' + os.path.basename(a.image)))
    if not files:
        sys.exit('lp3_extract_shaders: no files under %s' % a.game)
    files.sort(key=lambda f: -os.path.getsize(f[0]))

    shaders = {}  # name -> container
    holders = {}  # name -> [number of files, one of them]
    totals = {}
    per_file = []
    errors = []
    with multiprocessing.Pool(max(1, a.jobs), init_worker, (a.lzx_dll,)) as pool:
        for where, found, stats, errs in pool.imap_unordered(scan_file, files, chunksize=4):
            for name, blob in found.items():
                shaders.setdefault(name, blob)
                holder = holders.setdefault(name, [0, where])
                holder[0] += 1
            for key, value in stats.items():
                totals[key] = totals.get(key, 0) + value
            per_file.append((where, stats, sorted(found)))
            errors += errs

    dump = {n for n in os.listdir(a.dump) if NAME.fullmatch(n)} if os.path.isdir(a.dump) else set()
    in_dump = sorted(n for n in shaders if n in dump)
    new = sorted(n for n in shaders if n not in dump)
    differing = 0
    for name in in_dump:
        with open(os.path.join(a.dump, name), 'rb') as f:
            differing += f.read() != shaders[name]
    os.makedirs(a.out, exist_ok=True)
    stale = [n for n in os.listdir(a.out) if NAME.fullmatch(n) and n not in new]
    for name in stale:
        os.remove(os.path.join(a.out, name))
    for name in new:
        with open(os.path.join(a.out, name), 'wb') as f:
            f.write(shaders[name])
    with open(os.path.join(a.out, 'index.tsv'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('name\tbytes\tin_dump\tfiles\tone_file\n')
        for name in sorted(shaders):
            f.write('%s\t%d\t%d\t%d\t%s\n' % (name, len(shaders[name]), name in dump, holders[name][0],
                                              holders[name][1]))
    per_file.sort(key=lambda row: row[0].lower())
    columns = ('bytes', 'caches', 'records', 'chunks_structure', 'chunks_pattern', 'chunks_long', 'containers', 'plain')
    with open(os.path.join(a.out, 'files.tsv'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('file\t%s\tunique\tnot_in_dump\n' % '\t'.join(columns))
        for where, stats, names in per_file:
            f.write('%s\t%s\t%d\t%d\n' % (where, '\t'.join(str(stats[c]) for c in columns), len(names),
                                          sum(n not in dump for n in names)))
    if a.membership:
        with open(os.path.join(a.out, 'membership.tsv'), 'w', encoding='utf-8', newline='\n') as f:
            for where, _stats, names in per_file:
                if names:
                    f.write('%s\t%s\n' % (where, ' '.join(n[:-4] for n in names)))

    vs = sum(n.startswith('vs') for n in shaders)
    print('lp3_extract_shaders: %d files scanned (%d media and texture-cache files and %d system update files not '
          'read), %.1f MiB decompressed' % (len(files), skipped, skipped_system, totals['bytes'] / 1048576))
    print('  shader caches parsed: %d (%d shader records); code chunks: %d by structure, %d by pattern, %d by both '
          '(%d longer than one LZX frame, which the pattern does not cover)'
          % (totals['caches'], totals['records'], totals['chunks_structure'], totals['chunks_pattern'],
             totals['chunks_both'], totals['chunks_long']))
    print('  containers found: %d (%d of them stored plain); unique shaders: %d (%d vertex, %d pixel), %.1f MiB'
          % (totals['containers'], totals['plain'], len(shaders), vs, len(shaders) - vs,
             sum(map(len, shaders.values())) / 1048576))
    print('  already in the dump: %d; new: %d (%d vertex, %d pixel), %.1f MiB, written to %s'
          % (len(in_dump), len(new), sum(n.startswith('vs') for n in new), sum(n.startswith('ps') for n in new),
             sum(len(shaders[n]) for n in new) / 1048576, a.out))
    missing = sorted(dump - set(shaders))
    print('  validation: %d of the dump\'s %d shaders are in the game files (%d with other bytes); %d are not'
          % (len(in_dump), len(dump), differing, len(missing)))
    if a.list_missing:
        for name in missing:
            print('    not in the game files: %s (%d bytes)' % (name, os.path.getsize(os.path.join(a.dump, name))))
    for folder in a.captures:
        names = [n for n in os.listdir(folder) if NAME.fullmatch(n)]
        same = 0
        for name in names:
            with open(os.path.join(folder, name), 'rb') as f:
                same += name in shaders and f.read() == shaders[name]
        print('  captures: %d of %d in %s are byte-identical to an extracted container' % (same, len(names), folder))
    print('  decode errors: %d' % len(errors))
    for line in errors[:20]:
        print('    ' + line)
    if len(errors) > 20:
        print('    ... and %d more' % (len(errors) - 20))
    print('  %.0f s, %d jobs' % (time.time() - start, max(1, a.jobs)))
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
