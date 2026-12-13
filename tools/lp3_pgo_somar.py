#!/usr/bin/env python3
r"""lp3-nx copy (2026-12-10) of XMOW's scripts/pgo_somar.py, stream prefix banjo_pgo_; pass the profile folder.
Training NRO (09/12): add new play sessions to the accumulated profile, one session at a time.

  python scripts/pgo_somar.py <folder with banjo_pgo_*.stream> [<profile folder, default T\pgo-treino>]

Lesson from lp3-nx (09/12): gcov-tool merge-stream with GCOV_PREFIX overwrites .gcda files instead of adding to them.
So each stream is unpacked alone into an empty temporary folder (merge-stream, GCOV_PREFIX = that folder), its .gcda
files are flattened (their names are unique: the object path with # separators), and only then added to the profile
with "gcov-tool merge <profile> <session> -o <new>", which sums the counts. The profile is replaced only after a
successful merge. Streams already summed are listed in <profile>\somados.txt (name, size, mtime) and skipped.
Check after each run: the .gcda count should approach the instrumented objects (logs\build-treino-gen-objs.txt) and
the total counts (pgo_summary.py) must grow.
Each session also prints GAIN: functions run for the first time and how similar the profile stayed; two sessions
in a row with <1 % new functions and >99 % similarity = training is done, build the use NRO.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

TOOL = os.path.join(os.environ.get('DEVKITPRO_WIN', 'G:/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/usogeral/devkitpro'),
                    'devkitA64/bin/aarch64-none-elf-gcov-tool.exe')


def gcda_files(folder):
    out = {}
    for base, _, names in os.walk(folder):
        for n in names:
            if n.endswith('.gcda'):
                out[n] = os.path.join(base, n)
    return out


def func_counts(folder):
    """{(gcda name, function ident): summed arc counts} of every .gcda in folder (gcc >= 12 format, lengths in bytes)."""
    out = {}
    for n in os.listdir(folder):
        if not n.endswith('.gcda'):
            continue
        b = open(os.path.join(folder, n), 'rb').read()
        o, cur = 16, None
        while o + 8 <= len(b):
            tag, ln = struct.unpack_from('<Ii', b, o)
            o += 8
            if tag == 0:
                break
            if tag == 0x01000000:
                cur = (n, struct.unpack_from('<I', b, o)[0])
                out[cur] = 0
            elif tag == 0x01a10000 and ln > 0 and cur is not None:
                out[cur] += sum(struct.unpack_from('<%dQ' % (ln // 8), b, o))
            o += max(ln, 0)
    return out


def report_gain(before, after):
    """Stop criterion (09/12): new functions run for the first time, and how much the hot/cold shape moved.
    Similarity = sum over functions of min(share before, share after); 100 % = the profile did not change."""
    ran_b = {k for k, v in before.items() if v}
    ran_a = {k for k, v in after.items() if v}
    new = len(ran_a - ran_b)
    tb, ta = float(sum(before.values()) or 1), float(sum(after.values()) or 1)
    sim = sum(min(before.get(k, 0) / tb, v / ta) for k, v in after.items()) * 100.0
    pct = 100.0 * new / max(len(ran_b), 1)
    print('  GAIN: %d functions ran for the first time (+%.2f %%; %d -> %d), profile %.2f %% the same as before'
          % (new, pct, len(ran_b), len(ran_a), sim))
    if pct < 1.0 and sim > 99.0:
        print('  GAIN: small (<1 % new and >99 % the same). Two sessions like this in a row = stop training, do the use build.')
    return pct, sim


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # ...\trabalho
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    streams = sys.argv[1]
    prof = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else os.path.join(root, 'pgo-treino')
    if not os.path.exists(TOOL):
        sys.exit('gcov-tool not found: ' + TOOL)
    os.makedirs(prof, exist_ok=True)
    record = os.path.join(prof, 'somados.txt')
    done = set()
    if os.path.exists(record):
        done = set(l.strip() for l in open(record, encoding='utf-8') if l.strip())
    files = sorted(f for f in os.listdir(streams) if f.startswith('banjo_pgo_') and f.endswith('.stream'))
    # Short temp folder at the drive root: GCOV_PREFIX is prepended to the full object path, and a long prefix
    # pushes the longest names past MAX_PATH (09/12: 22 rexruntime files lost with trabalho\temp\pgo_somar_*).
    work = tempfile.mkdtemp(prefix='pgs', dir=os.path.splitdrive(os.path.abspath(prof))[0] + os.sep)
    added = 0
    try:
        for f in files:
            path = os.path.join(streams, f)
            key = '%s %d %d' % (f, os.path.getsize(path), int(os.path.getmtime(path)))
            if key in done:
                print('  already summed: ' + f)
                continue
            sess = os.path.join(work, 'sess')
            flat = os.path.join(work, 'flat')
            for d in (sess, flat):
                shutil.rmtree(d, ignore_errors=True)
                os.makedirs(d)
            env = dict(os.environ, GCOV_PREFIX=sess, GCOV_PREFIX_STRIP='0')
            print('unpacking %s (%.1f MB)' % (f, os.path.getsize(path) / 1048576.0), flush=True)
            r = subprocess.run([TOOL, 'merge-stream', path], env=env, capture_output=True, text=True, errors='replace')
            if r.returncode or 'Cannot open' in (r.stdout + r.stderr):
                sys.stderr.write((r.stdout + r.stderr)[-2000:])
                sys.exit('merge-stream failed or lost files on ' + path + ' (profile untouched)')
            found = gcda_files(sess)
            if not found:
                sys.exit('no .gcda from ' + f)
            for n, p in found.items():
                shutil.move(p, os.path.join(flat, n))
            have = [n for n in os.listdir(prof) if n.endswith('.gcda')]
            before = func_counts(prof) if have else {}
            if not have:
                for n in os.listdir(flat):
                    shutil.copy2(os.path.join(flat, n), os.path.join(prof, n))
            else:
                new = os.path.join(work, 'new')
                shutil.rmtree(new, ignore_errors=True)
                if subprocess.run([TOOL, 'merge', '-o', new, prof, flat]).returncode:
                    sys.exit('gcov-tool merge failed for ' + f)
                merged = gcda_files(new)
                if len(merged) < len(have):
                    sys.exit('merge produced %d files, profile had %d: profile kept as it was' % (len(merged), len(have)))
                for n in have:
                    os.remove(os.path.join(prof, n))
                for n, p in merged.items():
                    shutil.move(p, os.path.join(prof, n))
            if before:
                report_gain(before, func_counts(prof))
            else:
                ran = sum(1 for v in func_counts(prof).values() if v)
                print('  GAIN: first session, %d functions ran' % ran)
            with open(record, 'a', encoding='utf-8') as out:
                out.write(key + '\n')
            added += 1
            print('  summed %s: %d .gcda in the profile' % (f, sum(1 for n in os.listdir(prof) if n.endswith('.gcda'))))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    total = sum(1 for n in os.listdir(prof) if n.endswith('.gcda'))
    print('%d new session(s); profile %s has %d .gcda' % (added, prof, total))
    if added:
        subprocess.run([sys.executable, os.path.join(root, 'tools', 'pgo_summary.py'), prof, str(len(done) + added)])


if __name__ == '__main__':
    main()
