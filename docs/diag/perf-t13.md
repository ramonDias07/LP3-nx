# LP3 test 13 performance (progressive notes)

Log: trabalho/diagnostico/logs-teste13-2026-11-25/logs/lp3_001.log (NUL-stripped copy: scratchpad t13.log / t13s.log).
Toml on the SD during the run: diagnostico/toml/lp3-20261125-071703.toml (log info, smaa, drawlog 15..170 every 200, resolve_trace).
Drawlog pass summary: scratchpad drawlog_passes.txt (scratchpad drawlog.py).

## 1. The 10 s windows (gameplay)
| window | fps | draws/frame | GPU ms/frame | render thread ms | game thread wait on Swap frames-ahead (ms/s) |
|---|---|---|---|---|---|
| 07:07:23 | 14.5 | 321 | 49 | 9.6 | 602 |
| 07:08:14 | 7.4 | 710 | 133 | 11.9 | 827 |
| 07:09:24 | 11.6 | 234 | 88.5 | 6.1 | 876 |
| 07:09:34 | 11.4 | 238 | 87.2 | 6.2 | 876 |
| 07:09:44 | 11.4 | 236 | 87.0 | 6.4 | 880 |

- CORRECTION to the brief: it is NOT 3000-6000 draws a frame. "N draws" in the 10 s line is per 10 s; divided by the
  game frames it is 230-710 draws a frame (the drawlog confirms: frame 1791 = 720 draws, 2391 = 236 draws).
- GPU-bound: the game thread spends 80-88 % of each second waiting on Swap's frames-ahead limit (rr6_frames_ahead=1),
  fences 0, render thread 6-12 ms. GPU time = sum of each command list's timestamp span (backend/video.cpp:838-853),
  so it is real GPU execution time (CPU gaps between lists excluded; gaps inside a list would count, but there is
  1 list a frame: "command lists submitted at a kick 114" per 114 frames).
- (superseded by the full table below: the 236-draw windows are after the quick menu opened at 07:08:55; before it,
  GPU scales with draws and with vertices, ~165-200 us a draw, ~22-27 ns an index-vertex.)

### Full window table (scratchpad, from the 10 s lines)
Pre-menu gameplay 07:07:23-07:08:44: draws/frame 203-738, GPU 49-137 ms, ~165-200 us of GPU per draw, roughly
GPU ~= 15 ms + 0.17 ms x draws. After 07:08:55 the quick menu is open (see 5): 234-238 draws, GPU 87-94 ms.

## 2. The console was HANDHELD at 460.8 MHz GPU (RAM already 1600 MHz)
rex/rex_stderr.log: "[apm] starting point: config 0x00020003, GPU 307.2 MHz" then "SET configuration 0x92220008 ...
GPU 460.8 MHz ... memory stays at 1600.0" (banjo_gpu_boost, app/src/cpu/banjo_enhancements.cpp:208; switch_apm.cpp only
acts when apmGetPerformanceMode is Normal = handheld). Docked would be 768 MHz GPU + 1600 RAM (1.67x GPU clock).
Deadpool's "30 fps" is quoted at 460.8/1331 handheld 720p and 768/1600 docked 1080p (its README:130-148).
WARNING for a docked test: katamari_switch_defaults.toml:178-179 set banjo_renut_render_height_docked = 1080 and
banjo_renut_display_height_docked = 1080 -> docked would draw 2.25x the pixels. Set both to 720 for a docked A/B.

## 3. Drawlog frames (scratchpad drawlog_passes.txt, frame_totals.py)
| frame (time) | draws | index-vertices | depth-only draws / verts | colour draws / verts | distinct VS |
|---|---|---|---|---|---|
| 1791 (07:07:52) | 720 | 5.38 M | 291 / 2.52 M | 429 / 2.85 M | 47 |
| 1991 (07:08:22) | 703 | 5.25 M | 290 / 2.49 M | 413 / 2.76 M | 45 |
| 2191 (07:08:40) | 656 | 4.89 M | 285 / 2.56 M | 371 / 2.32 M | 49 |
| 2391 (07:09:11, menu open) | 236 | 1.83 M | 114 / 1.18 M | 122 / 0.65 M | 27 |
Frame structure (1791): 128x128 clear+resolve (luminance); depth prepass 284 draws (no PS) into 1280x720 D24S8;
base pass 323 draws, 46 PS, 1280x720 fmt 10 (7e3 scene) GEQUAL depth (reversed Z, depth clear 0.0); depth resolve;
12 decals/emissive; ONE spot/sun shadow map 800x688 (6 draws, 92 k verts); 400x344 second shadow (2391: 36 draws,
354 k verts, PS 6E2F73BB); ~40 light quads (prim 13 quad list, additive 01000101) onto the 1280x720 7e3 scene;
post chain = 2x 640x360 + ~8 small passes (320x180 / 640x360 / 16x512 LUT) + composite 4D44F6C8 -> 1280x720 fmt 20,
then C77695D3 (full-screen, no depth) and the HUD (315CBA12, 768-vertex triangle list) -> front buffer BBCA0370.
=> The post chain is already small (quarter / sixteenth res). Only ONE shadow map pass of 6 draws (+ a 400x344 one).
   Half-res post or fewer shadow cascades would buy little. The cost is in the 1280x720 geometry passes:
   ~5 M index-vertices a frame through the VS twice (prepass + base pass use the same meshes: VS B2D63EF2 = 2.28 M,
   1B34C234 = 1.12 M) and ~22-27 ns of GPU per index-vertex at 460 MHz -- far above what X1 should need.
- Same mesh drawn twice (prepass + base) = UE3's bUseDepthPrepass / "depth-only pass" (r.EarlyZPass in UE4 terms).
  Disabling it in the game's ini (UE3 SystemSettings has no switch for it in 2009-2012 builds; it is
  bAllowDepthPrePass? to verify in LostPlanetGame ini) would remove ~2.5 M verts = ~45 % of the vertex load.

## 4. Abnormal (renut-side) costs found
a) Shader variants: the DKSH cache /switch/lp3-nx/deko3d_shaders.bin holds 468 variants (log line "[deko3d] DKSH
   cache ... 468 variants"). Deadpool ships 26,394 (its README:35,49). LP3 runs nearly every pipeline on its GENERIC
   variant: "618 stages given the generic variant meanwhile, 1 compiled and 104 read from the cache in the background,
   71 swapped in; background rests 99.0 s" (banjo_deko3d_background_compile_share = 10 -> uam rests ~19 s after each
   ~2 s compile). Steady state 07:09:24-44: "specialised bools: 1482 draws, 6612 of them on the generic pipeline while
   theirs was built, 0 pipelines built" every window -> never upgraded. 19-26 blocking compiles (5.3 s) also happened in
   play (deko3d.log: 19 "BLOCKING (a draw waits)", 26 "blocking (prebuild waits)"): the generic variant of ~34 shaders
   added since the cache was built is missing too (stage 4 "base N bytes" == N).
   Generic VS = run-time fetch-format switch (920-923), run-time bools (1000+), tessellation code (904) etc.;
   RR6 measured 3 post draws on generic = +1.2 ms GPU (docs/ultimate-fixes.md row 253).
b) Fast draw path 0 %: "to the full path because: diagnostics 52467" -- caused by the drawlog / resolve_trace
   (draw.cpp:11355-11356 `if (cfg.draw_log || cfg.census || ResolveTraceOn() || g_dump_fetch) return FastMiss(kFastDiag)`).
   CPU-only (render thread 6-12 ms), not the GPU; already fixed by removing the drawlog keys.
c) Not abnormal: per-draw copies (0 buffer copies, 16 image copies a frame), barriers (~39 fragment + 3 full a frame),
   memexport (4-11 draws a frame, 3-6 readback groups / 10 s), view syncs (~14 a frame, ~3 7e3 encodes),
   colour hand-over (~9 resolves drawn a frame), fence waits 0. None of these explain 50-130 ms.
d) Occlusion queries: only 4 query objects were ever answered ("logged++ < 4" in d3d/hooks/state.cpp:368 caps the log, so
   the volume is unknown), and the drawlog frames contain NO occlusion bounding-box draws (no draw with colour mask 0 and
   depth write off; every mask-0 draw is the depth prepass or a shadow map). LP3 does not appear to cull meshes by
   query the way Dishonored does -> real occlusion queries (dishonored-nx occlusion.cpp) are LOW priority here; first
   add a per-10 s counter of answered queries to confirm.
e) Anisotropy: "samplers made: 4096 without anisotropy ... (the game's own; banjo_renut_anisotropy_cap 0)": the game
   asks for none, so banjo_renut_anisotropy_cap / renut_anisotropic_filtering buy nothing.

## 5. The 07:09:04 hitch and the lost input
- The 10 s report came after 20.1 s: "86 game frames (4.28 fps), render thread busy 120.97 ms a frame"; [latency]
  "swap -> present ... max 9587.2", next window "input -> swap max 10321.5": the render thread was stuck ~9.6 s and the
  game thread waited on it (frames-ahead limit).
- Cause in the log: a chain of run-time uam compiles a draw waited for, 07:08:54.1 -> 07:09:05.0: "[deko3d] uam:
  BLOCKING (a draw waits) run-time variant (stage 4, 41576 bytes, base 41576 bytes 16e919ed...)" x 12 (blocking count
  7 -> 16 -> 19, 1548 -> 5170 -> 5343 ms), i.e. shaders with NO generic variant in deko3d_shaders.bin (base == size),
  plus 2 shaders new to the NRO ("Shader B94BD53997CDDB37 / 4477FC87FE085214 is not in the shader cache" 07:09:04.4).
  Each blocking compile also puts the console in boost mode (GPU at 76.8 MHz, plume_deko3d.cpp:2340).
- Made worse by SD contention: L3+R3 captures 097 (07:08:45) and 098 (07:08:55) each write a BMP, 2000 log lines and
  a stall dump that pauses every thread; meanwhile Wwise music reads of 32 KB took 268-1254 ms ([io] SLOW ...
  AkBnk_GLO_SND_WISE_Music_FTP.stm, 07:08:58-07:09:04).
- Lost input: "game menu: open" at 07:08:55.065 ("[LP3 menu] chord + and - (quick menu) detected", logged together
  with an L3+R3) and it stays open until 07:09:32.498, when it is closed and re-opened at once (8 chord lines in the
  same millisecond) and stays open to the end. sdk/src/ui/rex_app.cpp:339: "an application's full-screen menu (the game
  menu) owns every button while it is up". The menu is not drawn on screen (the other investigation), so the
  controller looks dead. Not a performance problem. Also "[clock] 998 ms ... process suspended (HOME)" at 07:09:14.

## 6. RANKED PLAN
All key names checked in app/src (REXCVAR_DEFINE_*); "built-in" = app/katamari_switch_defaults.toml compiled into the NRO.

### (1) toml-only, test 14
1. MEASURE FIRST (needed to split VS vs pixel vs blend cost; nothing in test 13 timed passes):
   renut_gpu_profile = 10.0
   renut_gpu_profile_counters = true
   banjo_renut_diag_gpu_shaders = true
   sasrt_gpu_diag_profile_vs = true
   Log: a profile block every 10 s, "  NN.NNN ms  draws 1280x720 color+depth" etc. (backend/gpu_profile.cpp:113-120),
   split by PS (and by VS for the no-PS prepass / shadow draws), with draws a frame, fragment invocations and Zcull
   words. Cost: some timestamps; does NOT disable the fast draw path (unlike the drawlog). Risk none.
2. Let the background shader compiler run (the CPU is 80-88 % idle waiting on the GPU):
   banjo_deko3d_background_compile_share = 100
   banjo_deko3d_variant_log = true
   Expected: the ~550 stages stuck on generic variants get their specialised code within minutes; gain unknown until
   item 1 says how much of the GPU the generic variants cost (RR6: +0.4 ms a full-screen draw on generic). Risk: more
   CPU on core 2 during play (harmless while GPU-bound); deko3d_variants.txt grows on the SD.
   Log: deko3d line "N compiled ... in the background" rising, "background rests" ~0, "swapped in" approaching
   "given the generic variant"; 10 s line "specialised bools: ... X of them on the generic pipeline" -> ~0.
3. Internal resolution 540p handheld (composite found: C77695D32754A122 is the last full-screen draw before the HUD
   315CBA12 in every drawlog frame 791-2391; 4D44F6C8 = the tonemap/LUT pass just before it):
   banjo_renut_smaa_after_ps = "C77695D32754A122"
   banjo_renut_smaa = false
   banjo_renut_render_height_handheld = 540
   (and for any docked run: banjo_renut_render_height_docked = 720 / banjo_renut_display_height_docked = 720; the
   built-in 1080/1080 would draw 2.25x the pixels.)
   Expected: -44 % of the 1280x720 pixel work (base pass, ~40 light quads, decals); nothing on the vertex work. If the
   profile shows the 1280x720 passes are vertex-bound, small gain. Risk: softer image; HUD stays 720 (ui_scale).
   Log: "[renut] internal resolution (handheld fixed 540 ...): N composites scaled up for the HUD" N ~ frames;
   GPU ms a frame vs test 13's 87-133. banjo_renut_smaa=false because it ran on 0 frames anyway ("SMAA ... 0 frames")
   and would cost GPU once the composite matches.
4. GPU-bound pacing (small, safe):
   banjo_deko3d_eager_kicks = false     (built-in true; Deadpool false)
   banjo_deko3d_kick_submit = false     (built-in true; banjo-nx console: +1.65 % GPU a draw with it)
   banjo_deko3d_latency_trim = true     (cuts the ~165 ms swap->present queue when GPU-bound)
   Expected: +2-3 % fps, latency 194 -> ~110-130 ms. Log: [latency] "input -> present"; "command lists submitted at a
   kick" -> 0.
5. Log noise (CPU/SD only, keep log_level = "info" for test 14 since the profile is needed):
   masseffect_io_warning_ms = 0
   masseffect_io_summary_s = 0
   switch_perf_count_calls = false
   (no drawlog / resolve_trace keys: they force 100 % full-path draws, draw.cpp:11355.) Don't press L3+R3 in the timed
   stretch (each capture = BMP + stall dump pausing every thread + SD writes).
NOT recommended for perf: anisotropy keys (the game uses none), Deadpool's safety keys (image keys, not perf; LP3's image
is now correct), spin_hint_yield (a codegen option, not a runtime cvar), masseffect_switch_ram_1600 (not in this build;
RAM already 1600), rr6_frames_ahead = 2 (GPU-bound: only adds latency).

### (2) code / tooling
A. Full DKSH variant cache, as Deadpool ships (26,394 variants vs LP3's 468) - biggest expected structural win:
   pull /switch/lp3-nx/pipeline_list.bin + deko3d_variants.txt after test 14, then on the PC
   tools/deko3d_variant_cache.py --generic --list pipeline_list.bin --variants deko3d_variants.txt
     --runtime-log <test 13/14 deko3d.log and lp3_001.log> --round-guess --sasrt-guess --merge <current cache>
   and ship the result (tools/package_switch.ps1:38 picks out/deko3d_shaders/deko3d_shaders.bin). --generic also fixes
   the ~34 shaders with no generic variant that caused the 07:09:04 hitch. Then set background_compile_share back to
   10 (or Deadpool's 5). Log: "DKSH cache ... N variants" in the thousands; "BLOCKING (a draw waits)" 0;
   "given the generic variant" ~0. Risk low (same pixels by design).
B. If the profile shows the depth prepass (+the base pass re-running the same VS: 2.5 M of 5 M index-vertices) is the
   bulk: find UE3's depth-only-pass switch. Coalesced_INT.bin is AES-encrypted (header a5 ab 82 f4...), so an ini
   override needs the key from default.xex or a hook that clears the SystemSettings field after load. Skipping the
   prepass in renut instead is risky (frame 2391 resolves the prepass depth before the shadow pass; gears2's prepass
   skip gave a black world). Gain up to ~40 % of vertex time; medium-high effort/risk.
C. Real occlusion queries (dishonored-nx render/occlusion.cpp): LOW for LP3 (no query bounding-box draws in the drawlog,
   4 query objects seen). First add a counter of AnswerOcclusionQuery calls per 10 s (d3d/hooks/state.cpp:339) to
   confirm.
D. Half-resolution post / shadow cuts: LOW. The post chain already runs at 640x360 / 320x180 and the shadow maps are
   800x688 (6 draws) + 400x344 (31-36 draws, ~0.35 M verts).
E. LP3-specific: the depth-only draws "with a pixel shader" (40 a frame, PS AA0607A6 / 6E2F73BB) are not dropped by
   banjo_gpu_depth_only ("0 drawn without it"): those shaders kill pixels or write depth; small.

### (3) Is the GPU time abnormal?
Not dominated by renut overhead paths: per-draw copies, depth/colour hand-overs, memexport waits, compute conversions,
barriers and view syncs are all small (section 4c). It IS abnormally slow per unit of the game's work: ~25 ns of GPU per
index-vertex and ~170 us per draw at 460.8 MHz for 230-720 draws of small guest shaders (hot VS B2D63EF2 is 284 bytes
of microcode, base-pass PS B27A8C20 1068 bytes). The one renut-side anomaly with evidence is that almost every pipeline
runs its GENERIC variant (468-variant cache, background compiles resting 99 s, 0 upgrades in steady state). Next to it:
handheld clock (460.8 vs 768 docked). Item 1 decides between vertex-bound (-> A, B) and pixel/blend-bound (-> 3).
