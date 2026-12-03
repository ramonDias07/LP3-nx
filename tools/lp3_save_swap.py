"""lp3-nx: keep the SD's saves and put another set in their place, over FTP.

    python -I tools/lp3_save_swap.py <backup name> <local folder that holds renut/>

1. The whole /switch/lp3-nx/renut tree is copied to trabalho/saves/<backup name>/renut. Every file is read twice and
   the two SHA-256 must agree, and its size must be the listing's. Nothing on the SD is touched when the backup is
   empty or any file disagrees. The hashes go to trabalho/saves/<backup name>/sha256.txt.
2. The SD's renut becomes the local folder's renut: each file goes up as <name>_novo, is read back and compared, then
   takes the place of the old one; SD files the local set does not have are deleted (they are in the backup).
3. The SD tree is read again and compared with the local one, file by file.
Takes the two shared Switch locks, as tools/lp3_switch.py does.
"""
import hashlib
import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script folder out
import lp3_switch as sw

SD = sw.RD + '/renut'
SAVES = os.path.join(os.path.dirname(sw.ROOT), 'saves')


def walk(ftp, path):
    """[(relative path, size)] of every file under path, and the folders (deepest last)."""
    files, dirs = [], []
    stack = ['']
    while stack:
        rel = stack.pop()
        for name, is_dir, size in sw.listdir(ftp, path + ('/' + rel if rel else '')):
            sub = (rel + '/' + name) if rel else name
            if is_dir:
                dirs.append(sub)
                stack.append(sub)
            else:
                files.append((sub, size))
    return sorted(files), dirs


def fetch(ftp, path):
    b = io.BytesIO()
    ftp.retrbinary('RETR ' + path, b.write)
    return b.getvalue()


def sha(b):
    return hashlib.sha256(b).hexdigest()


def mkdirs(ftp, path):
    parts = path.strip('/').split('/')
    for i in range(1, len(parts) + 1):
        try:
            ftp.mkd('/' + '/'.join(parts[:i]))
        except Exception:
            pass


def main():
    name, local = sys.argv[1], sys.argv[2]
    local_root = os.path.join(local, 'renut')
    if not os.path.isdir(local_root):
        sys.exit('no ' + local_root)
    want = {}
    for d, _, fs in os.walk(local_root):
        for f in fs:
            p = os.path.join(d, f)
            want[os.path.relpath(p, local_root).replace('\\', '/')] = open(p, 'rb').read()
    if not want or not any(want.values()):
        sys.exit('the local set is empty')
    backup = os.path.join(SAVES, name)
    if os.path.exists(backup):
        sys.exit('the backup folder already exists: ' + backup)
    sw.take_locks('save swap')
    try:
        ftp = sw.connect()
        # 1. backup
        files, _ = walk(ftp, SD)
        total, lines = 0, []
        got = {}
        for rel, size in files:
            a = fetch(ftp, SD + '/' + rel)
            b = fetch(ftp, SD + '/' + rel)
            if len(a) != size or sha(a) != sha(b):
                sys.exit('BACKUP FAILED at %s (size %d listed %d): the SD was not touched' % (rel, len(a), size))
            got[rel] = a
            total += len(a)
            lines.append('%s  %d  %s' % (sha(a), len(a), rel))
        if not got or total == 0:
            sys.exit('BACKUP EMPTY (%d files, %d bytes): the SD was not touched' % (len(got), total))
        for rel, data in got.items():
            p = os.path.join(backup, 'renut', *rel.split('/'))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, 'wb').write(data)
        open(os.path.join(backup, 'sha256.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
        for rel, data in got.items():  # the copy on disk, read again
            if open(os.path.join(backup, 'renut', *rel.split('/')), 'rb').read() != data:
                sys.exit('BACKUP FAILED on the local disk at %s: the SD was not touched' % rel)
        print('backup: %d files, %d bytes -> %s (each read twice, hashes in sha256.txt)' % (len(got), total, backup))
        for ln in lines:
            if 'B13EBABE' in ln and not ln.endswith('.header'):
                print('  ' + ln[:12] + '..' + ln[64:])
        # 2. the local set onto the SD
        for rel, data in sorted(want.items()):
            path = SD + '/' + rel
            if got.get(rel) == data:
                continue  # already the same bytes
            mkdirs(ftp, path.rsplit('/', 1)[0])
            ftp.storbinary('STOR ' + path + '_novo', io.BytesIO(data))
            if fetch(ftp, path + '_novo') != data:
                sys.exit('UPLOAD FAILED at %s (the _novo file is left; the old one is in place)' % rel)
            if rel in got:
                ftp.delete(path)
            ftp.rename(path + '_novo', path)
        removed = 0
        for rel in got:
            if rel not in want:
                ftp.delete(SD + '/' + rel)
                removed += 1
        _, dirs = walk(ftp, SD)
        for d in sorted(dirs, key=len, reverse=True):
            try:
                ftp.rmd(SD + '/' + d)  # only the empty ones go
            except Exception:
                pass
        # 3. check
        files, _ = walk(ftp, SD)
        now = {rel: fetch(ftp, SD + '/' + rel) for rel, _ in files}
        bad = [r for r in set(now) | set(want) if now.get(r) != want.get(r)]
        print('SD renut now: %d files, %d bytes; removed %d; %s' % (
            len(now), sum(len(v) for v in now.values()), removed,
            'SAME as the local set, file by file' if not bad else 'DIFFERENT: ' + ', '.join(sorted(bad))))
        ftp.quit()
        if bad:
            sys.exit(1)
    finally:
        sw.drop_locks()


main()
