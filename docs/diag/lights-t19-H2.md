# Lights test 19, hypothesis H2: 7e3 range/clamp/precision (2026-11-26)

H2: the Xenos 2_10_10_10_FLOAT (7e3) scene target is emulated in a host format that never saturates, so stacked
additive lights get far brighter/whiter than on the console (bloom, haze, NaN trails).

## 1. Verdict: mostly REFUTED for the main image path; small unproven residue in the bloom chain. Confidence ~80 %.

What reNut does with 7e3 (all default ON in this build):
- Host format: 7e3 (EDRAM format 3) and 0x36-as-16 (format 12) -> RGBA16F (`render/format.cpp:80-96`;
  `renut_format_7e3_rg11b10` off). The 2_10_10_10 view (guest 54, EDRAM 2) -> R10G10B10A2 (host 77).
- Per-draw output clamp: `dishonored_renut_clamp_7e3` (ultimate.cpp:381) sets spec constant 990 for each 7e3 target with
  bias 0 (draw.cpp:8076-8083, pipeline.cpp:583-591); the GLSL clamps colour to 0..31.875, alpha 0..1, NaN to 0
  (`tools/deko3d_glsl_opt.py:3150-3177`). It fires in LP3: every test 15-19 log has
  `[7e3] a pipeline with the 7e3 clamp (constant 990 = 1) for its 2_10_10_10_FLOAT targets`. 525 of the 647 LP3 pixel
  shaders have the pass, including all the light, bloom and composite PSs checked (57FDBAD6, 1AFD9991, E5C7F46D,
  27295814, B0A2CA1F, ...).
- What the tonemap reads: the scene is resolved through the 0x36 view. `SyncColorViewLocked` (draw.cpp:16518-16640)
  encodes the 7e3 target into the 0x36 target with `view_fp10_encode_ps.hlsl`, which clamps to 0..31.875, maps NaN to 0
  and rounds to 7e3 codes exactly (denormals below 0.25 included). Test 17 draw log: all **66/66** tonemap draws
  (PS 4D44F6C80CA0BDE1) read slot 0 = 44823E40 (guest fmt 54) whose last write was
  `resolve colour at BBCAB370 (0x36 view) -> 44823E40, flags 0`. **H1's lead is answered: the tonemap gets raw 7e3 bits
  in R10G10B10A2, already clamped and quantised as on the console.** Slot 1 = 44823B80 (fmt 26, 320x180), slot 3 =
  44823AC0 (fmt 26, 640x360), both resolved with exponent bias -5.
- So the only ways host values can exceed the console's range are below, and none is proven to happen.

Residue (real code gaps, magnitude unknown):
1. **Blending is not saturated.** The 990 clamp acts on each output; an additive stack (blend 01000101, many per frame
   into BBCAB2F0) can pass 31.875 on host, where the Xenos saturates at each blend. It changes the final image only when a
   non-additive blend comes after the overflow (fog 00010601 = dst*srcA+src, translucency 01000706), because the encode
   clamps at the end anyway.
2. **The bloom/luminance chain does no range clamp.** The 640x360 4x sample-grid resolve of the 7e3 scene (BBCA02F0 ->
   44823A80, bias -4; `sample_grid_resolve_ps.hlsl`) and every biased resolve (`resolve_copy_ps.hlsl` through
   `DrawCopyFromSlotLocked`, draw.cpp:16417) copy scale * value, with no clamp to the source range (7e3 31.875,
   fixed16 +-32) and none to the destination (fmt 26 16_16_16_16 normalised = +-1). Fixed-point targets (BBCAB5F0
   320x180 and probably BBCAB7F0 640x360, EDRAM format 5, host RGBA16F through `sasrt_renut_fixed16_float`) do not clamp
   shader outputs. Only unbiased fixed16 resolves clamp (`resolve_clamp_ps`, draw.cpp:17405). The bloom and luminance
   textures read by the tonemap (44823AC0, 44823B80) can therefore be above 1 here and never on the console.
   Against this: B0A2CA1F (the last bloom PS) scales by a clamped exposure, `0.25*clamp(1/(lum*4+c),min,max)`, and has a
   clamp(0,1)*1024 encode branch, so the gap may never be reached.
3. Partial 7e3 resolves into the scene texture are stored as UNORM rather than as 7e3 codes. These are 64x64 rects,
   bias -5, `keeps it and converts`, logged in all 5 tests (`resolve of 4096 pixels (format 10) into 44823E40/44813E40
   (1280x720 format 77)`); this is black3d-t8 #2, still not fixed. **Harmless here**: in test 17 no draw sampled
   44823E40 between that resolve and the next whole 0x36 resolve, and `sasrt_renut_resolve_readback` only covers 1x1
   textures.

Against H2 from the pictures: 161 and 165 are whole-screen white and 164 is a global haze. They are not confined to where
lights stack, as H2 would make them. Range overflow cannot whiten pixels with no strong light. In the captures' 10 s
windows (05:03:58, 05:06:27) the 7e3 encode was running normally (768-900 encoded, 0 NOT carried).

## 2. One console run that refutes it
Run with `dishonored_renut_clamp_7e3 = false`. If the 161/162/165 spots look the same, shader outputs already stay
inside 0..31.875 and blend overflow has nothing to feed on, which refutes H2. If they turn clearly whiter, over-range
values exist, so residues 1 and 2 matter: run the probe in section 3.

## 3. Instrumentation (switchable, default off, C++ only: the shaders already carry constant 990)
render/draw.cpp, after the `lp3_renut_clear_spares_7e3_alias` block (lines 89-93):
```cpp
// lp3-nx (2026-11-26, lights-t19-H2): A/B only. The 7e3 clamp (constant 990) on 16-bit fixed-point targets too.
REXCVAR_DEFINE_BOOL(lp3_renut_clamp_fixed16_out, false, "Banjo/Renut",
                    "lp3-nx diagnostic: pixel shader outputs into 16_16 / 16_16_16_16 fixed-point targets clamped by the 7e3 "
                    "clamp (colour 0..31.875, alpha 0..1, negatives and NaN to 0; NOT exact, the Xenos keeps -32..32): an "
                    "A/B for over-range bloom/luminance. Off: as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
```
In `SasrtSpecWordsOf` (draw.cpp:8076-8083), replace the 7e3 loop with:
```cpp
  if (ps_entry && targets && banjo::renut_gpu::Clamp7e3On()) {
    static const bool fixed16_too = REXCVAR_GET(lp3_renut_clamp_fixed16_out);
    for (u32 i = 0; i < targets->color_count && i < 4; ++i) {
      const HostSurface *c = targets->colors[i];
      if (!c || ((c->color_info_word >> 20) & 0x3Fu) != 0u)
        continue;
      const u32 f = (c->color_info_word >> 16) & 0xFu;
      if (f == 3u || f == 12u || (fixed16_too && (f == 4u || f == 5u)))
        s.w[7] |= 0x10000000u << i;
    }
  }
```
(The same identifiers are used there now. The spec-word cache already keys on the targets' colour info words, and
pipeline.cpp:583 passes bits 28-31 as constant 990 unchanged.) Read it this way: if the bloom halos and haze around the
robot light shrink with it on, the bloom chain's range gap (residue 2) is real. If nothing changes, residue 2 is refuted.
The cost is one pipeline variant for each fixed16 pass, about 10 PSs.

## 4. Toml-only A/B (existing keys, kInitOnly)
- `dishonored_renut_clamp_7e3 = false` (section 2).
- `sasrt_renut_fixed16_clamp = false`: unbiased fixed16 resolves without the +-32 clamp. If nothing changes, those
  values stay inside the range.
- (Do not use `sasrt_renut_fixed16_float = false`: it would clip to SNORM +-1, which is wrong in the other direction.)

## 5. If it holds: shape of the fix
- Clamp at the resolves: the source range in `sample_grid_resolve_ps`/`resolve_copy_ps` (7e3 0..31.875, fixed16
  +-32), and the destination range for normalised formats (fmt 26 -> +-1). This needs a push parameter, `UtilityPush`
  param0/param1, which are free in resolve_copy.
- Clamp fixed16 outputs to +-32: a proper `clampfx16` pass (constant 99x), not the 7e3 one.
- Blend saturation: clamp the 7e3 target once after each additive run. Exact emulation would need programmable blending.
- Encode partial 7e3->54 resolves with `view_fp10_encode_ps` (black3d-t8 #2), for correctness even though nothing reads
  them now.
Explains at most part of the strong bloom around stacked lights (162, maybe 167). It does not explain the global
white frames (161, 165), the red haze (166, 168) or the trails (171).

Scratch: trabalho\diagnostico\luzes-t19\H2\ (frame4146_summary.txt, drawlog17.txt, summ.py).
