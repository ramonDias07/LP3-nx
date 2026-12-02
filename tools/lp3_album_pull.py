# lp3-nx: move the Switch album shots of one day (default today) off the SD into diagnostico\<dest>\album, dropping
# exact duplicates (same sha256). Only Lost Planet 3's shots (album id LP3_ALBUM_ID); other games' stay on the SD. Each file is downloaded, its size checked against the listing, then deleted on the SD.
import hashlib, os, sys, datetime
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lp3_switch as L
dest = os.path.join(L.DIAG, sys.argv[1], 'album')
day = sys.argv[2] if len(sys.argv) > 2 else datetime.date.today().strftime('%Y/%m/%d')
LP3_ALBUM_ID = 'D6E5714C2670B59A5862AD18F67B12A3'  # the album's per-title id in the file name (YYYYMMDDHHMMSSxx-<id>.jpg)
os.makedirs(dest, exist_ok=True)
L.take_locks('album')
moved = dup = 0
try:
    ftp = L.connect()
    base = '/emuMMC/RAW1/Nintendo/Album/' + day  # emuMMC's Nintendo folder (emummc.ini nintendo_path)
    files = []
    def walk(p):
        for n, isd, s in L.listdir(ftp, p):
            if isd:
                walk(p + '/' + n)
            elif LP3_ALBUM_ID in n.upper():
                files.append((p + '/' + n, s))
    try:
        walk(base)
    except Exception as e:
        print(f'no album folder {base}: {e}'); files = []
    seen = {}
    for f in os.listdir(dest):
        seen[hashlib.sha256(open(os.path.join(dest, f), 'rb').read()).hexdigest()] = f
    for path, size in sorted(files):
        name = os.path.basename(path)
        local = os.path.join(dest, name)
        with open(local + '.part', 'wb') as fh:
            ftp.retrbinary('RETR ' + path, fh.write)
        if os.path.getsize(local + '.part') != size:
            print(f'SIZE MISMATCH {path}: kept on the SD'); os.remove(local + '.part'); continue
        h = hashlib.sha256(open(local + '.part', 'rb').read()).hexdigest()
        if h in seen:
            os.remove(local + '.part'); dup += 1
        else:
            os.replace(local + '.part', local); seen[h] = name; moved += 1
        ftp.delete(path)
    ftp.quit()
finally:
    L.drop_locks()
print(f'album {day}: {moved} moved to {dest}, {dup} duplicates dropped, {len(files)} removed from the SD')
