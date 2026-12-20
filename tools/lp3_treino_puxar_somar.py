"""lp3-nx (18/12): pull every PGO stream off the SD, sum the new ones into the profile, then delete from the SD only the
streams copied and summed (or byte-identical to one already summed). Streams are renamed banjo_pgo_<tag>_<name> locally,
since the NRO may reuse a number after older streams were deleted.
    python -I tools/lp3_treino_puxar_somar.py <tag>"""
import hashlib, os, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
tag = sys.argv[1]
sys.argv = ['x']
import lp3_switch as s
T = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW = os.path.join(T, 'pgo-raw', 'treino2')
PROF = r'<local-path>'
PY = r'<local-path>'
tmp = os.path.join(T, 'pgo-raw', 'puxar-' + tag)
s.pgo(tmp)
sha = lambda p: hashlib.sha256(open(p, 'rb').read()).hexdigest()
have = {sha(os.path.join(RAW, n)) for n in os.listdir(RAW) if n.endswith('.stream')}
pulled = {}
for n in sorted(os.listdir(tmp)):
    p = os.path.join(tmp, n)
    pulled[n] = os.path.getsize(p)
    if sha(p) in have:
        print(f'{n}: already summed (same bytes)'); os.remove(p); continue
    dst = os.path.join(RAW, n.replace('banjo_pgo_', f'banjo_pgo_{tag}_'))
    shutil.move(p, dst); print(f'{n} -> {dst}')
os.rmdir(tmp)
r = subprocess.run([PY, '-I', os.path.join(T, 'tools', 'lp3_pgo_somar.py'), RAW, PROF])
if r.returncode:
    sys.exit('sum failed: nothing deleted on the SD')
s.take_locks('pgo rm')
try:
    f = s.connect()
    for n, d, sz in s.listdir(f, s.RD + '/pgo'):
        if not d and pulled.get(n) == sz:
            f.delete(n); print(f'deleted from SD: {n} ({sz} bytes, summed)')
        else:
            print(f'kept on SD: {n}')
    f.quit()
finally:
    s.drop_locks()
