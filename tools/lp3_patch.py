#!/usr/bin/env python3
"""Apply exact text replacements to a source file, keeping its line endings (CRLF or LF).

    python -I tools/lp3_patch.py <target file> <patch file> [--check]

Patch file: one or more blocks
    <<<<
    old text (must occur exactly once in the target)
    ====
    new text
    >>>>
Block text is read with LF and converted to the target's line ending. Nothing is written unless every block applies.
"""
import sys


def main():
    target, patch = sys.argv[1], sys.argv[2]
    check = '--check' in sys.argv[3:]
    data = open(target, 'rb').read()
    crlf = b'\r\n' in data
    text = open(patch, 'rb').read().replace(b'\r\n', b'\n')
    blocks = []
    lines = text.split(b'\n')
    i = 0
    while i < len(lines):
        if lines[i] != b'<<<<':
            i += 1
            continue
        j = lines.index(b'====', i)
        k = lines.index(b'>>>>', j)
        blocks.append((b'\n'.join(lines[i + 1:j]), b'\n'.join(lines[j + 1:k])))
        i = k + 1
    if not blocks:
        sys.exit('no blocks in ' + patch)
    for n, (old, new) in enumerate(blocks, 1):
        # A file with mixed endings: the block as CRLF first, else as LF (lines we added to a CRLF file).
        if crlf and data.count(old.replace(b'\n', b'\r\n')) == 1:
            old, new = old.replace(b'\n', b'\r\n'), new.replace(b'\n', b'\r\n')
        count = data.count(old)
        if count != 1:
            sys.exit('%s: block %d occurs %d times (want 1); nothing written' % (target, n, count))
        data = data.replace(old, new)
    if crlf and b'\r\r' in data:
        sys.exit('double CR; nothing written')
    if not check:
        open(target, 'wb').write(data)
    print('%s: %d block(s) %s (%s)' % (target, len(blocks), 'ok' if check else 'applied', 'CRLF' if crlf else 'LF'))


main()
