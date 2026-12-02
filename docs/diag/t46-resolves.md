# t46: the 1280x720 resolves (2026-11-29, read-only, Opus; recipe for Sonnet)

Plan: light. Only `app/src/renut_engine/gpu/render/draw.cpp`, `app/src/lp3_bench_impl.h`, `tools/lp3_bench.toml` and
three new scripts. No generated code, no codegen. One live int cvar (bitmask), **default 7 for the test** (3 if F2.0
fails, see F2). Toml-only change sent with it: `lp3_ue3_shadow_filter_bias = -1`.

Evidence: logs-teste45 `lp3_001.log` 01:28:12-14 (24-25.6 fps, GPU 33.6-35 ms, static heavy scene), and the drawlog
burst of logs-teste37 `lp3_001.1.log` (851 resolve lines, frames 2427-3515; used frame 3512, full chain below). No
`[trace] resolve` exists in any log (banjo_renut_diag_resolve_trace was never on with this chain); the drawlog has the
same data plus the draws and their textures.

---------------------------------------------------------------------------------------------------------------------
## 1. How renut executes a guest resolve (answers)

- `ResolveTargetsLocked` (draw.cpp:18702) -> colour branch :18879. Destination = `GetResolveTextureLocked(va,
  surface->format, surface->scale, ...)` (textures.cpp:2479 -> `ResolveTarget` :1251; alloc = `scale.Size(w/h)`,
  :835/:1279). **The destination is allocated at the source's host scale (960x540), never at 1280x720.** The copy rect is
  `ScaleRect(src, surface->scale)` (:18967). So (a) "do it at 960x540" is already the case.
- Why "1280x720" in the profile: the resolve label is built from `surface->width/height` = guest size
  (draw.cpp:18734); draw labels use host size (`draws 960x540 ...`). **3.459 M px = 6.7 passes of 960x540 a frame**,
  not 3.75 copies of 720p.
- Format 77 = plume `RenderFormat::R10G10B10A2_UNORM` (enum at thirdparty/plume/plume_render_interface_types.h:92;
  index 77). It is the host image of the guest view **0x36** (`2_10_10_10_AS_16_16_16_16`, surface BBCAB370) over the
  scene's EDRAM. The scene itself is drawn through view **0x3F** (7e3, host fmt 10 = RGBA16F, surface BBCAB2F0).
  Destination 44813E40 has guest format 54 (`2_10_10_10_FLOAT_AS_16_16_16_16`).
- Per resolve through 0x36, renut does up to **3 things, all timed under "resolves | colour 1280x720 format 77"**:
  1. `SyncColorViewLocked` (draw.cpp:18195): 3F drawn since -> **7e3 encode pass** (view_fp10_encode_ps, full
     960x540, :18307-18336) from BBCAB2F0 into BBCAB370. Before it, `if (surface->handed)
     DepthHandOverBeforeBindLocked(surface, nullptr, 0)` (:18285) = **copies out any resolve still left in BBCAB370's
     image** (materialise, cause "other").
  2. the copy itself: colour hand-over (`HandOverResolveLocked` :17698, kameo-nx banjo_deko3d_color_handover) leaves
     it in BBCAB370's image (zero copy) when whole/same size/format; else `DrawResolveCopy` (:18154) draws it.
  3. later, `MaterialiseLocked` (:17619) draws the left-out copy when something binds BBCAB370 — and that GPU time is
     charged to whatever label came last (clears and BindTargets do not mark when diag_gpu_shaders is on), usually this
     resolve's label.
- Keys asked about: `banjo_renut_resolve_skip` on, skipped 0 colour/0 depth (the source always changed).
  `banjo_d3d_api_resolve`, `banjo_gpu_resolve_draw`, `banjo_gpu_resolve_clear_merge` belong to the masseffect native
  Vulkan renderer (me/masseffect/masseffect_native_targets.cpp), **not the renut path LP3 uses**: no effect here.
  Existing zero-copy modes: `banjo_deko3d_color_handover` (on), `banjo_deko3d_depth_handover` (on),
  `banjo_deko3d_resolve_keeps_target` (on), `banjo_renut_depth_words_lazy` (on). There is no "lazy encode".

t45 01:28:12 census (10 s, 257 frames):
```
colour hand-over: 4106 not drawn, 2925 binds of a target's image, 1897 taken at a whole clear; 2057 drawn after all;
  153 lost; drawn after all for: draw writing the target 258, sampling with target bound 0, other 1799;
  drawn at once: format or kind 641
resolve views: 923 7e3 encoded (3.6 a frame)      colour resolves drawn 3863 (15 a frame)
depth hand-over: 618 not drawn, 616 drawn after all (other 616); 1285 depth resolves without words
profile: resolves colour 1280x720 f77 2.409 ms 3.459 Mpx | PS BC4654D7 (restore) 2.8 draws 1.458 Mpx 0.517 ms |
         depth resolves 0.842 ms 1.778 Mpx | colour 640x360 f10 0.323 ms 0.470 Mpx | 320x180 f10 0.289 ms 0.354 Mpx |
         colour 1280x720 f20 0.203 ms 0.518 Mpx | PS 7785813256160F7E (shadow projection) 1.705 ms
```

---------------------------------------------------------------------------------------------------------------------
## 2. The frame's resolves (t37 frame 3512; t45 01:28 has 2.8 shadowed lights a frame, same chain)

UE3 per shadowed light: **save** the HDR scene (resolve 0x36 -> 44813E40), shadow depth into EDRAM, light
attenuation into the 8888 view BBCAB470 (cleared white `C F`, which renut also applies to the alias BBCAB370; the 7e3
alias is spared by lp3_renut_clear_spares_7e3_alias, draw.cpp:17404), **restore** (PS BC4654D7 draws 44813E40 back into
BBCAB370), then lighting into BBCAB2F0.

| # | Source (guest, host) | Dest (gf) | Host px | Reader(s) | Today on host | Skip / scale / alias / merge |
|---|---|---|---|---|---|---|
| C1 | BBCAB370 0x36 1280x720, f77 (save, 1 per shadowed light: 2-3/frame) | 44813E40 (54) | 960x540 | only the restore PS BC4654D7 into BBCAB370 | encode + hand-over, then **copied out at the 8888 `C F` alias clear** (cause other) | **F1**: alias whole clear takes the image (zero copy). Phase 2 F3: whole save dead on host |
| C2 | same, last of frame (after the biased C5) | 44813E40 (54) | 960x540 | DOF downsample 8737CA74, tonemap 4D44F6C8 | encode + hand-over; **copied out next frame by the first save's encode** although that save overwrites 44813E40 whole | **F4**: drop, do not copy |
| C3 | restore draw PS BC4654D7 (not a resolve): 44813E40 -> BBCAB370, rect list 4 verts, blend 00010001 (ONE/ZERO), mask F, dc 00700770 (no Z/stencil) | — | 960x540 | next save's encode overwrites BBCAB370 | full draw, 0.517 ms | **F2**: swap the images back (zero cost), if F2.0 proves identity |
| C4 | BBCAB470 0x06 1280x720 f20 (attenuation, 1 per light) | 44813DC0 (6) | 960x540 | lighting PS 21039700, 64811575, A4AA1F18, 82D305EE ... into BBCAB2F0 | hand-over; next `C F` is whole -> taken | already zero copy |
| C5 | BBCAB2F0 0x3F f10, bias -5 | 44813E40 (54) | 960x540 | 7680CFCC, 888FE288 (scene colour for translucency/distortion) | drawn (bias needs a draw, :18922) | keep (phase 2 H: fold bias into reader exp) |
| C6 | BBCABCF0 640x360 f20 x6 | 44813800/840 | 480x270 | 03FE0A68 (fog/light shafts) | hand-over + whole-clear take | already zero copy |
| C7 | bloom/DOF chain BBCA02F0 640x360 f10 b-4, BBCAB5F0 320x180 f10 b-5 x8, BBCAB7F0 640x360 b0/b-5 | 44813A80/AC0/B00/B80/BC0 | 480x270, 240x135 | F1A6B771, A04ED5E6, 07DEB2C3, 3A34F86A, BC20793B, B0A2CA1F, 2A2CA189, 4D44 | drawn (bias) | keep (H) |
| C8 | BBCAB470 f20 post ping-pong x3 at the end | 44813DC0, BBCA0370 | 960x540 | 2523B0EF, C77695D3 write the same target they read | materialised (cause 7, ~1/frame) | keep (G: take at a whole opaque draw, later) |
| C9 | BBCAB570 16x512 f20, BBCA86F0 128x128 | 44813D40, BBCA8670 | tiny | LUT, minimap | — | ignore |
| D1 | depth BBCAB1F0 1280x720 (D24S8) | BBCAB170 (23) | 960x540 | shadow projection 77858132/02F85196, fog 3F2F1DEA/1FEDA708, DOF 8EE9EA10/8737CA74 | hand-over, then copied at the first stencil-only clear `C 20` (cause other) | **keep**: later draws write stencil while sampling it (feedback hazard on the packed image) |
| D2 | depth BBCABA70 800x688 (host 600x516), rects whole / 800x416 / 544x288 / 288x288 / 160x160 / 96x64 | 448138C0 (22) | up to 600x516 | 77858132, 02F85196 | partial rects drawn; whole ones handed then copied (why: census) | t46 census only; partial-rect hand-over changes the texels outside the rect: not exact |

Format-77 bucket at 01:28 ~ 2.8 saves x (encode + copy) + C2 encode + C2 next-frame copy ~ 7.6 passes, observed 6.7.

---------------------------------------------------------------------------------------------------------------------
## 3. The change: `lp3_renut_resolve_copies` (int bitmask, live, default 7)

Define next to lp3_renut_flare_half (draw.cpp:202-212 pattern: REXCVAR_DEFINE_INT32 + `std::atomic<int32_t>` +
RegisterChangeCallback, clamp 0..7):
```
// lp3-nx (2026-11-29, docs/diag/t46-resolves.md): resolve copies left out. 1: a whole clear through an EDRAM alias
// takes the image of a resolve left in it; 2: a resolve whose destination holds an earlier resolve of the same source
// and is overwritten whole drops it instead of drawing it first; 4: the UE3 scene restore (PS BC4654D7) of a taken
// image gives the image back. 0: as t45. Live
REXCVAR_DEFINE_INT32(lp3_renut_resolve_copies, 7, "Banjo/Renut", "...").range(0, 7);
std::atomic<int32_t> g_lp3_resolve_copies{7};
```

### F1 (bit 1): alias whole clear takes the image — ClearTargets alias loop, draw.cpp:17399-17442
Before `!BindTargets(a)` at :17421, insert:
```
if (alias->handed && (g_lp3_resolve_copies.load(relaxed) & 1)) {
  Lp3MatCause(kLp3AliasClear);                       // census only (see 4)
  DepthHandOverBeforeBindLocked(alias, &alias_rect, 1u);   // whole + fills -> TakeImageLocked; else materialise
  Lp3MatCause(kLp3Other);
}
```
Why exact: the same rule as the main target (:17279-17282: "a whole clear of the target gives the image to the
destination"); `DepthHandOverBeforeBindLocked` (:17780) takes only when the rect is whole and the generation/writes are
the handed ones, and materialises every other holder. The alias loop's own clear then fills the swapped-in image whole.
`BindTargets(a)` afterwards finds `handed == 0`. Do NOT touch the spared-7e3 branch (the 0x3F alias is never cleared).
Gain: one 960x540 copy per shadowed light (~2.8/frame = 1.45 Mpx ~ 1.0 ms at the bucket's 0.70 ms/Mpx).

### F2 (bit 4): restore by swap — draw paths, before `HandOverBeforeDrawLocked` (draw.cpp:12503 and :14943)
**F2.0 (mandatory before coding):** prove BC4654D7429A2FF0 is an identity copy: read its translation
(`out/deko3d_shaders/glsl_opt/ps_BC4654D7429A2FF0*.glsl` or the pak via tools/lp3_shader_pak.py) — one fetch of slot 0 at
the pixel's own texel (point or exact texel centre), written unchanged to oC0, no constants applied; and that a 54-format
fetch of a 77 image written to a 0x36 target round-trips the bits (the 7e3 -> float -> 7e3 path; alpha 2 bits). If any of
that does not hold: drop F2, default 3, say so in the commit.
Conditions (all; otherwise draw as today and count the reason): bit 4; the draw's PS hash == 0xBC4654D7429A2FF0;
one colour target S, no depth/stencil write (dc bits as HandOverBeforeDrawLocked computes `writes` = false); blend
copy, mask 0xF; slot 0 texture D with `D.held_current` and `D.held` same host size/format/samples as S; D was taken
**from S** at a whole clear and S got no other write since (record in TakeImageLocked: `d.lp3_taken_from = &s;
d.lp3_taken_writes = s.writes + 1` — the clear does `++writes` once; check `S->writes == D.lp3_taken_writes`).
Action: `SwapDepthImageLocked(*S, *D.held)` (S gets the bits back), `D.held_current = false`, then re-hand D from S
exactly as HandOverResolveLocked :17744-17753 does (`handed_from = S; handed_generation/writes = S's after ++S->writes;
handed_color = true; ++S->handed; g_handed.push_back; ++g_texture_epoch; BumpTextureBindings`), `S->write_seq =
++g_surface_write_seq`, and skip the draw (use the same early-return point lp3_renut_skip_flare_veil uses). Count it.
Gain: 2.8 draws x 960x540 = 0.517 ms measured.

### F4 (bit 2): drop an overwritten hand-over — ResolveTargetsLocked colour branch, draw.cpp:18883
Replace `SyncColorViewLocked(surface);` by: compute `ClearRect pre; const bool pre_fits = fit(dest, pre);` on copies of
`dest_x/dest_y` (fit clamps them: use locals), then
```
if ((g_lp3_resolve_copies & 2) && pre_fits && dest->handed_from == surface && dest_level == 0 && dest_slice == 0 &&
    dx == 0 && dy == 0 && pre.x2 - pre.x1 >= int32_t(dest->width) && pre.y2 - pre.y1 >= int32_t(dest->height) &&
    dest->dimension == TextureDimension::Tex2D && !dest->stacked) {
  UnhandLocked(*dest);              // its content is replaced by this resolve; nothing runs between
  dest->resolve_signature = 0;
  ++census.dropped;
}
SyncColorViewLocked(surface);
```
Other holders of `surface` still materialise inside SyncColorViewLocked. Same rule HandOverResolveLocked already uses
for `!can && covers` (:17731-17738). Gain ~1 copy/frame (~0.36 ms).

Total expected in the 01:28 scene: ~1.9 ms GPU of 35 (~5 %; 24 -> ~25.5 fps). Modest; the census decides phase 2.

---------------------------------------------------------------------------------------------------------------------
## 4. Census: `[LP3 resolves] 10 s` (one line + one top line)

Atomics in draw.cpp; print at the end of `LogViewSyncCensusImpl` (draw.cpp:18184, already called every 10 s from
banjo_renut_tuning.cpp:1762, no tuning.cpp edit). **Do not pass new causes to CountHanded**: g_color_handover and
g_handover are `[10]` (banjo_renut_tuning.cpp:939-940). Keep `g_materialise_cause` as is; add a separate
`g_lp3_mat_cause` (0 draw writes, 1 sampled with target bound, 2 alias clear, 3 encode in SyncColorViewLocked,
4 depth/stencil clear not taking, 5 retire, 6 other), set around the existing sites (:2559/:2565 -> 0, :18580 -> 1,
F1 site -> 2, :18285 -> 3, ClearTargets :17277/:17281 -> 4, DepthHandOverBeforeRetireLocked -> 5), read in
MaterialiseLocked.
Px = host pixels (`alloc_width*alloc_height` or the rect). MB = px x bytes (f77/f20 4 B, f10 8 B, depth 4 B float).
```
[LP3 resolves] 10 s (lp3_renut_resolve_copies 7): colour 3863 resolves: left 1200, copied now 900 (466.6 Mpx host, 1866 MB), biased 1300 (...);
  7e3 encodes 923 (478.5 Mpx); copied later 2057 (draw writes 258, sampled 0, alias clear 1400, encode 260, clear 0, retire 0, other 139) = 1066 Mpx;
  new: alias-clear takes 720, overwritten dropped 257, restore swaps 720 (refused: not taken 0, other writes 0, state 0, PS 0);
  depth 1300 resolves: left 618, drawn 682 (partial 640) = 400 Mpx; copied later 616 (stencil/depth clear 600 [stencil kept 600], other 16)
[LP3 resolves] top dests (host Mpx copied+encoded, 10 s): 44813E40 960x540 f77 900.1 | 44813DC0 960x540 f20 130.0 | 448138C0 600x516 depth 210.3 | ...
```
(numbers illustrative). "stencil kept" = the depth take refused because `stencil_used` and the clear leaves stencil
(:17784): tells whether D2 is worth a phase 2. Top dests: a small `std::unordered_map<u32, {u32 w,h,fmt; u64 px}>`
filled on the render thread under a mutex, swapped and cleared at the print, 6 largest.

---------------------------------------------------------------------------------------------------------------------
## 5. Bench and whitelist

`app/src/lp3_bench_impl.h` Validate (:114-123, the `'i'` list): add `name == "lp3_renut_resolve_copies" ||  // lp3-nx
(2026-11-29, t46-resolves.md)`.

Append after test 19 in `tools/lp3_bench.toml`:
```
[[test]]
id = 20
name = "RESOLVE COPIES 0 / 3 / 7"
help = "STAND STILL IN A HEAVY LIT SCENE WITH LAMPS. SCREENSHOT EACH STEP: LIGHTS, SHADOWS, DOF, BLOOM AND HAZE MUST LOOK THE SAME."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_resolve_copies = 0 }, { lp3_renut_resolve_copies = 3 }, { lp3_renut_resolve_copies = 7 }]
```
(If F2 is dropped: `"RESOLVE COPIES 0 / 3"`, steps 0 and 3.) Test 15 (shadow filter bias 0 / -1) already exists.

---------------------------------------------------------------------------------------------------------------------
## 6. Toml sent with t46 (no build): `lp3_ue3_shadow_filter_bias = -1`
Live (lp3_ue3_settings master is on). It lowers the shadow-filter quality of PS 7785813256160F7E (shadow projection,
1.705 ms at 01:28, the top draw). Attribution with two changes in one test: the resolve change shows in the census
(takes/drops/swaps) and the `resolves | colour 1280x720 format 77` + `PS BC4654D7` profile lines; the filter bias shows
in the `PS 7785813256160F7E` line and bench test 15. Set by the send script with `lp3_switch.py toml` (keeps the old
toml in diagnostico\toml\). The t42 crash was KickLocked, not this setting (ESTADO line 489).

---------------------------------------------------------------------------------------------------------------------
## 7. Scripts (copy of t45 with teste45->teste46, t45->t46, push tag teste44->teste45)

`tools/lp3_build_t46.ps1`
```
# lp3-nx t46: build only, then the package copy.
Set-Location (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\lp3_build_queue.ps1"
if ($LASTEXITCODE -ne 0) { Write-Output "build failed"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste46.nro"
Copy-Item "F:\ClaudeAUX\lp3\app-out\switch\renut.nro" $dst -Force
Write-Output ("package: {0} {1:N0} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
```
`tools/lp3_send_t46.ps1`
```
# lp3-nx t46: NRO (push, old one kept as sd-antigo-teste45-...), lp3_bench.toml (put, read back), toml shadow filter -1.
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste46.nro"
& $py tools\lp3_switch.py push $nro teste45
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put tools\lp3_bench.toml lp3_bench.toml
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py toml lp3_ue3_shadow_filter_bias=-1
exit $LASTEXITCODE
```
`tools/lp3_pull_t46.ps1`
```
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste46
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste46 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
```
Build and send through the fila (AGENTS.md), MTP/FTP locks as usual.

---------------------------------------------------------------------------------------------------------------------
## 8. Risks and what to look at

- **Stale image** (F4): if the resolve after the drop is not drawn (DrawResolveCopy fails, ResolveCopyPossible false),
  44813E40 keeps an older image instead of the materialised one. Guarded by `pre_fits` + whole cover; log once
  "[LP3 resolves] dropped hand-over but the resolve was not done" if the colour branch ends without hand-over or draw.
- **Flicker / wrong light** (F1, F2): if a take happens while a reader still needs S's content as it was. F1 uses the
  existing take rule (generation + writes). F2 depends on F2.0; wrong identity = banding or darker scene under each
  shadowed lamp, heat haze off. Bench test 20 step 3 vs 7 shows it.
- **DOF / bloom wrong**: C2's readers (8737CA74 DOF, 4D44 tonemap) read 44813E40 after C5/C2; F4 only touches the
  frame's first save, F1/F2 only the save/restore pair. A wrong DOF or blown-out bloom = regression -> 0 in the toml.
- Hand-over counters change meaning (fewer "drawn after all, other"); compare with the new census, not the old line.
- Not attempted here (phase 2, by the census): F3 lazy save (skip the save's encode when its destination is only read
  by the restore; ~1.0 ms), H bias folded into the reader's exp adjust for the bloom chain (~0.6 ms), G take at a whole
  opaque draw for the post ping-pong (~0.2 ms), D2 shadow-map hand-over.

ESTADO "Já tentado e descartado" has no resolve-copy attempt (t9 view_prefer_7e3, Fix B bias, t24/t25 DOF scale were
correctness, not cost); nothing here repeats them. lp3_renut_clear_spares_7e3_alias and view_prefer_7e3 stay as they are.
