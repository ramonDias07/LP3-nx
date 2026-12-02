# lp3-nx: put back on the SD album (same day folder, same name) shots of other games that an older lp3_album_pull took.
# Args: <day YYYY/MM/DD> <file>...; each upload read back by SHA-256 before the local copy is removed.
import hashlib, io, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lp3_switch as L
day, files = sys.argv[1], sys.argv[2:]
base = '/emuMMC/RAW1/Nintendo/Album/' + day
L.take_locks('album restore')
try:
    ftp = L.connect()
    for f in files:
        data = open(f, 'rb').read(); h0 = hashlib.sha256(data).hexdigest()
        dst = base + '/' + os.path.basename(f)
        ftp.storbinary('STOR ' + dst, io.BytesIO(data))
        h = hashlib.sha256(); ftp.retrbinary('RETR ' + dst, h.update)
        if h.hexdigest() != h0:
            print(f'HASH DIFFERS {dst}: local copy kept'); continue
        os.remove(f); print(f'back on the SD: {dst}')
    ftp.quit()
finally:
    L.drop_locks()
