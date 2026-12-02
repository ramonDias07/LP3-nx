# Test 16: glow through geometry and silhouettes (read-only root-cause check, 2026-11-26)

Scope: no source edited, nothing built, console not touched. Evidence from `trabalho/diagnostico/logs-teste16-2026-11-26`
(log `logs/lp3_001.log`, captures 134-139), the test 15 draw log (`logs-teste15-2026-11-26/logs/lp3_001.2.log`),
`app/generated` (guest code) and `app/src`. Scratch files: `trabalho/diagnostico/glow-check/`.
"Measured" = read in a log, a capture or the code. "Inferred" = deduced, not observed on the console.
Guest references are `sub_<address>` with `app/generated/<file>:<line>`.

## Summary

| Problem | Root cause | Confidence | Fixed by the build now running? |
|---|---|---|---|
| 1. Glow visible through geometry | Every occlusion query is answered "1000 samples passed", so UE3 lens flares (drawn with the depth test off, hidden only by query coverage) are never hidden | about 70 % (alternative: light-shaft apply pass, about 20 %) | No |
| 2. Enemy / character as silhouette | Base-pass draws of skinned meshes dropped: their shaders were among the 58 not in the package ("no host shader") | about 85 % for the enemy, about 75 % for the character | Yes for these 58; the same thing returns at each first encounter of new content |

## Problem 2 (H1): silhouettes = dropped base-pass draws. Confirmed in timing and shader identity

Measured chain (`logs/lp3_001.log`):
- No missing shader and no dropped draw before 00:56:58. Capture 136 (00:56:45) shows the character fully textured.
- L3266 00:56:58.325 first missing shader, PS 57E6E39E5B3A3E09; L3307 "DRAWS NOT DRAWN: 23 (... no host shader 23 ...)".
- L3519-3525 00:57:13.4-14.6: PS 746E77AC, PS A2F9F47F, PS 64DF9970, VS 5092DF5250F87336 missing; L3482 374 and
  L3612 484 drops per 10 s.
- Capture 138 requested 00:57:20.002 (the silhouette frame). L3649-3678 00:57:20.0-25.4: 30 more missing shaders
  (PS DD3E2971 at L3652); L3768 9847 and L3884 6526 drops per 10 s, then 1067, 546, 108, 5139 (L3988-L4445).
- Drop path: `app/src/renut_engine/gpu/render/draw.cpp:13588-13594` (a draw with no host shader returns before it is drawn).
- Capture 138: the mesh is a flat shape filled with bluish haze, brightest near the light; rocks around it are crisp.
  This is what a mesh looks like when its depth prepass (vertex shader only, in the package) draws and its base
  pass does not: the fog (PS 84FA0D97) and the additive passes still land on its depth.

What the 58 are (inferred from the GLSL in `out/deko3d_shaders/glsl`: interpolator sets, samplers, and look-alike
shaders of the same family already drawn in test 15; lists in `glow-check/siblings-out.txt`):
- Skinned-mesh base pass (opaque, depth written): PS 746E77AC (family of 3F61E45B/173A412A, skinned VS 0EFF0D38),
  PS 57E6E39E (family of 07FD0E7F, skinned VS BF794E72), PS A2F9F47F and PS DD3E2971 (families of 401B18D7/A08A3580
  and 7BE02E17/845C0A49, skinned VS 8C49DBBA, the character family), and a new skinned VS 5092DF5250F87336
  (BLENDINDICES/BLENDWEIGHT + COLOR0) captured 27 ms after PS 64DF9970. A missing VS drops every pass of its mesh.
- Static base pass: PS 003383F3, 729A60B7, FD9825CA, 03D66366, 87A4E8E5, DE940C1C, AD98E8F1 (family of the main
  cave PS B27A8C20), D5180C84, DF772BD1, F158EB0A; VS 1BB78031, 1F05C2AB, 34A4AE70.
- Translucent / particles (21 PS, 3 VS): 02E5B385, 02F11A7D, 04D0DFE4, 0F379F0A, 71C25927, 79290739, 888FE288,
  981E755D, 9F68FA24, A77DBCF3, BB2FF99F, C63792C2, C63A2856, C87B923B, D76D0587, D9D31BB5, DD2D5F5E, DDBFB2B5,
  FEE2F971, FF48F2EE, FFF39C34; VS 3B6AA268, A43693BB, 79D86F4F.
- Other: PS 71CC3719 (family of D84BA8AE: light-attenuation target with stencil), PS 0379103D and C59E0D10
  (full-screen filters), VS C376880D (a second lens-flare vertex shader), and 12 with no look-alike
  (PS 1CE20949, 7EF884FB, C625D11C, 9693128C, C67329E5, EEDABC13, DA7A25D0, AA7D0AEF, C012987B, 64DF9970;
  VS 7D21882A, F6B5B8FB).

Other causes asked about, and what the evidence says:
- Shadow projection through the new DrawIndexedVerticesUP hook: not the cause. PS 02F85196 (shadow projection, PCF)
  is drawn in 23 profile windows from 00:54:55 and PS 77858132 at 6 draws a frame from 00:56:16; capture 136
  (00:56:45) has both active and the character is textured (measured).
- Black attenuation mask / modulated shadows: no evidence. PS D84BA8AE is not drawn at all in test 16, and its
  variant 71CC3719 was one of the dropped ones. Not measurable without a draw log of that moment.
- Legitimate darkening: the light-shaft apply shader (PS 07DEB2C37E23A0EB) darkens occluders in front of the
  light (UE3 OcclusionMaskDarkness). A character between camera and light is darker by design (inferred).
- The hook itself was checked against the guest: `D3DDevice_DrawIndexedVerticesUP_hook`
  (`app/src/renut_engine/gpu/d3d/hooks/draw.cpp:199-219`) matches `sub_823E2A98` (`renut_recomp.100.cpp:379`).
  The guest calls BeginIndexedVertices with BaseVertexIndex = -MinVertexIndex and copies NumVertices vertices from
  data + MinVertexIndex * stride, so indices are relative to the start of the vertex data; the hook passes the data
  from its start with MinVertexIndex + NumVertices vertices (same result). The index size test `format & 4` equals
  the guest one (`rlwinm r11,r26,0,29,29`; the RHI caller `sub_82C0F1B0`, `renut_recomp.223.cpp:17173`, passes 1
  or 6). Indices are byte-swapped as guest words (`render/draw.cpp:5529-5532`, endian 1/2). Stride is the ninth
  argument in both. No defect found (by reading; not verified on a frame).

Will the next build fix it by itself: yes for these meshes (the 58 are in `out/deko3d_shaders/glsl`, 573 files;
`glsl_opt` still had 515 when checked, so confirm the final package holds 573). It is not a durable fix: every new
enemy, weapon or area will drop draws until its shaders are captured and built.

Confirm or refute in one run (next build, same route):
- `grep -a "DRAWS NOT DRAWN\|is not in the shader cache" lp3_001.log` around the encounter.
- Refuted if a silhouette is seen in a 10 s window with no "DRAWS NOT DRAWN" line. Then take a draw log there and
  look at the draws of the skinned vertex shaders (0EFF0D38 365DD805 3C4D99BE 4465CDF0 5092DF52 8C49DBBA B8145A6C
  BF794E72 D34C7C57 F9EAEC6C FEA68E9F): pixel shader, target, depth control.

Recipe (optional; makes this failure visible, does not remove the cause):
- `render/draw.cpp:13590-13593` (the "no host shader" drop; today it logs only inside a draw log frame, :13592): add key `lp3_renut_missing_shader_note` (default on) and one
  line per shader pair, at most 16 lines a run:
  `[LP3 gfx] draw dropped: no host shader for vs {:016X} ps {:016X} (target {}x{}, depth control {:08X})`.
- Durable fix (already listed in `docs/diag/levers-from-other-ports.md`): extract the material shaders from the
  game packages ahead of time instead of capturing them on the console.

## Problem 1 (H2): the glow is not hidden because no occlusion query has a real answer

Measured chain:
1. `AnswerOcclusionQuery` (`app/src/renut_engine/gpu/d3d/hooks/state.cpp:339-374`, `kQueryFakeSamples = 1000` at
   :323) writes 1000 to Total_A / ZPass_A of every issued query from the D3DQuery_GetData hook
   (`RENUT_D3DQUERY_GETDATA_HOOK(sub_823DD178)`, state.cpp near :657; guest `renut_recomp.49.cpp:534`).
   Test 16 log L228-231: "occlusion query 440375C0: 1 block(s) answered with 1000 samples passed".
   D3DQuery_Issue `sub_823DCEC8` (`renut_recomp.39.cpp:702`) is not hooked; nothing is counted on the host.
2. The query boxes are not even drawn: a draw with no colour write and no depth write is skipped as inert
   (`render/draw.cpp:13344-13354`, criterion `SasrtInertDrawLocked` :13046). Test 15 draw log: 377 lines
   "skipped inert draw: vs 4491C400 ps 00000000 dc 00700762" in 15 logged frames (about 25 a frame; depth test on,
   depth write off, no pixel shader = the occlusion-query draws).
3. Guest consumers:
   - `sub_82C0F760` RHIGetOcclusionQueryResult (`renut_recomp.256.cpp:18076`, GetData :18107, wait loop :18125-18141).
   - `sub_82A3E558` FSceneViewState::UpdatePrimitiveOcclusion (`renut_recomp.158.cpp:13648`): GetResult(wait) :13884,
     occluded = NumPixels == 0 :13890-13896, `history+16 = NumPixels * [View+4252]` :13900-13921. Second copy
     `sub_82890B10` (`renut_recomp.110.cpp:9701`). With 1000: nothing is ever culled.
   - `sub_82A39AA8` IsShadowOccluded (`renut_recomp.204.cpp:13859`, :13942): never occluded.
   - `sub_82A37ED0` GetPrimitiveCoveragePercentage (`renut_recomp.0.cpp:14056`, reads history+16 :14109), only
     caller `sub_825B3838` (`renut_recomp.132.cpp:4355`): coverage = pixels / projected-bounds pixel area, clamped
     0..1 (:4777-4847), smoothed (:4850-4883). With 1000 it is clamp(1000 / bounds area): never 0, and 1.0 for any
     source whose bounds project under about 32x32 pixels.
   - `sub_82B08218` lens-flare occlusion update (`renut_recomp.220.cpp:14821`, coverage through the
     ScreenPercentageMap :14952-14967, result at this+240) and `sub_82B08808` (`renut_recomp.8.cpp:14061`): the
     flare is skipped only when that update returns 0 (:14104-14108). `sub_82AE12D0` (`renut_recomp.177.cpp:14077`)
     is the same for particle systems (OcclusionPercentage).
4. The flare elements are drawn with the depth test off: test 15 frame 3259, lines 4417 and 4429-4445 of the draw
   log: `vs 073F81F192F18BFA` (LensFlareVertexFactory inputs) with `ps E5C7F46D1B7FBDDF | A582464AECB2E34C |
   FA748389B0B46B7A | 2798DBD4B60CF4EE`, `dc 00700770`, additive blend `01000101`. Coverage is the only thing that
   hides them.
5. Test 16: these flare shaders are drawn in every cave window (E5C7F46D 0.9-3.7 draws a frame up to 0.57 M pixels a
   frame, A582464A up to 0.63 M, 2798DBD4 about 0.4 M). The glow in capture 134 (00:55:45) is 73 s before the first
   missing shader, so it is not a dropped-draw effect. Capture 136 shows a flare star on the weapon lamp.

Inferred step: that the glow the user saw through the rock is one of these flare elements (the log cannot tell
which pixels a draw covered). Alternatives checked:
- Light shafts (about 20 %): the apply pass PS 07DEB2C37E23A0EB is new in test 16 (it is drawn through the
  DrawIndexedVerticesUP hook; 18 windows from 00:55:16, 0.1-0.9 M pixels a frame). Its three stages are all drawn
  (downsample 27295814 + F1A6B771 = blur A04ED5E6 = apply, in every window), its mask reads the scene depth, and its
  320x180 targets stay unscaled while it samples with normalised coordinates. No defect found by reading; a wrong
  mask would also show as glow over occluders.
- Depth test off by a mis-set depth control: the flare value `dc 00700770` is what the guest sets (UE3 draws flares
  without depth test); the soft-particle glow (PS A46E23D82BCCD775) has `dc 00700762`, depth test on. Not the cause.
- Wrong or blank depth texture at 0.75x: no evidence (fog 84FA0D97 and soft particles fade correctly in the captures).

Confirm or refute in one run:
- Without a code change (weak, shows presence only), in `/switch/lp3-nx/lp3.toml`:
  `banjo_renut_diag_draw_log_s = 95`, `banjo_renut_diag_draw_log_until_s = 160`, `banjo_renut_diag_draw_log_every = 60`
  (keys at `render/draw.cpp:109-116`), capture (L3 + R3) where the glow shows through rock, then
  `grep -a "vs 073F81F1" lp3_001*.log`: flare draws with `dc 00700770` in those frames = consistent with H2.
- With the small diagnostic of Recipe A (strong): `lp3_renut_query_samples = 1`. Coverage becomes about 0 for every
  flare while nothing is culled (the count is still non-zero). Glow gone = H2 confirmed. Glow still there = H2
  refuted, go to the light-shaft apply pass (draw log lines of `ps 07DEB2C3` and its two inputs).
- Do not test with `blur_renut_occlusion_queries = false`: GetData then never answers and the guest wait loop
  spins (state.cpp:343-349 note, test 4).

### Recipe A: diagnostic and stopgap (small)

`app/src/renut_engine/gpu/d3d/hooks/state.cpp:323`
- old: `constexpr u32 kQueryFakeSamples = 1000;`
- new: key `lp3_renut_query_samples` (int, default 1000, clamped 1..100000) read once; use it at :362-363 and in
  the log line at :370. One line, once: `[LP3 occlusion] every query answered with {} samples (lp3_renut_query_samples)`.
- Value 1 hides all flares and query-driven particle glows everywhere, also where they should be seen. It is a test
  and a stopgap, not the fix. Value 0 must stay impossible (everything would be culled).

### Recipe B: real occlusion query results (the fix; also the largest known GPU lever)

Backend support (measured): the deko3d backend of plume has query pools (`thirdparty/plume/plume_deko3d.cpp:1054-1083`,
16 bytes an entry: counter value then timestamp) and a generic counter report,
`Deko3DReportCounter(list, pool, index, counter)` (`plume_deko3d_commands.cpp:2293-2301`, `plume_deko3d.h:979-980`),
already recorded in draw order by `record::ReportCounter` (`gpu/banjo_renut_record.h:197`) and read back by the GPU
profile (`gpu/backend/gpu_profile.cpp:87-89` write, :236-256 read; the "M pixels shaded" figures of the test 16
log come from it). `DkCounter_SamplesPassed = 2` exists (`usogeral/devkitpro/libnx/include/deko3d.h:228`, report
:1320, reset :1322). Not yet exercised in this tree: counter 2 itself (the profile uses 10 and 3). Fallback if it
reads 0: counter 10 (pixel shader invocations) with a trivial pixel shader on the query draws.

Design (minimal, cvar `lp3_renut_occlusion_real`, default on; off = the 1000 answer of today):
1. Hook D3DQuery_Issue `sub_823DCEC8` (r3 query, r4 flags; BEGIN = 2 path `renut_recomp.39.cpp:729-822`, END = 1
   path :827-1036): run the original, then queue a mark in the same queue the draws take. Its callers use the
   direct entry (`sub_82C0EFF0` `renut_recomp.6.cpp:17466`, `sub_82C0F000` `renut_recomp.101.cpp:17666`), so it
   needs the same registration as 823E2A98 (see `docs/diag/gfx-images-t15.md`): entry in the hook list plus
   `tools/post_codegen.py` (direct_calls.py --redo). Alternative: hook the two RHI wrappers instead.
2. Render side: one pool of 2 x 1024 entries per frame in flight, entries zeroed when taken. BEGIN mark ->
   `ReportCounter(cmd, pool, 2*slot, 2)`; END mark -> `ReportCounter(cmd, pool, 2*slot + 1, 2)`; remember
   guest query address -> (pool, slot, draws seen between the marks).
3. While a query is open, bypass the inert-draw skip: `render/draw.cpp:13347`
   old `if ((dc & 6) != 6 && SasrtInertDrawLocked(device_state))` -> new `... && !g_lp3_query_open && ...`.
4. `AnswerOcclusionQuery` (state.cpp:355-364): replace the constant by
   `samples = end.value - begin.value`, ready when the timestamp word of the END entry is non-zero; scale to guest
   pixels (`samples * guest_area / host_area`, x1.78 at 0.75x, rounded up so 1 never becomes 0), because the guest
   divides by its own 1280x720 view (`renut_recomp.158.cpp:13900-13921`).
5. Safety rules: (a) a query with no host draw between its marks is answered 1000. This is required: the
   shadow-frustum queries of `sub_82A42058` (`renut_recomp.145.cpp:13261`, Begin :14003/:14243, End :14057/:14673)
   draw through `sub_82C14D88` -> `sub_823E2548` BeginIndexedVertices, which is still unhooked, so they would
   count 0 and every such shadow would vanish. (b) Not ready: wait up to `lp3_renut_occlusion_wait_us` (50000)
   inside `lp3_renut_occlusion_budget_ms` (400) per second, then answer 1000. (c) No slot left: 1000.
6. One limited log line (first 6 ten-second windows):
   `[LP3 occlusion] real results: {} queries, {} occluded, {} without draws, {} timed out, {:.1f} ms waited a frame`.

Cost (inferred unless noted): about 25 extra depth-only draws a frame in the cave (measured count of the query
draws skipped today) and 50 counter reports; negligible GPU time. The real cost is latency: UE3 asks for the
previous frame results at the start of the next frame and waits (`renut_recomp.158.cpp:13884`), so the render
thread can stall until the GPU reaches that point of the previous frame; with the GPU as the bottleneck this
mostly replaces idle time, with a CPU-bound frame it costs up to the wait limit. The gain is culling: today UE3
draws everything walls hide.

What the notes in this tree say about the dishonored-nx approach (`docs/diag/levers-from-other-ports.md:90-94`):
real query results in `src/renut_engine/gpu/render/occlusion.cpp`, keys `dishonored_renut_occlusion_queries`,
`_wait_us 50000`, `_budget_ms 400`; "the GPU drew what walls hide (3,600-3,900 draws a frame, 36 ms of GPU)";
"5 fps looking one way, 30 the other"; LP3 with the 1000 answer draws about 3000 a frame at 60 ms of GPU. Its guest
addresses are those of Dishonored; the LP3 equivalents are the ones in this report (batcher flush `sub_82A3CD78`
`renut_recomp.45.cpp:13390`: Begin :13483, draw `sub_82C11358` :13495 -> hooked DrawVertices `sub_823E2B38`,
End :13499; harvest `sub_82A3E558`). gears2 patch 0043 and singularity 0002 are noted there as the same lever.
The dishonored-nx source itself was not read for this report.

Alternatives considered and not recommended: CPU depth test of bounds (needs a depth readback every frame: more
cost than the queries), compute/readback of depth (same latency as queries, more code), previous-frame
hierarchical depth on the CPU (this renderer keeps no depth copy on the CPU side). The host query is the only one
with the pieces already in the backend.

## Open items
- Which pixels the user called "glow" (flare vs light shafts) is settled only by the one-run test of Recipe A.
- `DkCounter_SamplesPassed` on this deko3d build is untested here.
- BeginIndexedVertices `sub_823E2548` is still unhooked (shadow-frustum query draws and anything else using it).
