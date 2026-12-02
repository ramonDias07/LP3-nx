# Shader package on the SD card: every game shader, read on demand (2026-11-27)

The NRO embeds the translation of 21,894 of the game's 81,969 guest shaders. These are `deko3d_glsl.bin`, about 75 MB,
and the table `shader_cache_switch.cpp`. A draw whose shader is not in that table is dropped ("Shader ... is not in the
shader cache: captured to ...", `DRAWS NOT DRAWN: ... no host shader N`). `tools/lp3_shaders_all.ps1` translates all
81,969 in batches. That output is too big to embed or to load whole: the GLSL is about 2.8 GB raw and about 300 MB
compressed. The package `shaders_all.pak` beside the NRO holds every shader. The NRO reads a shader from it only when the
game asks for a shader its own table lacks.

Code: `app/src/renut_engine/gpu/lp3_shader_pak.cpp` (new), hooks in `render/shader_library.cpp`, `banjo_renut_deko3d.cpp`
/ `.h`, `banjo_renut_tuning.cpp` (10 s line), `app/cmake/banjo_renut_gpu.cmake`. Packer: `tools/lp3_shader_pak.py`.
Nothing is built, committed or tested on the console yet.

## 1. What a shader needs at run time on the deko3d path (read from the code)

- **Lookup.** `renut::gpu::FindShaderEntry(hash)` (`render/shader_library.cpp`) does a binary search in a table sorted by
  hash: the NRO's `g_shaderCacheEntries`, or that table merged with an installer package (`InstalledShaderTable`). The key
  is the XXH3-64 of the guest container. The callers keep the returned `const ShaderCacheEntry *` for good:
  `ShaderRecord::entry`, pipeline keys, the prebuild's map. **So an entry's address must never change.** The callers are:
  - `d3d/hooks/shader.cpp` `CreateShaderRecord` (guest thread);
  - `RegisterGuestShader` (guest thread, then again with the same hash on the render thread);
  - `render/pipeline.cpp` `DecodeRecord` (pipeline-list prebuild).
- **Entry numbers** (`shaders/shader_cache.h`, layout 7): `specConstantsMask`, `vertexFetchMemoryMask`,
  `textureFetchMask`, `memExportConstants[8]`, `floatConstants[8]`, `shaderFlags`. Also the vertex inputs and literals,
  addressed as `g_activeShaderVertexInputs + vertexInputOffset` and `g_activeShaderLiterals[literalOffset + i]`. Those
  are about 12 places in `render/draw.cpp` and `d3d/hooks/shader.cpp`, all through **one base pointer each**.
  `dxil*`/`spirv*` are not read on deko3d.
- **GLSL.** `CreateCachedShader` calls `deko3d::CreateGameShader(device, hash)`, which calls `UnpackGlsl`: the text for uam
  plus the stage (0 vertex, 4 pixel). This runs on the render thread at the shader's first draw (`GetHostShader`). plume
  drops the text after use when a loader is set (`Deko3DShaderSetGlslLoader`) and unpacks it again for each new variant
  (`loadVariant`, the uam thread's background jobs).
- **Bool specialisation mask.** `ShaderBoolSpecMask` calls `deko3d::BoolSpecMask(hash)`: the `SPIRV_CROSS_CONSTANT_ID_1000..1255`
  the GLSL defines.
- **SPIR-V: not needed.** On deko3d, `g_compressedSpirvCache` is only read on the `IsVulkan()` paths.
- **What the batches hold.** `out/shaders_all_batches/bNN/shader_cache_deko3d.cpp` has the table rows: entries, vertex
  inputs and literals, layout 7. `bNN/glsl_opt/<vs|ps>_<HASH>.glsl` has the GLSL. The merged `out/deko3d_shaders_all` has
  only `spirv` and `glsl_opt`, with no table, so the packer reads the batches.
- **Checked (2026-11-27).** These checks used batches b00-b11 (72,000 shaders).
  - The table numbers of the 18,188 shaders also in the NRO's table (`out/lp3_pc_cache/renut_gpu/shader_cache.cpp`) are
    identical: entry fields, vertex inputs and literals.
  - The GLSL of 764 shaders sampled from b03 is byte-identical to `out/deko3d_shaders/glsl_opt`.
  - So a package shader is the same shader the NRO would have embedded.
  - b00-b12 are pixel shaders only. All 3,168 vertex shaders are in b13, which was not done at the time, so vertex inputs
    were tested with the NRO's own table (2,000 shaders, 174 vertex; see 6).

## 2. Format (`shaders_all.pak`, little endian)

| Part | Content |
|---|---|
| 0 `shaders_all.pak` | header (96 bytes); zstd dictionary at `dictOffset`; index at `indexOffset`; records from `dataOffset` |
| k >= 1 `shaders_all.pak<k>` | part header (32 bytes): `"LP3D"`, u32 1, u32 k, u32 pakId, 16 x 0; then records |

Parts exist only when part 0 would pass `--part-limit` (default 4,000,000,000; FAT32's limit is 4,294,967,295 per file).
The packer fails if a record does not fit, or if any part passes the limit. Today the whole package is about 300 MB:
one part.

**Header** (96): `"LP3P"`, u32 version 1, count, parts, dictOffset, dictSize, indexOffset, indexEntrySize (24),
dataOffset, pakId, totalInputs, totalLiterals, maxInputs, maxLiterals (per shader), layout (7), 0; char tag[16]
`"lp3pak-renut7-1"`; u64 GLSL bytes (unpacked); u64 0.
- `pakId` is the first 4 bytes (little endian) of the index's SHA-256. Every part carries it, so parts from another
  build are refused.
- `tag` is the translator and GLSL chain. Change it in both `lp3_shader_pak.cpp` `kPakTag` and `tools/lp3_shader_pak.py`
  `PAK_TAG` whenever XenosRecomp, `shader_common.h`, `deko3d_shaders.py` or `deko3d_glsl_opt.py` change in a way that
  changes the GLSL or the table.

**Index entry** (24, sorted by hash, unique): u64 hash, u32 offset in its part, u32 record size, u32 GLSL size, u16 part,
u8 stage (0/4), u8 0.

**Record** (8-byte aligned):
- head (136): `"LP3R"`, u32 frame size, u64 hash, u32 specConstantsMask, vertexFetchMemoryMask, textureFetchMask,
  memExportConstants[8], floatConstants[8], vertexInputCount, literalCount, shaderFlags, boolMask[8];
- then `vertexInputCount` x ShaderVertexInput (8 bytes), `literalCount` x ShaderLiteral (20 bytes);
- then the GLSL as **one zstd frame with the dictionary**, with its content size.

Decisions:
- **One file, not one file per shader.** 82k small files on FAT32 mean slow directory lookups and wasted clusters.
- **Index in memory, everything else per shader in one record.** A shader costs **one seek + one read of about 3.6 KB**
  (measured average) the first time. The table numbers sit next to the GLSL, so the 82k entries (about 120 bytes each,
  about 10 MB) are never all in memory.
- **zstd per record with a dictionary** (128 KB, trained on 4,000 evenly spread shaders). The GLSL comes out at
  10.4-10.8 % of its size, the same scheme as `deko3d_glsl.bin`. zstd is already linked in.
- **The boolean mask is computed by the packer** from the GLSL, as `deko3d_shader_package.py` does, so the NRO need not
  scan the text.

## 3. Run time (`lp3_shader_pak.cpp`)

- **Opening.** This happens once, on the first `FindShaderEntry`, inside the shader table's `call_once`.
  - It reads the header, the dictionary and the index in three reads, and checks them: magic, version, tag, layout,
    sizes, index sorted and unique, every record inside its part, part headers and pakId.
  - Any failure logs one ERROR and the package is not used. The game then runs as before.
- **Arrays.** `PakAdoptArrays` is called from the table's scope guard, after any installer merge, before any entry is
  given out.
  - It copies the active vertex input and literal arrays, as far as the entries reach, into vectors with room reserved
    for the package. Those vectors become `g_activeShaderVertexInputs` / `g_activeShaderLiterals`.
  - The room is twice the package's average per shader, times `lp3_renut_shader_pak_max_loaded`, capped at the
    package's totals.
  - Appends stay within that capacity, so **the arrays never move** and nothing that indexes them changes.
- **`FindShaderEntry` miss.** When the NRO's table misses, `PakFindEntry(hash)` takes over:
  - binary search of the index; absent means null (counted once per hash);
  - already loaded: its entry; known bad: null;
  - `max_loaded` reached: null, without reading the card;
  - otherwise **one record read** (`file_mutex`), checked, then under `map_mutex` its entry is built in a `std::deque`
    (stable addresses), its inputs and literals are appended, and its compressed GLSL frame is **pinned**. If two threads
    race, the second one finds the first's entry.
  - This read happens on the thread creating the shader (the guest's) or on a prebuild worker. The render thread's second
    lookup for the same hash (`RegisterGuestShader`'s queued item) finds the loaded entry: no I/O.
  - Failures and "no room" are remembered and not retried.
- **GLSL.** `UnpackGlsl` checks the installer package, then the NRO's package, then `PakGlsl`, which unpacks the kept
  frame (`dctx_mutex`). On the render thread this is just one unpack, the same work as for an embedded shader.
  - **Pinning (review fix).** A new shader's frame is pinned in `lp3_renut_shader_pak_pinned_kb` and never dropped before
    its first unpack. That unpack is normally the render thread's first draw (`CreateGameShader`). So a level that
    creates thousands of package shaders before drawing them does not make those first draws read the card.
  - At the first unpack the frame leaves the pinned budget and joins the `lp3_renut_shader_pak_cache_kb` queue, oldest
    dropped first.
  - If the pinned budget is full, a new frame goes straight into that queue (counted as "new frames not pinned").
  - If a frame was dropped, the record is read again: **one small read + one unpack** (counted as "read again from the
    card").
  - `CreateGameShader` sets plume's GLSL loader for package shaders, so the unpacked text lives only while plume uses it
    (plume's own 32 recent texts). Variants unpack it again from the kept frame.
- **Locks.** `file_mutex` (FILE* reads), `map_mutex` (maps, frames, arrays), `dctx_mutex` (unpack). No two are ever held
  together, and none is held while calling plume.
- **Never on the render thread unless a frame was dropped:** the opening read and the record reads. A draw whose shader
  has no entry still takes the existing path: dropped, "no host shader".

## 4. Memory budget (Switch, default keys)

| What | Size |
|---|---|
| index (81,969 x 24) | 1.9 MB, at start |
| dictionary + zstd DDict | about 0.3 MB |
| arrays: copy of the NRO's inputs/literals + room for 16,384 package shaders | about 1.5 MB + about 2 MB (the log line says exactly) |
| per loaded shader (entry, mask, map node) | about 220 bytes, about 3.5 MB at the 16,384 cap |
| compressed GLSL pinned until first unpack | up to 16 MB (`lp3_renut_shader_pak_pinned_kb`), about 4,500 shaders |
| compressed GLSL kept after it | up to 8 MB (`lp3_renut_shader_pak_cache_kb`), about 2,300 shaders |
| unpacked GLSL | about 35 KB while plume holds it, as for embedded shaders |

The total is about 4 MB at start, plus what a run loads, at most about 33 MB with the defaults. Not done here, but the
next RAM win: on deko3d the NRO's embedded SPIR-V (`spirv_cache.zst`, about 55 MB, loaded with the NRO) is never read.
Building the Switch table without it, as `renut_switch_shader_cache.py --only` writes empty arrays, would free that.
With the package in place, the embedded 75 MB GLSL could go too, as a later choice. The cost would be a card read at each
new shader's first use.

## 5. Keys (all `kInitOnly`, category Banjo/Renut)

| Key | Default | Meaning |
|---|---|---|
| `lp3_renut_shader_pak` | true | use the package when the file exists; false: the NRO's shaders only, as before |
| `lp3_renut_shader_pak_path` | `shaders_all.pak` | part 0; relative = beside the NRO; parts are `<path>1`, `<path>2`... |
| `lp3_renut_shader_pak_pinned_kb` | 16384 | compressed GLSL of shaders created but not unpacked yet, never dropped before the first unpack (the first draw); past it, a new frame goes into the budget below |
| `lp3_renut_shader_pak_cache_kb` | 8192 | compressed GLSL kept after the first unpack, oldest dropped first (0: later unpacks read the card) |
| `lp3_renut_shader_pak_max_loaded` | 16384 | package shaders one run can load; sizes the reserved arrays |

## 6. Building the package

After `tools/lp3_shaders_all.ps1` has finished every batch (b00-b13 with `done.txt`; 81,969 shaders), run one queue
task. The script reads `FILA_JOBS`.

```
powershell -NoProfile -ExecutionPolicy Bypass -File G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\fila\fila.ps1 -Nome "Lost Planet 3: shader pak" -Sessao "Port Lost Planet 3" -Comando "& 'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe' -I 'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\tools\lp3_shader_pak.py' --expect 81969 --check-table 'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\out\lp3_pc_cache\renut_gpu\shader_cache.cpp'"
```

- **Output.** `out/shader_pak/shaders_all.pak`. It is written to `.tmp` names and moved into place only when whole.
  Older extra parts are removed.
- **Checks.** It fails when:
  - a batch is not done (`--partial` packs the done ones);
  - the count differs from `out/renut_shader_dump_all` or from `--expect`;
  - a table row has no GLSL;
  - a hash appears twice with different numbers;
  - `--check-table` finds a difference;
  - a part passes the limit; the split test counts each record's 8-byte padding;
  - an entry passes the NRO's caps: record over 4 MiB, GLSL 0 or over 16 MiB, more than 2^22 shaders, more than 64
    parts, or a dictionary over 4 MiB. `OpenPak` would refuse the whole package for any of these, so `--verify` checks
    the same caps.
- **Read-back.** At the end it reads every record back: the GLSL is unpacked and compared with its source file by SHA-1,
  and the numbers with the table. It then prints a `SUMMARY` line: count, parts and their sizes, ratio, average and
  largest record, inputs and literals, and the NRO's memory with the default keys.
- **Check only:** `python -I tools/lp3_shader_pak.py --verify out/shader_pak/shaders_all.pak`.
- **Time.** Measured: 2,000 shaders (67 MB) took 22 s with 2 jobs at level 19. The full 2.8 GB should take about 10-15 min
  with 4 jobs (estimate). `--level` trades size for time.
- **Smoke tests run on 2026-11-27:**
  - 400 pixel shaders with `--part-limit 1048576`: 2 parts, verify OK, standalone `--verify` OK;
  - 2,000 shaders of the NRO's own table (174 vertex, 810 vertex inputs) through `--glsl out/deko3d_shaders/glsl_opt`:
    verify OK, `--check-table` same numbers.

**Python-free packer: still to do.** For a release, a packer without Python (like the web installers that write
`deko3d_glsl.bin`) must make the same format from the player's files. Its inputs would be the table rows and GLSL that
XenosRecomp and the GLSL chain make.

## 7. Copying and testing on the console

Copy `out/shader_pak/shaders_all.pak` (about 300 MB) beside the NRO. It is game data: never commit or publish it. The
user decides how and when to copy (size and time first; FTP/MTP rules and the double lock). Check the hash after the
copy.

Log lines that prove it works, in `renut.log` / the `[deko3d]` lines:

1. At the first shader:
   `[deko3d] shader pak <path>: 81969 shaders in 1 part(s), N MB on the card (M MB of GLSL); index 1921 KB and dictionary 128 KB in memory; up to 16384 loaded, compressed GLSL kept up to 16384 KB pinned until first use + 8192 KB after`,
   then `[deko3d] shader pak: the table's A vertex inputs and B literals moved to arrays with room for C and D more (K KB)`.
   Without the file you see `shader pak: none at <path>: the NRO's shaders only`. A bad file gives one ERROR saying why.
2. Every 10 s while anything happens:
   `[deko3d] shader pak since the last report: N shaders loaded (R card reads, X ms at most, Y ms in all), U GLSL unpacked (Q read again from the card), ..., F new frames not pinned (pinned budget full); in all L of 81969 loaded, P not unpacked yet pinned in K KB of 16384 KB, C KB of compressed GLSL in the budget of 8192 KB, ...`.
3. Fewer or no `Shader XXXXXXXXXXXXXXXX is not in the shader cache: captured to` lines, and the
   `DRAWS NOT DRAWN: ... no host shader N` figure down to 0 or near it. Anything still missing is counted as "new
   shaders in neither the NRO nor the pak".
4. Stutters: the "X ms at most" of the card reads, which are on the guest or prebuild threads, and "read again from the
   card", which can happen on the render thread. If "new frames not pinned" is above 0, raise
   `lp3_renut_shader_pak_pinned_kb`. If re-reads appear while playing, raise `lp3_renut_shader_pak_cache_kb`.

A/B: `lp3_renut_shader_pak = false` gives the old behaviour with the same NRO.

## 8. Failure modes

- **No file / key off:** the NRO's shaders only, as before (one INFO line).
- **Wrong tag, layout, version, sizes, index order, missing or foreign part:** one ERROR, package unused.
- **A record unreadable or bad** (card error, cut file): one ERROR (at most 16 in all). That shader is remembered as
  failed and its draws are dropped as before. The record is not read again.
- **No room** (`max_loaded` or the reserved arrays full): one WARN, then counted as "with no room". Raise
  `lp3_renut_shader_pak_max_loaded`.
- **Pinned budget too small** (more created-but-undrawn package shaders than it holds): later new frames go to the queue
  and can be dropped before their first draw, which then reads the card. Watch "new frames not pinned".
- **Frame budget too small:** correct, but the render thread reads the card when it makes variants. Watch "read again
  from the card".
- **A package from another translation:** guarded only by the tag, which must be bumped by hand (section 2). `--check-table`
  at build time is the guard against a mismatch with the NRO's own table.

## 9. Not verified / risks

- **Not compiled.** The C++ has not been compiled or run, on the PC or on the console. The struct sizes are pinned by
  `static_assert`s that match the packer's `struct` formats.
- **Card read cost.** The cost of one 3.6 KB `fseek` + `fread` on the console while the DKSH cache and the diagnostics
  write to the card is unmeasured. It counts against the guest thread in loading bursts; see the "ms at most" figure.
- **Guest-thread loading bursts.** These are a read each, serialised by `file_mutex`. A level that creates thousands of
  new shaders adds thousands of reads to its load.
- **Vertex shaders of b13.** These were not packed yet (the batch was running). The vertex path was tested with the NRO's
  table instead.
- **Installer package and pak together.** The `std::sort` merge path is untested together with the pak (LP3 has no
  installer package). The scope guard runs after the merge in both paths.
