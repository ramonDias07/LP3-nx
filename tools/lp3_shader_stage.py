#!/usr/bin/env python3
"""lp3-nx: copies into the shader dump the extracted shaders of a set of game packages.

  python -I tools/lp3_shader_stage.py --from <shaders-extraidos> --dump out/renut_shader_dump PREFIX [PREFIX ...] [--dry]

A package is taken when its file name starts with one of the prefixes (case-insensitive). The always-loaded packages
(global cache, Startup, Engine, the executable image, LostPlanet*, LPFRONTEND*) are taken too. Prints counts only.
tools/lp3_extract_shaders.py --membership writes the folder this reads (membership.tsv and the .bin files)."""
import os, shutil, sys

BASE = ("globalshadercache", "startup", "engine", "<image>", "lostplanet", "lpfrontend", "core", "gameframework", "init")

def main():
    a = sys.argv[1:]
    dry = "--dry" in a
    if dry: a.remove("--dry")
    src = a[a.index("--from") + 1]; dump = a[a.index("--dump") + 1]
    prefixes = tuple(p.lower() for i, p in enumerate(a) if p not in ("--from", "--dump") and a[i - 1] not in ("--from", "--dump"))
    want, packages = set(), 0
    for line in open(os.path.join(src, "membership.tsv"), encoding="utf-8"):
        name, _, names = line.rstrip("\n").partition("\t")
        leaf = name.split(chr(92))[-1].lower()
        if leaf.startswith(BASE) or (prefixes and leaf.startswith(prefixes)):
            packages += 1
            want.update(names.split())
    have = {f[:-4] for f in os.listdir(dump) if f.endswith(".bin")}
    new = sorted(want - have)
    missing = [n for n in new if not os.path.isfile(os.path.join(src, n + ".bin"))]
    size = 0
    for n in new:
        if n in missing: continue
        p = os.path.join(src, n + ".bin"); size += os.path.getsize(p)
        if not dry: shutil.copyfile(p, os.path.join(dump, n + ".bin"))
    print(f"lp3_shader_stage: {packages} packages, {len(want)} shaders wanted, {len(want & have)} already in the dump, "
          f"{len(new) - len(missing)} {'to copy' if dry else 'copied'} ({size / 1048576:.1f} MiB), {len(missing)} not in {src}; "
          f"dump {'would hold' if dry else 'holds'} {len(have | want) - len(missing)}")
    return 1 if missing else 0

if __name__ == "__main__":
    sys.exit(main())
