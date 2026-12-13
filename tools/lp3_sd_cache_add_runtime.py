# lp3-nx: adds to the SD's own deko3d_shaders.bin the run-time variants named in other consoles' logs (appended as the
# console appends them; the SD's index stays valid, the console walks the new tail once and writes its index again).
#   python -I tools/lp3_sd_cache_add_runtime.py <work folder> <log> [<log> ...]
import os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
work, logs = sys.argv[1], sys.argv[2:]
sys.argv = ['x']
import lp3_switch as s
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def walk(data):
    keys, at = {}, 24
    while at + 12 <= len(data):
        key, size = struct.unpack_from('<QI', data, at)
        if at + 12 + size > len(data):
            break
        keys[key] = (at, 12 + size)
        at += 12 + size
    return keys, at

s.get(['deko3d_shaders.bin'], work)
sd = os.path.join(work, 'deko3d_shaders.bin')
new = os.path.join(work, 'new', 'deko3d_shaders.bin')
os.makedirs(os.path.dirname(new), exist_ok=True)
cmd = [sys.executable, '-I', os.path.join(ROOT, 'tools', 'deko3d_variant_cache.py'), '--glsl',
       os.path.join(ROOT, 'out', 'deko3d_shaders_all', 'glsl_opt'), '--out', new, '--jobs', os.environ.get('FILA_JOBS', '4')]
for l in logs:
    cmd += ['--runtime-log', l]
r = subprocess.run(cmd, capture_output=True, text=True)
print('\n'.join((r.stdout + r.stderr).splitlines()[-4:]))
if r.returncode:
    sys.exit('variant cache failed')
a = open(sd, 'rb').read()
b = open(new, 'rb').read()
if a[:4] != b'BDKC' or a[:24] != b[:24]:
    sys.exit(f'header differs: SD {a[:24]!r} new {b[:24]!r}')
ka, end = walk(a)
kb, _ = walk(b)
add = [k for k in kb if k not in ka]
out = bytearray(a[:end])
for k in add:
    at, n = kb[k]
    out += b[at:at + n]
print(f'SD cache: {len(ka)} records, {len(a)} bytes (whole records end at {end}); new: {len(kb)} compiled, {len(add)} added')
if not add:
    sys.exit(0)
merged = os.path.join(work, 'merged', 'deko3d_shaders.bin')
os.makedirs(os.path.dirname(merged), exist_ok=True)
open(merged, 'wb').write(out)
km, _ = walk(bytes(out))
assert len(km) == len(ka) + len(add)
s.put(merged, 'deko3d_shaders.bin')
print(f'merged cache: {len(km)} records, {len(out)} bytes')
