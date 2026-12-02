# Code review t15: the lp3-nx work after the base import (c4d975ec..a9e1bfdb)

Read-only review. Nothing was built or run. Line numbers are HEAD (a9e1bfdb). The three untested commits (044bca81,
0731437a, a9e1bfdb) were read line by line against the code around them. The rest of the hand-written work was read
from `git diff --ignore-cr-at-eol` (lp3_diag.h x2, input driver, imgui_dialog, game_menu, textures.cpp stacked LUT,
SyncColorViewLocked / ClearTargets, drawlog, tools). "Confirmed" means the code path was traced. "Unconfirmed" means
the mechanism is in the code but its effect in LP3 was not observed.

## Gate verdict for the build on the console

No crash-class bug or memory-safety bug was found in the three new commits. The PipelineKey growth, the v7 to v8
list conversion, the spec-constant bounds and the word indexing are all consistent (details under "sound"). Two
behaviours deserve attention in the test:
- (044bca81) the strip rule also catches 256x256 targets, not only the 16x512 LUT. The diagnosis doc says otherwise.
- (0731437a) the first run after the update will compile and build many new specialised pipelines and variants
  (perf hitches), because the SD's v7 list and DKSH cache have none with constants 978-985.

## Findings, most severe first

### M1 (medium): `lp3_renut_clear_spares_7e3_alias` spares the 7e3 view on EVERY clear, the 0x36 view's own included
draw.cpp:15736. The skip tests only the alias's format (0x3F), not the format being cleared. The comment and cvar text
describe the 8888 light-attenuation clear. Test 14b's log shows the skip also fires for
`clear through format 36 (1280x720) leaves the 7e3 view` (21:26:10.461).
- Scenario: the game clears through the 0x36 view, or through 8888 at frame start to black, and then draws into the
  7e3 view with blending, or resolves it, expecting the cleared value. Here the 7e3 image keeps the previous frame
  (smearing or ghosting where the new frame does not cover every pixel, e.g. sky, or partial-coverage passes).
- Unconfirmed in LP3: no capture shows it. The code path is confirmed.
- Fix: skip only when the clearing target is the 8888 view (`(t.colors[i]->format_word & 0x3F) == 0x06`), ideally
  only the alias of that target (track per `i`), and optionally only for a white clear.

### M2 (medium): the spared 7e3 rule (a9e1bfdb) can carry a stale or unrelated 7e3 image
draw.cpp:16521-16536, with the flag set at draw.cpp:15764.
- When `lp3_spared_writes == writes`, SyncColorViewLocked takes the newest 7e3 alias by `bound_serial` among ALL
  aliases. That alias may have been bound before the 0x36 view, may not have been drawn this frame, and may have been
  rebuilt (generation changed, image discarded).
- Scenario: a menu or loading screen clears the 8888 view over that EDRAM and resolves through 0x36, expecting the
  clear colour. It gets the last gameplay frame's 7e3 scene instead.
- The flag also ignores how large the clear was. A scissored 8888 clear (rect smaller than the 0x36 view) flags the
  0x36 view as "holds only a clear". The whole 0x36 image is then replaced by the 7e3 pixels, which overwrites
  restored pixels outside the rect.
- Smaller points:
  - the "8888 only" condition really means "not 0x36", and it tests `t.colors[0]` only;
  - `spared_7e3` may come from colour i != 0, while `cleared` holds the aliases of every cleared colour.
- Fix:
  - set `lp3_spared_writes` only for a whole clear (`whole(alias)`), with `t.colors[i]` 8888, for the aliases of
    that same `i`;
  - record the spared 7e3 alias and its `writes` and `generation` in the 0x36 surface, and carry only that alias;
  - also require the 0x36 surface's `generation` to be unchanged.
- The doc calls this a workaround for the restore draw being dropped (missing host shaders). Once the 12 captured
  shaders are in the package, consider defaulting the cvar off, or at least logging when it fires outside gameplay.

### M3 (medium): the strip rule catches more than the LUT
graphics_options.cpp:225. `width*4 <= 1280 || height*4 <= 720` means any width up to 320 OR any height up to 180.
Targets seen in the t13/t14/t14b logs:

| target | caught? | effect |
|---|---|---|
| 16x512 | yes | intended |
| 128x128, 320x180, 64x64, 16x16 | yes | were already 1x (post-process rule) |
| 256x256 (BBCAAFF0 scene downsample -> BBCAAF70) | yes (256*4 = 1024 <= 1280) | NEW: was scaled with the 3D, now 1x |
| 192x192, 128x64, 64x32, 256x128 | yes, if targets | was 1x already only when both sides are small: 192x192 and 256x128 change |
| 640x360, 800x688, 400x344, 1024x720, 1280x720, 960x540, 1024x512 | no | as before |

- scale-colour-t14.md says the rule "leaves ... 256x256 as they are". That is wrong.
- Probably harmless: a downsample at 1x is closer to the console, and its resolve destination follows the source's
  scale. But it is an untested change in the scene-downsample path.
- Any future 320xN or Nx180 target (e.g. 1280x180, 320x720 half-res strips) will also stay 1x while its partner
  colour or depth target is scaled. Clears handle mixed scales (draw.cpp:15590). Draws with a mixed-scale
  framebuffer rely on the same handling the post-process buffers already use.
- Fix if you want only the LUT: match narrow strips explicitly, e.g. `(width * 16 <= GuestScreenWidth() &&
  height >= width * 8) || (height * 16 <= kGuestScreenHeight && width >= height * 8)`. Or exempt targets whose
  resolve destination is read stacked. At minimum, correct the doc and watch the 4 log lines in the test: they print
  the first four sizes caught.

### M4 (medium): the stacked LUT copy has no guard against a scaled destination
textures.cpp:1052-1063. The box is in guest units, and dkCmdBufCopyImage does not clamp. Safety net 4 of the recipe
was not applied. The strip rule now prevents this in LP3, but nothing protects:
- `lp3_renut_scale_skips_strips = false` (its documented A/B);
- a LUT target not caught by the rule;
- a scale change between the resolve and the copy.

In those cases the copy reads outside the source image: garbage, and possibly a GPU fault (unconfirmed).
- Fix: in StackedResolveSource, return nullptr (with a one-line warning) when the destination's host size differs
  from its guest size (`alloc_width != width || alloc_height != height`, as in the recipe).

Same function, low:
- the copy runs once a frame at the first bind (`checked_frame`). A frame that samples the LUT before re-resolving it
  gets last frame's LUT (one frame late). Keying the copy on `src.writes` / `generation` would be exact;
- `Lp3MaterialiseLocked`'s result is ignored;
- only mip 0 is copied.

### M5 (medium, UX): the + and - menu chord leaks + or - presses to the game
switch_input_driver.cpp:885. The buttons are removed only while BOTH are down, and there is no latch.
- Opening: the first button pressed reaches the game for at least one poll, then is "released" when the second
  goes down. The game sees a Start (or Back) tap, which opens the game's own pause menu or skips a cutscene.
- Closing: the menu closes on + (game_menu.cpp:882). If - is released last, it reaches the game once the block
  lifts. The kClosing wait for "no button down" covers this only for the poll where all were held.
- Confirmed in code. The effect in LP3 is unconfirmed, but Start opens its pause menu.
- Fix: latch per slot. Once the combo was complete, keep stripping the combo's buttons until all of them are up.
  Optionally hold back a lone PLUS or MINUS for one or two polls (about 50 ms) before passing it on.

### L1 (low): the input block lapses during any 500 ms UI stall
imgui_dialog.cpp:51. GameInputBlocked() returns false when the menu was not drawn for 500 ms. During a shader-compile
or loading hitch with the menu open, the pads go to the game and the menu at once: the A that changes a setting also
confirms in-game. The "lapsed" warning is logged only once per open.
- Fix: a longer window (2-3 s), or lift the block only after N consecutive missed frames.

### L2 (low): v7 pipeline lists keep stale keys forever; the first run after 0731437a hitches
pipeline.cpp:1050-1067.
- Converted v7 keys get [20]-[23] = 0. For every pixel shader that samples fetch constants 8-15 with known words,
  draws now key [20]-[23] != 0. The prebuilt generic-for-8-15 pipelines are never used, yet they are rebuilt at
  every boot from the list.
- The SD's DKSH cache was made from a v7 list, so it has no variants with 978-985. The console compiles them while
  playing (hitches) until `lp3_switch.py get` and `lp3_variant_cache.ps1` regenerate it from the new v8 list.
- Fix (optional): when converting a v7 list, drop the records whose pixel shader declares 978-985. Or just plan
  test 15 as a "fill the caches" run, followed by a cache rebuild.

### L3 (low): the stacked texture's swap change can reuse a stale swizzle view
textures.cpp:1045-1048. Setting `view_swizzle = 0xFFFFFFFF` forces SlotForSwizzle into `swizzle_views`. If a view for
that swizzle was made before the swap changed, it is returned with the old swap (textures.cpp:301-304). Today the swap
is set before the first bind of a new texture, so the list is empty and the bug is latent. It also means every bind of
the LUT goes through the swizzle-view search.
- Fix: when the swap changes, retire `t.swizzle_views` (and refresh `t.slot`'s own view) instead of only poisoning
  `view_swizzle`.

### L4 (low): lp3_switch.py tool gaps
- `pull` creates the destination before taking the locks or connecting (lp3_switch.py:85-88). A lock wait that is
  cancelled, or a connect failure, leaves an empty `logs-<name>`, and a re-run then refuses: "destination exists".
  Fix: create it after `connect()`, or `os.rmdir` it in the except path when it is empty.
- `pull` deletes SD files after a size check only (lp3_switch.py:104-106). The user's MTP rule asks for a hash read
  back.
  - Also, the retry loop falls through after three `error_temp` errors and then fails on the size of a partial file.
    Other errors (timeout, reset) are not retried and leave the FTP session open.
  - Fix: hash the local copy against a second RETR before `ftp.delete`, or at least retry whole-file on any
    `ftplib.all_errors`.
  - Also, a log the running game still has open can be deleted mid-write (pull while the game runs).
- `toml` STORs lp3.toml in place (lp3_switch.py:258). An interrupted upload leaves a truncated toml on the SD.
  - Fix: use the same pattern as `put` (`lp3.toml_novo`, read back, rename).
  - Also, appended keys go to the end of the file, so they land in the last `[table]` if the toml ever gets sections.
  - Also, a pair without `=` raises ValueError (locks are still dropped).
- Option parsing: only `toml` strips `--host` and `--port` (bd9a67a3). With `get <dst> a b --host x`, the strings
  `--host` and `x` become file names ("not on the SD"). With `pull --host x name`, name = `--host`. A trailing
  `--host` with no value raises IndexError.
  - Fix: strip the options once in `__main__` for all commands.
- `take_locks` overwrites a lock older than 30 min that another session may still hold, then `drop_locks` deletes
  it. There is also a check-then-write race between two sessions. Fix: write a unique token, and remove only a lock
  that holds your token.
- `push` prints "old one: sd-antigo-..." even when there was no old NRO. If the second rename fails after the first
  succeeded, the SD has no lp3-nx.nro (no rollback).
- The shader_capture copy assumes `out/renut_shader_dump` exists and that the folder holds no subfolders.
- The BMP-to-PNG truncation check works: short rows raise IndexError, a short header raises struct.error.

### L5 (low): PowerShell wrappers
- `$LASTEXITCODE` after `native | Select-String | ForEach-Object` (lp3_build_queue.ps1:9-11) and after
  `| Select-Object -Last 15` (lp3_variant_cache.ps1:34-35) is correct in PS 5.1. Cmdlets do not reset it, and
  `-Last` does not stop the upstream command early (`-First` would). No bug.
- lp3_variant_cache.ps1:33 globs `logs-teste1*`, which matches teste1, 10, 11, 13, 13b, 14 and 14b. It misses
  teste2-9 and any future teste2x, while the header says "logs-*". Fix: `logs-*`, or pass the folders explicitly.
- Both wrappers fall back to a fixed `4` jobs outside the queue. AGENTS.md says never fixed numbers. It is only a
  fallback, but a direct run will not follow the RAM limit.

### L6 (low): lp3_diag.h (app) capture details
- A capture is written on the worker and `capture_pending` is cleared after it. The handshake is correct, and
  Capture's static `chains` buffer is protected by `capture_mutex`. CaptureFrame has a 1 s timeout, and Stop() runs
  before ShutdownRenderer, so the join cannot hang on a missing Present.
- `frame_note` checks `out.good()` before the stream is closed or flushed (lp3_diag.h:253), so a failed final flush
  is reported as success. That is one candidate (unconfirmed) for test 14b's truncated captura_118.bmp. Another is a
  pull while the file was being written. Fix: `out.close()`, then test `out`.
- Numbering scans `registros/` only. If the registros folder is moved off the SD but quadros/ is not, captura_001.bmp
  and later frames are overwritten. At 999 captures, captura_999 is overwritten every time.
- `RexGuestCallChains` now runs on the diagnostics thread instead of the UI thread. Whether it is safe to walk guest
  threads from there is unconfirmed: it was not reviewed.

### L7 (low): XNotifyListener by-id miss resets a shared signal
xnotifylistener.cpp:93. Resetting the event while other notifications stay queued means a second thread waiting
"any" on the same listener misses them until the next Enqueue. In LP3, Wwise's listener is probably its own, so this
is unconfirmed. `front()` is safe: the empty case returns earlier.

### Diagnostics cost in normal play (checked; nothing significant)
- `[lp3 tex] upload` (textures.cpp:763-778): at most 48 lines, then one static compare per DXT upload. Fine.
- Drawlog bookkeeping (draw.cpp:4720, 4800, 13340, 13590): `DrawLogFrameLocked` returns at its first static test when
  `banjo_renut_diag_draw_log_s <= 0`. Between `_s` and `_until_s`, every textured draw calls `steady_clock::now()`.
  That cost applies only while the drawlog is enabled. `g_drawlog_tex_mask` can hold a previous drawlog frame's slots
  for a chain-reused first draw (cosmetic).
- `g_view_sync` atomics: one relaxed add per SyncColorViewLocked (per resolve), not per draw. The 10 s census line
  returns when everything is zero.
- New log lines in ClearTargets and SyncColorViewLocked are capped (4 or 8). The strip line is capped at 4.

## Things reviewed and found sound
- PipelineKey 296 -> 312 bytes:
  - sasrt_words sits at offset 212, so v7 = 212 + 80 + 4 padding = 296 and v8 = 212 + 96 + 4 padding = 312;
  - `sizeof % 8 == 0` holds (KeyEqual, SameBytes);
  - every memcmp, memcpy, XXH3 and SameBytes use `sizeof`: HashKey, KeyEqual, spec pending, FastPipeline, PipelineReuse
    (now sized from the key), MakeKey's memset;
  - PipelineMemoHash reads only the first 64 bytes plus fixed fields;
  - `Specialised()` iterates the whole array.
- v7 -> v8 conversion: the 296 key bytes are copied, resized to 312 with zeros, and the trailing record bytes are
  kept. The memset of [20]-[23] (offset 292..308) is redundant but in bounds. The header is rewritten as v8, and
  DecodeRecord clears [20]-[23] with the A/B off.
- Word indexing:
  - console: `(r < 8 ? 12 : 16) + r/2` gives 12-15 and 20-23;
  - pipeline.cpp: `16 + r/2` for r 8-15 gives 20-23;
  - the tool reads `sw[16 + r//2]`;
  - glsl_opt slot() covers v[24..27] and v[0..3] for r 0-15, which matches SharedConstants (texture_indices[0] = v[0..7],
    sampler_indices = v[24..31]);
  - fc_id gives 950-957 and 978-985 on all three sides.
- Spec array: at most 256 + 74 = 330 entries with every option set (926 is pushed twice), against 348 slots.
- SpecKeep compares fetch constants by the full `textureFetchMask` of both shaders, with the same bits (20-28 and
  13-19) the new words read, so kept answers cannot go stale for r 8-15.
- Variant keys:
  - plume's loadVariant and the tool's variant_defines take only the constants a stage declares, so an old shader
    without 978-985 keeps its variant key;
  - the tool's off-half variants and the --round-guess variants include 978-985 consistently;
  - LIST_KEY_SIZES[8] = 312, and OFF_SASRT_WORDS 212 + 96 fits in it.
- The fetchconv idempotence test also stops on `g_sasrtConvKnown`. Shaders with no fetch constant above 7 come out
  byte-identical.
- SyncColorViewLocked's `++surface->writes` after the encode ends the spared state, so no repeated copy happens.
  `!spared` correctly bypasses the in-sync shortcut. `writes` never goes backwards on HostSurface objects reused
  through RetireTarget and BuildTarget, so the UINT64_MAX default cannot match by accident.
- The ClearTargets static vectors are not re-entered: the recursion at 15594/15606 returns before they are used, and
  BindTargets does not reach ClearTargets.
- Strip rule: `static const` cvar read on the first call (kInitOnly, after config load). Multisampled targets return
  earlier. Shadow maps and post-process buffers keep their earlier rules.
- StackedResolveSource bounds: `height % d == 0`, `slice_rows >= h`, `layers = min(depth, d)`, and the box stays
  within slice z.
- Input: the capture chord bit (1 << 11) does not collide with others. The chords are dispatched from the unstripped
  `held`. The 500 ms dedupe across slots works, and the late-press log is harmless.
- SDK lp3_diag.h: one mutex. NoteRead exits early for non-.bik paths. `front()` and empty handling are fine. S() is
  out of line for the DLL.
- lp3_sheet.py: hardcoded 1280x720 BMP size. Truncated BMPs are skipped by size.
