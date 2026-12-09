"""lp3-nx: Switch round trips over FTP (sys-ftpd, anonymous), printing only a summary.

  python -I tools/lp3_switch.py pull <name>          logs, lp3_diag, shader_capture and the Atmosphere reports of the
                                                     forwarder's TID move off the SD into trabalho/diagnostico/logs-<name>;
                                                     BMP frames get small PNG copies in quadros_png/; new shaders are
                                                     added to out/renut_shader_dump
  python -I tools/lp3_switch.py push <file.nro> <old-name>
                                                     uploads as lp3-nx_novo.nro, checks the SHA-256 by reading it back,
                                                     renames the SD's lp3-nx.nro to sd-antigo-<old-name>-<stamp>.nro and
                                                     the new one to lp3-nx.nro

  python -I tools/lp3_switch.py pgo <local folder>   copies the instrumented build's pgo/*.stream counts off the SD (left there)

Options: --host <switch IP> (or the SWITCH_HOST environment variable) --port 5000. Both commands take the two shared Switch locks (wait while either is
younger than 30 min) and remove them at the end. Nothing is deleted on the SD except files already copied and
size-checked (pull) or the leftover lp3-nx_novo.nro (push).
"""
import datetime, ftplib, hashlib, os, struct, sys, time, zlib

J = r'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos'
LOCKS = [J + r'\usogeral\work\switch-mtp.lock', J + r'\mtp-switch.lock']
TID = '053C6A00B5A60000'
RD = '/switch/lp3-nx'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))           # lp3-nx
DIAG = os.path.join(os.path.dirname(ROOT), 'diagnostico')                    # trabalho/diagnostico
DUMP = os.path.join(ROOT, 'out', 'renut_shader_dump')


_ARGV = list(sys.argv)  # as given: the commands below see sys.argv without the options


def opt(name, default):
    return _ARGV[_ARGV.index(name) + 1] if name in _ARGV else default


def take_locks(what):
    while any(os.path.exists(l) and time.time() - os.path.getmtime(l) < 1800 for l in LOCKS):
        print('lock busy, waiting 30 s', flush=True)
        time.sleep(30)
    for l in LOCKS:
        with open(l, 'w', encoding='utf-8') as f:
            f.write(f'Lost Planet 3 {what} {datetime.datetime.now().isoformat()}')


def drop_locks():
    for l in LOCKS:
        try:
            os.remove(l)
        except OSError:
            pass


def connect():
    ftp = ftplib.FTP()
    ftp.connect(opt('--host', os.environ.get('SWITCH_HOST', '192.168.0.2')), int(opt('--port', '5000')), timeout=60)
    ftp.login()
    return ftp


def listdir(ftp, path):
    ftp.cwd(path)
    lines = []
    ftp.retrlines('LIST', lines.append)
    out = []
    for ln in lines:
        p = ln.split(None, 8)
        if len(p) == 9 and p[8] not in ('.', '..'):
            out.append((p[8], ln.startswith('d'), int(p[4])))
    return out


def bmp_to_png(src, dst):  # half size, for viewing
    b = open(src, 'rb').read()
    w, h = struct.unpack('<ii', b[18:26])
    off = struct.unpack('<I', b[10:14])[0]
    row = (w * 3 + 3) & ~3
    raw = bytearray()
    for y in range(0, h, 2):
        r = b[off + (h - 1 - y) * row: off + (h - 1 - y) * row + w * 3]
        raw.append(0)
        for x in range(0, w, 2):
            raw += bytes((r[x * 3 + 2], r[x * 3 + 1], r[x * 3]))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    png = (b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', (w + 1) // 2, (h + 1) // 2, 8, 2, 0, 0, 0))
           + ch(b'IDAT', zlib.compress(bytes(raw), 6)) + ch(b'IEND', b''))
    open(dst, 'wb').write(png)


def pull(name):
    dst = os.path.join(DIAG, 'logs-' + name)
    if os.path.exists(dst):
        sys.exit('destination exists: ' + dst)
    os.makedirs(dst)
    counts = {}

    def get(ftp, rdir, n, size, ldir, kind):
        os.makedirs(ldir, exist_ok=True)
        lp = os.path.join(ldir, n)
        if os.path.exists(lp):
            sys.exit('exists locally: ' + lp)
        for attempt in range(3):
            try:
                ftp.cwd(rdir)
                with open(lp, 'wb') as f:
                    ftp.retrbinary('RETR ' + n, f.write)
                break
            except ftplib.error_temp:
                time.sleep(2)
        if os.path.getsize(lp) != size:
            sys.exit(f'size differs {rdir}/{n}: {os.path.getsize(lp)} != {size}')
        ftp.delete(n)
        counts[kind] = counts.get(kind, 0) + 1

    def tree(ftp, rdir, ldir, kind):
        for n, d, s in listdir(ftp, rdir):
            if d:
                tree(ftp, rdir + '/' + n, os.path.join(ldir, n), kind)
            else:
                get(ftp, rdir, n, s, ldir, kind)

    take_locks('logs ' + name)
    try:
        ftp = connect()
        for n, d, s in listdir(ftp, RD):
            if d and n in ('logs', 'lp3_diag', 'shader_capture'):
                tree(ftp, RD + '/' + n, os.path.join(dst, n), n)
            elif not d and (n.endswith('.log') or n.endswith('.txt')):
                get(ftp, RD, n, s, dst, 'root logs')
        for sub in ('crash_reports', 'fatal_reports', 'erpt_reports'):
            try:
                items = listdir(ftp, '/atmosphere/' + sub)
            except ftplib.error_perm:
                continue
            for n, d, s in items:
                if not d and TID.lower() in n.lower():
                    get(ftp, '/atmosphere/' + sub, n, s, os.path.join(dst, 'atmosphere-' + sub), 'atmosphere ' + sub)
        ftp.quit()
    finally:
        drop_locks()
    print('moved off the SD:', ', '.join(f'{k} {v}' for k, v in sorted(counts.items())) or 'nothing')
    q = os.path.join(dst, 'lp3_diag', 'quadros')
    if os.path.isdir(q):
        os.makedirs(os.path.join(dst, 'quadros_png'), exist_ok=True)
        for f in sorted(os.listdir(q)):
            if f.endswith('.bmp'):
                try:
                    bmp_to_png(os.path.join(q, f), os.path.join(dst, 'quadros_png', f[:-4] + '.png'))
                except (IndexError, struct.error):
                    print(f'frame {f}: truncated BMP ({os.path.getsize(os.path.join(q, f))} bytes), no PNG')
        print('frames:', ', '.join(sorted(os.listdir(os.path.join(dst, 'quadros_png')))))
    sc = os.path.join(dst, 'shader_capture')
    if os.path.isdir(sc):
        new = 0
        for f in os.listdir(sc):
            if not os.path.exists(os.path.join(DUMP, f)):
                with open(os.path.join(sc, f), 'rb') as a, open(os.path.join(DUMP, f), 'wb') as b:
                    b.write(a.read())
                new += 1
        print(f'shaders: {new} new added to the dump, {len(os.listdir(DUMP))} in it')
    print('local folder:', dst)


def push(src, old):
    data = open(src, 'rb').read()
    h0 = hashlib.sha256(data).hexdigest()
    take_locks('NRO ' + os.path.basename(src))
    try:
        ftp = connect()
        ftp.cwd(RD)
        names = [n for n, d, s in listdir(ftp, RD)]
        if 'lp3-nx_novo.nro' in names:
            ftp.delete('lp3-nx_novo.nro')
        with open(src, 'rb') as f:
            ftp.storbinary('STOR lp3-nx_novo.nro', f, blocksize=1 << 20)
        h = hashlib.sha256()
        ftp.retrbinary('RETR lp3-nx_novo.nro', h.update, blocksize=1 << 20)
        if h.hexdigest() != h0:
            sys.exit(f'HASH DIFFERS (local {h0}, back {h.hexdigest()}): nothing renamed')
        stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M')
        # lp3-nx (2026-12-04): no reserve NRO on the SD (user: "no need for a reserve on the card"); the new one is
        # already read back, so the old one and any old reserve are deleted
        for n in names:
            if n.startswith('sd-antigo-') and n.endswith('.nro'):
                ftp.delete(n)
        if 'lp3-nx.nro' in names:
            ftp.delete('lp3-nx.nro')
        ftp.rename('lp3-nx_novo.nro', 'lp3-nx.nro')
        ftp.quit()
    finally:
        drop_locks()
    print(f'on the SD: lp3-nx.nro sha256 {h0} (read back, same); old one ({old}) deleted')


def get(names, dst):
    """Copies files of the SD's game folder (left there) into dst: the console's own caches (deko3d_shaders.bin,
    pipeline_list.bin, deko3d_variants.txt)."""
    os.makedirs(dst, exist_ok=True)
    take_locks('get')
    try:
        ftp = connect()
        have = {n: s for n, d, s in listdir(ftp, RD) if not d}
        for n in names:
            if n not in have:
                print(f'{n}: not on the SD')
                continue
            lp = os.path.join(dst, n)
            with open(lp, 'wb') as f:
                ftp.retrbinary('RETR ' + n, f.write, blocksize=1 << 20)
            ok = os.path.getsize(lp) == have[n]
            print(f'{n}: {os.path.getsize(lp)} bytes{"" if ok else " (SIZE DIFFERS from " + str(have[n]) + ")"} -> {lp}')
        ftp.quit()
    finally:
        drop_locks()


def pgo(dst):
    """Copies the PGO counts (instrumented build: <game folder>/pgo/banjo_pgo_<N>.stream) into dst, size-checked, and
    leaves them on the SD (delete them yourself once merged). Refuses to overwrite a local file."""
    os.makedirs(dst, exist_ok=True)
    take_locks('pgo')
    try:
        ftp = connect()
        items = [(n, s) for n, d, s in listdir(ftp, RD + '/pgo') if not d and n.endswith('.stream')]
        if not items:
            print('no .stream file in ' + RD + '/pgo')
        for n, s in items:
            lp = os.path.join(dst, n)
            if os.path.exists(lp):
                sys.exit('exists locally: ' + lp)
            ftp.cwd(RD + '/pgo')
            with open(lp, 'wb') as f:
                ftp.retrbinary('RETR ' + n, f.write, blocksize=1 << 20)
            ok = os.path.getsize(lp) == s
            print(f'{n}: {s} bytes{"" if ok else " (SIZE DIFFERS: " + str(os.path.getsize(lp)) + ")"} -> {lp}')
            if not ok:
                sys.exit(1)
        ftp.quit()
    finally:
        drop_locks()


def put(src, name):
    """Uploads src as the SD game folder's <name> (through <name>_novo, SHA-256 read back; the old one renamed
    sd-antigo-<stamp>-<name>)."""
    data = open(src, 'rb').read()
    h0 = hashlib.sha256(data).hexdigest()
    take_locks('put ' + name)
    try:
        ftp = connect()
        ftp.cwd(RD)
        names = [n for n, d, s in listdir(ftp, RD)]
        tmp = name + '_novo'
        if tmp in names:
            ftp.delete(tmp)
        with open(src, 'rb') as f:
            ftp.storbinary('STOR ' + tmp, f, blocksize=1 << 20)
        h = hashlib.sha256()
        ftp.retrbinary('RETR ' + tmp, h.update, blocksize=1 << 20)
        if h.hexdigest() != h0:
            sys.exit(f'HASH DIFFERS (local {h0}, back {h.hexdigest()}): nothing renamed')
        old = ''
        # lp3-nx (2026-11-28): no reserve copies of small files on the SD (the local file is the source); replaced
        if name in names:
            ftp.delete(name)
        ftp.rename(tmp, name)
        ftp.quit()
    finally:
        drop_locks()
    print(f'on the SD: {name} sha256 {h0} (read back, same){"; old one: " + old if old else ""}')


def toml(pairs):
    """Sets keys of the SD's lp3.toml (key=value as written in toml; key= removes it); keeps a local copy before."""
    import io
    take_locks('toml')
    try:
        ftp = connect()
        ftp.cwd(RD)
        buf = io.BytesIO()
        ftp.retrbinary('RETR lp3.toml', buf.write)
        old = buf.getvalue().decode('utf-8')
        os.makedirs(os.path.join(DIAG, 'toml'), exist_ok=True)
        keep = os.path.join(DIAG, 'toml', 'lp3-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S') + '.toml')
        open(keep, 'w', encoding='utf-8', newline='').write(old)
        lines = old.splitlines()
        for pair in pairs:
            k, v = pair.split('=', 1)
            k = k.strip()
            idx = [i for i, ln in enumerate(lines) if ln.split('=', 1)[0].strip() == k]
            for i in reversed(idx):
                del lines[i]
            if v.strip():
                lines.append(f'{k} = {v.strip()}')
        ftp.storbinary('STOR lp3.toml', io.BytesIO(('\n'.join(lines) + '\n').encode('utf-8')))
        ftp.quit()
    finally:
        drop_locks()
    print(f'lp3.toml on the SD set ({len(pairs)} keys); old copy: {keep}')
    print('\n'.join(lines))


if __name__ == '__main__':
    # --host/--port (read by opt()) are options of every command, not arguments
    rest = sys.argv[1:]
    sys.argv[1:] = [x for i, x in enumerate(rest) if not x.startswith('--') and not (i and rest[i - 1].startswith('--'))]
    if len(sys.argv) >= 3 and sys.argv[1] == 'toml':
        toml(sys.argv[2:])
    elif len(sys.argv) >= 3 and sys.argv[1] == 'pgo':
        pgo(sys.argv[2])
    elif len(sys.argv) >= 4 and sys.argv[1] == 'get':
        get(sys.argv[3:], sys.argv[2])
    elif len(sys.argv) >= 4 and sys.argv[1] == 'put':
        put(sys.argv[2], sys.argv[3])
    elif len(sys.argv) >= 3 and sys.argv[1] == 'pull':
        pull(sys.argv[2])
    elif len(sys.argv) >= 4 and sys.argv[1] == 'push':
        push(sys.argv[2], sys.argv[3])
    else:
        print(__doc__)
        sys.exit(2)
