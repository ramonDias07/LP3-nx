"""Replaces (or adds) the icon in an NRO's asset section without relinking.
Usage: python -I nro_set_icon.py <in.nro> <icon.jpg 256x256> <out.nro> [author]
(author: written into all 16 NACP language entries)"""
import struct, sys
src, icon_path, dst = sys.argv[1:4]
d = open(src, 'rb').read()
icon = open(icon_path, 'rb').read()
assert d[0x10:0x14] == b'NRO0', 'not an NRO'
nro_size = struct.unpack_from('<I', d, 0x18)[0]
a = nro_size
assert d[a:a+4] == b'ASET', 'no asset section'
ver, = struct.unpack_from('<I', d, a + 4)
secs = [struct.unpack_from('<QQ', d, a + 8 + 16 * i) for i in range(3)]  # icon, nacp, romfs
blobs = [d[a + o:a + o + s] for o, s in secs]
blobs[0] = icon
if len(sys.argv) > 4:
    nacp = bytearray(blobs[1]); au = sys.argv[4].encode()[:0xFF]
    for i in range(16):
        e = i * 0x300 + 0x200
        if any(nacp[i * 0x300:e]): nacp[e:e + 0x100] = au.ljust(0x100, b'\0')
    blobs[1] = bytes(nacp)
hdr_len = 0x38
out = bytearray(d[:a]) + b'ASET' + struct.pack('<I', ver)
off = hdr_len; table = b''; body = b''
for b in blobs:
    table += struct.pack('<QQ', off if b else 0, len(b)); body += b; off += len(b)
out += table + body
open(dst, 'wb').write(out)
print(f'icon {secs[0][1]} -> {len(icon)} B; nacp {len(blobs[1])} B, romfs {len(blobs[2])} B kept; {dst}')
