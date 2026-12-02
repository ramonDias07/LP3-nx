# t51: what makes the fight dips (read-only, Opus, 2026-11-29)

Source: `diagnostico\logs-teste49b\logs\lp3_002.log` (build 13bacb11). Compared with logs-teste44..48 (windows with GPU >= 24 ms).
M = measured, E = estimate from measurements, G = guess.

## 1. Answer

1. **The dips follow the draw count, not the explosions (M).** GPU ms per frame against game draws per frame, all 10 s windows:
   360 draws -> 20.7 ms, 412 -> 25.1, 550 -> 29-30, 750 -> 30.4, **901 -> 35.2 (the 05:51:57 worst window, 24.2 fps)**.
   That is about **27 us of GPU per extra game draw**, counting every pass. Explosions show up in the worst windows (the
   particle PS 71C25927/0F379F0A run 11.5 draws a frame at 05:51:57 and 10.0 at 05:55:48). But windows with 736-754 draws
   and no particles at all are just as heavy (05:52:38, 05:52:07). The explosion sprites cost 0.59 ms in the worst window.
   Explosions add draws (debris, the explosion lights' passes) on top of the extra creatures and geometry that a fight
   puts on screen.
2. **What grows is the work per draw, not the pixels (M).** Worst window (05:51:59, 35.5 ms) against a busy window without
   a fight (05:51:29, 24.9 ms, 412 draws a frame). The per-pass sums cover only the top 60 profile rows:
   - depth prepass (no PS): 104 -> 209 draws a frame, 2.1 -> 4.2 ms;
   - opaque base pass: 95 -> 177 draws, 8.4 -> 10.1 ms;
   - blended (light passes and particles): 62 -> 101 draws, 5.5 -> 7.9 ms;
   - shadow depth 600x516: 18 -> 28 draws, 0.45 -> 0.87 ms;
   - rows with more than 50 k px a draw, plus the resolves: 12.0 -> 12.4 ms (flat).
   So about 85 % of the growth is per-draw (vertex and setup) work.
3. **The worst window ran with the GPU boosted** (`[LP3 clock]` 05:51:57: boosted 82 %, GPU 614.4 MHz). The 05:51:29
   window ran at 460.8 MHz (0 % boost). At equal clock the fight's work is about 1.3x the 35 ms shown.
   **Any bench A/B must keep the GPU clock fixed** (GPU BOOST off, or forced on). Otherwise the boost moves the clock
   between steps and hides the result.
4. **SkeletalMeshLODBias 1 (t48) changed nothing measurable (M), probably because of a clamp (G).**
   - Cost per draw by log, t46 / t48 / t49b: 1501B17E 40.8 / 38.3 / 35.1 us, at 44-46 draws a frame in all three.
     The skinned prepass 98E5EBE7: 29.2 / 30.2 / 27.7 us, at 16.5 / 15.6 / 16.7 draws. t49b is lower only because of
     the boost.
   - The field is read live. The only reader is `loc_828D3D40` (app/generated/renut_recomp.201.cpp:10950,
     `lwz r9,124(GSystemSettings)`). It computes the new LOD as MeshObject(+588)->(+16) plus the bias, clamps it to
     NumLODs-1 (+480 -> +220) and stores it at +852. When ForcedLodModel (+844) is set, the bias is skipped.
   - So the bias does nothing on meshes with a single LOD, which LP3's creatures most likely are (G: the skinned
     per-draw cost did not move). 1501B17E is not proven to be skinned in any case.

## 2. Top fight costs (worst window 05:51:59 against 05:51:29)

| item | what it is | vertex / pixel | grows in fights? | lever | expected ms (worst) |
|---|---|---|---|---|---|
| PS 1501B17E 2.11 ms | the main opaque base-pass material (perf-t20-basepass), early Z after the prepass | **per draw**: 35 us a draw, only 0.128 M px (1.8 k px a draw) | yes: 34 -> 70 draws (+0.34 ms) | fewer draws (draw distance). SkeletalMeshLODBias is inert (sec. 1.4) | -0.3..-0.5 at -25 % draws |
| VS B2D63EF2 1.72 | depth prepass of rigid meshes (menu-bg-icons-t14b) | per draw, 11.6 us a draw (1.1 M samples) | yes: 89 -> 164 draws (+0.62) | draw distance; skipping the prepass is too risky (occlusion, gears2) | -0.4 |
| VS B13BF7B0 1.72 | **stencil marks of the projected per-object shadows**: VS = position x matrix (a frustum volume), no PS, about 2 draws per projection 7785813 (perf-t21-heavy sec. 2, step 4) | **fill**: 146 k samples a draw, 0.94 ns a sample, zcull rejects 0 | **yes, the most**: 4.8 -> 12.5 draws (+0.88), 1.0 draw when calm | fewer per-object shadows (alt. B); census of its state (colour mask, stencil op, cull) | -0.5..-1.0 |
| colour resolves 1280x720 f77 1.44 | the scene save around each shadowed light + the final copy (t46-resolves) | pixel / bandwidth | no (1.48 -> 1.44) | dynamic resolution | -0.3 |
| PS AA0607A6 1.15 | **masked depth-only** (prepass of opacity-masked materials: fetch the mask, clip, output 0) | **pixel, late Z**: 1.29 M shaded, 0.32 M passed | yes: 1.0 -> 4.5 draws, 0.12 -> 1.15 (+1.03). A big masked object near the camera (G: debris or creature parts) | dynamic resolution; no exact cut (the clip forces late Z) | -0.2 |
| PS B95807B6 1.03 | masked lit base-pass material, 1 draw (6 fetches, clip) | **pixel, late Z**: 0.263 M shaded, **0.023 M passed (91 % shaded for nothing)** | yes, when it is near (0.42 -> 1.03) | renderer: test depth early with depth write off for a masked base draw after its own masked prepass (exact only with an invariant VS, risky) | -0.5..-0.9 |
| PS F9804410 0.96 | second opaque base material (perf-t20) | per draw, 31 us a draw | yes: 13 -> 31 draws (+0.51) | draw distance | -0.2 |
| depth resolves 0.93 | the light save path's depth copies | pixel | +0.38 | dynamic resolution | -0.2 |
| PS 08AC48B3 0.91 | additive dynamic-light pass over a 37 570-index mesh, once per light (perf-t21-heavy) | **vertex** (2.6 k px a draw) | yes: 0 -> 4.3 draws (explosion lights) | none exact (DynamicLights is attach-only) | 0 |
| VS D34C7C57 0.87 | skinned shadow depth 600x516 (visual-t22: the prepass meshes again) | vertex | yes: 15.6 -> 27.5 draws (+0.54) | fewer per-object shadows (alt. B) | -0.2..-0.4 |
| VS 98E5EBE7 0.76 | skinned depth prepass (creatures) | vertex, 24 us a draw | yes: 9.9 -> 31.8 draws (+0.60) | none (LOD bias inert) | 0 |
| PS 0F379F0A + 71C25927 0.59 | explosion sprites | pixel | yes, from 0 | already cut (ParticleLODBias +1, downsampled translucency) | ~0 |

## 3. Recommendation for t51 (one change): bench test 21, dynamic resolution, with the GPU clock fixed

- **What:** no build. The NRO and `tools\lp3_bench.toml` on the SD already have test 21:
  `banjo_renut_dynamic_resolution_handheld` OFF against ON at 486-540 lines, `banjo_renut_dynamic_gpu_ms = 32`.
  The cvars are live; the code is render/graphics_options.cpp:36-66.
  - The user runs it **in a fight**, with GPU BOOST off for the whole test (or forced on; one setting for every step).
  - It was never run: t48 left the bench idle. It was never tested alone either: t41 changed 3 things at once, at
    432-540. So this is not a retry of a discarded item.
- **Why this one:** it is the only lever with a proved mechanism that acts on the worst window.
  - In the worst window, about 13.8 ms scale with the 3D resolution (the rows over 50 k px a draw, plus the 1280x720
    resolves).
  - At 486 lines the pixel count is 0.81x, so **-2.6 ms (E): 35.5 -> about 32.9 ms, back to about 30 fps** in the dip.
  - It costs nothing in calm scenes, because it engages only above 32 ms.
  - It does not touch the per-draw growth (sec. 1.2), so alternative A remains the structural fix.
- **Census:** the 10 s line `3D render height` already prints the current height. Add one count, **frames at each
  height in the 10 s window**, next to it: renut 10 s report, where `3D render height` is printed. It is diagnostic
  only, so the test can run even without it.
- **Read on return:** the bench `REAL/LIKELY` result for test 21, `[LP3 clock]` (same clock in both steps), fps and
  1 % low, flicker or UI stretching at each switch (the help text asks for screenshots), and how often the height
  flaps between 540 and 504 (the t41 symptom).

## 4. Alternatives

**A. Bench test 17, UE3 MaxDrawDistanceScale 100 / 75 (no build, live, already in the toml).**
- This goes at the growing part (draws).
- The field (+8) is read per frame by 4 visibility functions (t42-system-settings sec. 1.3). The cvar is
  `lp3_ue3_draw_distance_scale`; `Compute` case 8 is in app/src/lp3_bench_impl.h:1064.
- Only primitives with a cull distance are affected. Creatures and mesh-particle debris probably have none (G).
- Expected 0..-3 ms (unknown until run). Read `draws` in the 10 s line in both steps: that tells directly whether it
  acts.
- Risk: pop-in of distant objects.
- Run it in a fight, with the clock fixed as in sec. 3.

**B. New cut: fewer small per-object shadows (code, own live cvar).**
- UE3 reads MinShadowResolution (+216, game 64) and ShadowFadeResolution (+320, game 128) for every projected shadow.
  The reader is at `loc_82A151F0..82A15210` (renut_recomp.238.cpp:13434 / 13443). There, a per-object override
  (+376 / +384) is used when it is > 0, otherwise GSystemSettings. ShadowTexelsPerPixel (+232) is read in the same
  block.
- Raising both thresholds fades out and drops the shadows of small or distant subjects. That cuts B13BF7B0 (stencil),
  7785813 (projection), D34C7C57 / 6E2F73BB (shadow depth), and their save / restore resolves.
- Code:
  - app/src/lp3_bench_impl.h: `g_cuts[]` (line 1027) gains `{216, Kind::kInt, "MinShadowResolution"}` and
    `{320, Kind::kInt, "ShadowFadeResolution"}`.
  - `Compute()` (line 1051) gains `case 216: case 320: g * pct / 100` when pct > 100.
  - New cvar `REXCVAR_DEFINE_INT32(lp3_ue3_shadow_fade_pct, 100, "LP3/Engine", ...)` (live), and its name goes into the
    bench allow-list (lines 127-129).
  - Census: the existing `[LP3 ue3]` live line, plus projections a frame (draws of PS 7785813 in the profile).
  - Bench test 22: `lp3_ue3_shadow_fade_pct` 100 / 200 / 400.
- Not MaxShadowResolution: R5 forbids it (the targets are sized at Initialize).
- Expected -0.5..-1.5 ms in fights (E: about 0.6 ms per projected shadow, 5-6 projections a frame in the worst window).
- Risk: distant creatures lose their shadow; it may need a new projection variant (none expected).

Not re-proposed: SkeletalMeshLODBias (inert, sec. 1.4), ShadowFilterQualityBias (t46, no gain), the restore by swap
(t46 F2), the flare cuts (t32/t35, done), 540p fixed (t14), dynamic resolution mixed with other changes (t41).
