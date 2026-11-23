#!/usr/bin/env python3
"""katamari-nx (2026-10-30): a test toml: a package toml plus test keys (the scripted pad, captures, logs), each set
above the [input_p*] sections (the rule of katamari-nx's old make_katamari_tomls.py, folded in below).

  python tools/make_test_toml.py --base <a package toml> --out out/emu_test.toml
         --set input_script="..." --set nfsmw_captura_cada_s=15 ...
"""
import argparse
import os
import re


def apply(text, keys):
    """Sets each key: in place where the base has it at the top level, else before the first [section] ([input_p1] /
    [input_p2] stay last: a key after a table header belongs to that table)."""
    first_section = re.search(r'^\[', text, re.M)
    top_end = first_section.start() if first_section else len(text)
    for k, v in keys.items():
        pat = re.compile(r'^(\s*)' + re.escape(k) + r'\s*=.*$', re.M)
        m = pat.search(text, 0, top_end)
        if m:
            text = text[:m.start()] + f'{m.group(1)}{k} = {v}' + text[m.end():]
        else:
            text = text[:top_end].rstrip('\n') + f'\n{k} = {v}\n\n' + text[top_end:]
        first_section = re.search(r'^\[', text, re.M)
        top_end = first_section.start() if first_section else len(text)
    return text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--set', action='append', default=[], help='key=value (TOML value; strings quoted)')
    a = ap.parse_args()
    text = open(a.base, encoding='utf-8').read()
    keys = {}
    for kv in a.set:
        k, v = kv.split('=', 1)
        keys[k.strip()] = v.strip()
    text = apply(text, keys)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    open(a.out, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'{a.out}: {len(keys)} keys set')


if __name__ == '__main__':
    main()
