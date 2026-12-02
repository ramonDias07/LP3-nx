# LP3 test 21: outdoor white-out / "light spreads over the screen" (read-only investigation, 2026-11-27)

I built nothing, ran nothing and edited no source code. Code lines refer to the working tree at HEAD 37bce914. The t21 build
was c64403de+changes; the code below did not change between the two.
`render/` = app/src/renut_engine/gpu/render. `XR/shader_common.h` = app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h.
GLSL = out/deko3d_shaders/glsl_opt (the translated shaders).
LOG = diagnostico/logs-teste21/logs/lp3_001*.log (line numbers from `grep -a -n` in the named file).
Scripts and a compact dump of capture 195's frame: diagnostico/whiteout-t21/ (probes.py, frames.py, summ.py, s10160.txt, README.txt).
M = measured (log, code, picture). G = inferred.

## 0. Verdict

| # | Cause | Confidence | Proven? |
|---|---|---|---|
| **H1** | `banjoTrim` saturates the alpha of every target that has a colour exponent bias: `c.w = saturate(c.w * 2^bias)` (XR/shader_common.h:835). LP3's depth-of-field chain draws into **16_16_16_16 fixed-point** targets (EDRAM format 5, range -32..32) with **bias +5**, and resolves them with bias -5. On the console an alpha up to 1.0 survives. On the host it is capped at **1/32 = 0.03125**. Two DOF weights travel in that alpha: the blur's circle-of-confusion weight and the "sharpness". So the DOF composite B0A2CA1F divides by a weight that is too small and brightens every out-of-focus pixel by up to 8x. That blown-up image also feeds the bloom (2A2CA189 and 1BB4EF1B), and the tonemap never blends the sharp full-resolution scene back in. | **~85 %** | M: probe values plus the code. Only the console's exact fixed16/bias rule is taken from the reference behaviour (sec. 3) |
| H2 | A biased resolve of a fixed16 target (DrawCopyFromSlotLocked) skips the console's -32..32 clamp. The unbiased path has that clamp (ResolveFixed16Locked). So values above 1.0 after the -5 resolve reach the bloom, where the console would cap them at 1.0. | ~40 %, but it only adds to H1 | M: code path, plus values > 1 in the bias -5 destinations |
| H3 | The snow mist (5EEAA7F5 x4 + F5FFDD9F). It runs in every bad capture, but it adds very little (rgb mean 0.01-0.06, alpha stays 1.0). It correlates because it runs in the same outdoor/cutscene scenes where the DOF is active. | ~10 % | M |
| - | Refuted or unlikely: a wrong fetch exponent or resolve bias, gamma applied twice, 7e3 range clamping, an accumulation that is never cleared, the white 1280x720 clear, a stale grading LUT | <5 % each | M (sec. 4) |

**Fix (sec. 5):** for fixed16 targets, apply the console's -32..32 clamp to all four channels instead of `saturate` on the
alpha. That fixes H1 and H2 together.
- Fix B does it at the resolve. It needs no guest-shader retranslation: only draw.cpp and the host shader resolve_copy_ps change.
- Fix A does it in `banjoTrim` (exact, general). It needs a new specialisation constant, a new key field, retranslating every shader and a new DKSH cache.

## 1. What the drawlogs show (M)

Captures map to bursts as follows: 185->2695, 186->3190, 187->4503, 188->4818, 189->5387, 190->5417, 191->5880, 192->6372, 193->7330,
194->7412, 195->10160, 196->10241, 197->10332, 198->10521, 199->10651, 200->10820, 201->11013, 202->11708, 203->12168, 204->13387,
205->13477. I checked 195 against its estado.txt (00:27:03 = frame 10159). Stale bursts were 3818 and 7281.

### 1.1 Anatomy of the post chain (capture 195, frame 10160; diagnostico/whiteout-t21/s10160.txt)
1. Scene in the 7e3 target BBCAB2F0 (view 3F, EDRAM format 3, host RGBA16F). For each shadowed light, the attenuation
   target BBCAB470 is cleared to (1,1,1,1). **That is the white 1280x720 clear. It is normal UE3** (white = unshadowed;
   lights-t20.md sec. 1) and has nothing to do with the white-out.
2. Fog volumes 8EE9EA10 -> 03FE0A68, then translucency.
3. `resolve BBCA02F0 640x360 -> 44823A80, bias -4, guest fmt 32`. Then near-field DOF: 272958 -> A04ED5E6 (320x180,
   format 5, bias 5) -> 07DEB2C3 composite.
4. **Mist:** clear BBCAB7F0 (640x360, format 5, bias 0) to (0,0,0,1). Then 4x 5EEAA7F5 (ONE+ONE on rgb, alpha kept),
   `resolve -> 44823B00 (fmt 29, 16_16_16_16_EXPAND)`, F5FFDD9F composite onto the scene (blend 01000601 =
   src + dst*srcA). Then the 0x36 resolve of the scene bits to 44823E40.
5. **DOF:**
   - 8737CA74 writes the half-size scene, with linear depth in alpha (±32), into BBCAB7F0 at bias 0. It is resolved to 44823B00.
   - 3A34F86A computes the circle-of-confusion (CoC) weight and downsamples into BBCAB5F0 (320x180, **format 5, bias 5**), resolved with bias -5 to 44823BC0.
   - 7B54A951 blurs it.
   - **B0A2CA1F** does the DOF gather into BBCAB7F0 (**format 5, bias 5**), resolved with bias -5 to **44823AC0**.
6. **Bloom:** 2A2CA189 reads 44823AC0 and writes 320x180 (bias 5) -> 44823B80, then 1BB4EF1B x2 blurs it.
7. **Tonemap** 4D44F6C8 (into the 8888 BBCAB470) reads the scene bits 44823E40, the bloom 44823B80, the 3D LUT 44823D00 and the DOF image 44823AC0.

In every burst, the only targets with a non-zero bias are the format-5 ones with bias 5 (grep over all drawlog
`targets:` lines). All draws into them overwrite (blend 00010001): BC20793B, B0A2CA1F, 3A34F86A, 2A2CA189, 1BB4EF1B,
A04ED5E6, F1A6B771, 7B54A951, 27295814, E70593B8, BB02F9F0.

### 1.2 Which passes run in good and bad captures (frames.py)
| capture | picture | mist 5EEAA7F5 / F5FFDD9F | bloom blurs 1BB4EF1B | near DOF 07DEB2C3 |
|---|---|---|---|---|
| 185-194 | caves, look right (185, 189 references) | 0 / 0 | 0 | 0-1 |
| 195, 196, 197, 198, 199, 200, 201, 202, 205 | outdoor / cutscene, washed out | 4 / 1 | 2 | 0-1 |
| 203 | cave mouth with dark blue sky, looks right | 0 / 0 | 0 | 1 |
| 204 | outdoor, washed out | 4 / 1 | 0 | 0 |

The pass that tells the groups apart in this table is the mist. The numbers below show it is not the cause.

## 2. The decisive numbers: the value probe (M)

What the `[probe]` lines measure: 16 rows of each resolve destination, read on the host before the fetch's exponent.
Two parts of the chain were tracked:
- "8737 out" is the B00 resolve that feeds 3A34 (the sharp half-size scene).
- "AC0" is B0A2CA1F's result.

What the shaders compute (GLSL ps_B0A2CA1F20F774CE.glsl:329-331, ps_3A34F86A69F1CAB5.glsl:497-504):
- With blur weight W (3A34's alpha) and sharpness s = 1 - CoC (computed from the sharp pixel's depth), B0A2 writes:
  `out = 0.25 * (blur.rgb*4 + sharp*s) / (blur.a*4 + s)`.
- So with no DOF, `AC0 = 0.25 * (8737 out)`. On the console the ratio AC0/8737 can never exceed 0.25, because the gather is a normalised weighted average.

Measured (probes.py; mean of the blue channel; "x" = ratio / 0.25):

| capture | 8737 out | 3A34 out (44823BC0) mean, alpha max | AC0 mean, alpha | AC0 / 8737 | **x** | AC0 texels > 1 |
|---|---|---|---|---|---|---|
| 185 cave | 0.0855 | 0.0021, 0.03125 | 0.0270, 0.03125 | 0.316 | 1.26 | 0 |
| 186-194 caves (9 bursts) and the 2 stale bursts | 0.04-0.27 | **0, 0** (no DOF) | 0.03125 | **0.250** | **1.00** | 0 |
| **195 (almost white)** | 0.2808 | 0.1835, 0.03125 | **0.5798**, 0.03125 | 2.065 | **8.26** | 728 |
| 196 | 0.1646 | 0.0769, 0.03125 | 0.3052 | 1.854 | 7.42 | 258 |
| 197 | 0.1979 | 0.0808, 0.03125 | 0.3140 | 1.587 | 6.35 | 1061 |
| 198 (white haze) | 0.2168 | 0.0663, 0.03125 | 0.2789 | 1.286 | 5.15 | 1151 |
| 199 | 0.1738 | 0.0375, 0.03125 | 0.1651 | 0.950 | 3.80 | 80 |
| 200 | 0.2248 | 0.1462, 0.03125 | 0.4840 | 2.153 | 8.61 | 200 |
| 201 | 0.2549 | 0.0764, 0.03125 | 0.1719 | 0.674 | 2.70 | 0 |
| **202** | 0.3462 | 0.0725, 0.03125 | 0.1770 | 0.511 | 2.05 | 0 |
| 203 (looks right; dark sky) | 0.0970 | 0.0301, 0.03125 | 0.0707 | 0.730 | 2.92 | 0 |
| **204** | 0.1580 | 0.0527, 0.03125 | 0.1740 | 1.101 | 4.41 | 65 |
| 205 | 0.2167 | 0.1260, 0.03125 | 0.3794 | 1.751 | 7.00 | 318 |

Example lines: LOG lp3_001.2.log:78795-78799 (195), lp3_001.3.log:34228-34233 (189), lp3_001.log:15884-15888 (202),
lp3_001.log:40156-40160 (204).

What the table shows:
- In all 11 captures without DOF the chain is exact (x = 1.00). That proves the formats, the resolve biases (-5/+5),
  the EXPAND aliasing and the fetch exponents (all `exp 0`) of this chain are right.
- In all 12 captures with DOF the image is brightened **2x to 8.6x**. The worst pictures have the largest factors: 195,
  200, 196, 205. 203 has 2.9x but its out-of-focus area is a dark sky, so it barely shows.
- **The alpha of every bias-5 destination is pinned at exactly 0.03125**, max = min in AC0, in every probed burst
  (caves included). In 44823BC0 (3A34's CoC weight) the max is 0.03125 wherever the DOF is active. 1/32 is the value
  `saturate(a * 2^5) / 2^5` gives once the alpha reaches 1/32. No game value would land exactly on it in every frame.
- 195's numbers fit the formula. The whole frame has W >= 0.125 (BC0 alpha min = max = 0.03125), so the out-of-focus
  pixels come out at 0.25 * colour / 0.125 = 2 * colour. Measured: AC0 = 0.580 against 2 * 0.281 = 0.562.
- The amplified image then feeds the bloom. 44823B80 (the final bloom) has mean 0.34 in 195 and 0.18-0.31 in
  196/197/200/205, against 0.0000-0.0023 in the caves. That is the "fire light spreading over the whole screen".

## 3. Mechanism of H1 (M from code, G for the console rule)

- **The bug, XR/shader_common.h:822-836 (`banjoTrim`):**
  ```hlsl
  if (bias != 0u && g_banjoTargetBiasRgb != 0u) c.xyz *= biasScale;    // rgb: x32, no clamp (host RGBA16F)
  ...
  if (bias != 0u) c.w = saturate(c.w * biasScale);                    // alpha: x32 then clamped to [0,1]
  ```
  The comment justifies the saturate as "the alpha of the formats that use a bias is unorm on the console (2 bits in
  2_10_10_10_FLOAT)". That holds for 8888, 2_10_10_10 and 7e3 targets. It does **not** hold for k_16_16 / k_16_16_16_16
  (EDRAM formats 4/5). Those store all four channels as -32..32 fixed point. The repo says so itself:
  `sasrt_renut_fixed16_float` / `sasrt_renut_fixed16_clamp`, ultimate.cpp:204-213.
- The bias reaches the shader through key.reserved bits 8-31 (render/draw.cpp:8302-8306) and constants 925/927
  (render/pipeline.cpp:497-505). The translated code shows it: ps_3A34F86A69F1CAB5.glsl:598 `_1084.w = clamp(_1078.w * _1048, 0.0, 1.0)`.
- **The console:** the export is scaled by 2^5 and stored as clamp(x, -32, 32). The resolve with exponent -5
  scales it back, so each channel ends up as clamp(out, -1, 1). The reference emulator does the same: its fixed16
  render targets subtract 5 from the bias and scale all channels.
- **The host:** rgb ends up as out (unclamped, see H2) and alpha as min(out.a, 1/32).
- **Consequences:**
  1. *DOF gather (B0A2CA1F).* The blur's weight `blur.a*4` is at most 0.125 instead of W (up to 1), while `blur.rgb`
     still carries colour*W. Out-of-focus pixels come out (W / 0.125) times too bright, up to 8x (sec. 2).
  2. *Tonemap (4D44F6C8, GLSL ps_4D44F6C80CA0BDE1.glsl:1000-1002).* It computes
     `final = bloom*c3 + lerp(dof*4, scene/32, dof.a)`, where dof.a is B0A2's sharpness. The console uses the sharp
     full-resolution scene where things are in focus. On the host dof.a is never above 1/32, so the result is always
     about 97 % the half-size DOF image, in caves too.
  3. *Bloom (2A2CA189 + 1BB4EF1B).* Its input is the 2-8x image of consequence 1, and its own bias-5 passes skip the
     ±1 clamp (H2). The bloom covers the screen.
  4. *Near-field DOF (07DEB2C3).* It squares the alpha of the A04ED5E6 result (`_567.w * _567.w`), which is also capped.
     This is a smaller effect in the 07DE captures (187-193, 195, 202, 203).
- **Why caves look right and outdoors does not:** 3A34's CoC is 0 in the caves (everything in focus, BC0 all zeros),
  so consequence 1 never fires. Outdoors, and in cutscenes with a focus distance, the far sky/fog/background has
  W of about 1, so it is brightened up to 8x and smeared by the blur. Fires add bloom on top. The result is the
  picture the user describes: a white sky instead of dark blue, objects blurred until they disappear, light spread
  over the whole frame.

Evidence against H1: I have no console capture of these buffers, so the fixed16/bias rule comes from the hardware
description and the reference emulator, not from a measurement. Against that, B0A2's formula is a normalised average
whose ratio cannot exceed 0.25 when the weights are consistent. The host breaks that bound by exactly the factor the
1/32 cap predicts.

## 4. Other hypotheses checked (M)

- **H2, unclamped biased resolves (contributory, ~40 %).** render/draw.cpp:17721 takes `exp_bias` from the resolve
  flags. With a bias, the resolve goes through `DrawCopyFromSlotLocked(..., exp_scale)` (draw.cpp:17821 ->
  16913-16975, host shader resolve_copy_ps.hlsl: `Load(...) * scale.x`), with no clamp. The fixed16 clamp
  (`ResolveFixed16Locked`, draw.cpp:16643, resolve_clamp_ps.hlsl `clamp(x, -32, 32)`) exists only in the unbiased copy
  branch (draw.cpp:17942).
  - Measured: bias -5 destinations hold rgb above 1.0 (AC0 max 3.6, 728 texels in 195; BC0 max 1.76; B80 max 1.94).
    The console caps them at 1.0.
  - Measured: the unbiased fixed16 resolves are clamped. 8737's depth alpha tops out at exactly 32.0 in 196-205.
  - After H1 is fixed, most of these >1 values disappear, because they come from the amplification. What is left
    (fires, lamps) still over-feeds the bloom.
- **H3, mist (5EEAA7F5 / F5FFDD9F), ~10 %.**
  - Its target is cleared to alpha 1, and the blend keeps alpha (01000101: alpha = dst). So F5FFDD9F adds mist.rgb to
    the scene unchanged.
  - The probes of its resolve: rgb mean 0.012-0.06, max 0.3-0.65, alpha = 1.000 everywhere (195 #3, 202 #4, 204 #0).
    It adds at most a few percent.
  - The correlation is with the scene type. 203 has DOF but no mist and still shows the amplification (2.9x).
- **Wrong format or exponent on a resolve or fetch:** every fetch in the chain logs `exp 0`. The biases are -4 (scene),
  -5 (DOF/bloom) and 0 (EXPAND). The no-DOF ratio of exactly 0.250 in 11 bursts proves the scales.
- **Gamma applied twice:** no target uses the gamma format (no EDRAM format 1 in any `targets:` line), so constant 924
  is never set. The tonemap applies its own sqrt once, into an 8888 target. Refuted.
- **7e3 / float range clamping:** the scene destinations are at most 1.5 (x16 = 24, under 32). No NaN or Inf in any probe.
- **Accumulation never cleared:** every 320x180/640x360 pass target is cleared or fully overwritten (00010001) each
  frame. Refuted.
- **The white 1280x720 clear:** it is the shadow-attenuation clear before each shadowed light, the same in good and
  bad captures. Normal UE3.
- **DOF reading a wrong depth:** the depth in alpha is sane. It is ±32-clamped and the sign is set by 8737's own test.
  The far sky reads 32 (the far plane). The weights it gives are what the game asks for. The error is in how the
  weights are stored (H1), not in the depth.
- **Stale grading LUT:** the 16x16x16 LUT 44823D00 is copied from its 16x512 resolve once a frame
  (textures.cpp:2290-2296). Only 8 log lines appear because of `logged++ < 8` (textures.cpp:1075). Not stale.

## 5. Fixes

### Fix B (recommended first: no guest-shader retranslation, no DKSH cache change)
For a fixed16 target, do not apply the bias in the pixel shader. Apply it at the resolve, with the console's clamp. Key
`lp3_renut_fixed16_bias_at_resolve` (bool, default true after the test, kInitOnly).

1. render/draw.cpp:8302-8306 (key): leave out the bias bits of fixed16 targets.
   ```cpp
   if (banjo::renut_gpu::TargetGammaBiasOn() && i < 4) {
     if (((t.colors[i]->color_info_word >> 16) & 0xF) == 1)
       key.reserved |= 0x10u << i;
     // lp3-nx (2026-11-27, docs/diag/whiteout-t21.md): a 16-bit fixed-point target (-32..32) takes its colour exponent
     // bias at its resolve, with the console's clamp. banjoTrim's saturate(alpha * 2^bias) capped LP3's DOF weights
     // at 1/32 and brightened the out-of-focus image up to 8x.
     if (!(Lp3Fixed16BiasAtResolve() && t.colors[i]->sasrt_fixed16))
       key.reserved |= ((t.colors[i]->color_info_word >> 20) & 0x3Fu) << (8 + 6 * i);
   }
   ```
   The fixed16 target then holds the shader's export unscaled. All of LP3's draws into these targets overwrite
   (sec. 1.1), so blending is not affected.
2. render/draw.cpp:17721 (resolve): for a fixed16 surface, fold in the target's bias and clamp:
   `dest = clamp(src * 2^rt_bias, -32, 32) * 2^exp_bias`.
   ```cpp
   int exp_bias = banjo::renut_gpu::ResolveExpBiasOn() ? int(int32_t(flags) >> 26) : 0;
   float clamp_bound = 0.0f;  // 0: no clamp
   if (Lp3Fixed16BiasAtResolve() && surface->sasrt_fixed16) {
     const int rt_bias = int32_t(surface->color_info_word << 6) >> 26;  // RB_COLOR_INFO bits 20-25
     clamp_bound = std::ldexp(32.0f, -rt_bias);  // the stored range, in export units
     exp_bias += rt_bias;                        // the resolve then scales by 2^(rt_bias + exp_bias)
     force_drawn = true;                         // take the drawn path even when the sum is 0 (it must clamp)
   }
   ```
   - Take the drawn path (`biased_slot`) when `exp_bias != 0 || clamp_bound != 0`.
   - Pass `clamp_bound` to `DrawCopyFromSlotLocked` (a new argument, default 0) and from there in `push.scale[1]`. It
     is set to 1.0 today and resolve_copy_ps does not read it, so its default must become 0.
   - resolve_copy_ps.hlsl:
     ```hlsl
     float4 v = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(texel, 0));
     if (g_Push.scale.y > 0.0) v = clamp(v, -g_Push.scale.y, g_Push.scale.y);  // lp3-nx: fixed16 targets (whiteout-t21)
     return v * g_Push.scale.x;
     ```
   - Do the same in `DrawSampleGridResolveLocked` if a fixed16 source can reach it (not seen in LP3).
   - `surface->color_info_word` is refreshed on every bind (surfaces.cpp:1483/1664), so it holds the bias of the pass
     that wrote the target last.
3. This fixes H1 and H2 together. For LP3's bias 5 with resolve -5 the net effect is `dest = clamp(out, -1, 1)` on all
   four channels, which is what the console does.
4. Caveats:
   - Only a biased fixed16 target that is *sampled directly*, or blended with DST_ALPHA or SRC_ALPHA, would differ. LP3 has none.
   - The pipelines of these 11 pixel shaders lose constant 925, so they take the variant without it. That is one-time
     pipeline work, not new translations.

### Fix A (exact, general; the long-term form)
1. XR/shader_common.h: add `[[vk::constant_id(986)]] const uint g_lp3TargetFixed16 = 0;` (4 bits, one per target).
2. In `banjoTrim`, replace the saturate:
   ```hlsl
   if (bias != 0u) {
       if (((g_lp3TargetFixed16 >> target) & 1u) != 0u)
           c = float4(clamp(c.xyz, -32.0, 32.0), clamp(c.w * biasScale, -32.0, 32.0));  // k_16_16(_16_16): -32..32
       else
           c.w = saturate(c.w * biasScale);
   }
   ```
3. The flag needs a key field: key.reserved is full (bits 0-31). Add `uint32_t target_fixed16;` to PipelineKey, set it
   in draw.cpp next to line 8305 from `t.colors[i]->sasrt_fixed16`, and emit constant 986 in pipeline.cpp next to 925.
   This bumps `kListVersion` (pipeline.cpp:728) and the size static_assert (pipeline.cpp:734).
4. The biased resolve still needs the ±32 clamp of Fix B step 2 (with `clamp_bound = 32`, no bias folding).
5. Cost: every pixel shader is retranslated and the shipped DKSH cache is rebuilt (see perf-t20-basepass.md for what a
   cold cache costs).

### A/B with toml only (no build; partial)
- Set `halo3_renut_target_gamma_bias = false` and `blur_renut_resolve_exp_bias = false` (both kInitOnly).
  - The bias-5 passes then write their exports unscaled and their -5 resolves copy them unscaled. The DOF/bloom chain
    becomes `dest = out`: the console's result without the ±1 clamp.
  - Side effect: the scene's bias -4 resolve (BBCA02F0 -> 44823A80) and the partial bias -5 heat-haze resolves lose their bias.
    The near-field DOF (07DEB2C3 captures) and the heat haze then come out 16-32x too bright.
- Judge only outdoor shots without 07DE (the 196-201, 204 and 205 kind).
- Expected if H1 holds: the sky goes back to dark blue and the blur and white haze disappear.

## 6. Test-22 check (one console run with Fix B)
Toml: `lp3_renut_diag_drawlog_on_capture = 4`, `lp3_renut_diag_value_probe = true`. Capture the 195 cutscene, the
202/204 outdoor area and a cave.

Expected in the `[probe]` lines:
- 44823BC0 alpha max above 0.03125 (up to 0.25).
- 44823AC0 alpha between 0 and 1 (not pinned at 0.03125).
- **AC0/8737 <= 0.25 in every burst** (probes.py, column x <= 1.00).
- No rgb above 1.0 in any bias -5 destination.
- 44823B80 means of about 0.01-0.05 outdoors instead of 0.18-0.34.

Visually, outdoors should become a dark blue snowstorm with local fire glows, and caves should be slightly sharper (sec. 7).

No new instrumentation is needed: the existing probe lines already show the cap (alpha pinned at 0.03125) and the
amplification (x > 1). The same columns confirm or refute the fix in one run. If Fix B is built with its key, the A/B
is `lp3_renut_fixed16_bias_at_resolve = false` against `true` at the same spot. With it off, the probes and the picture
should match test 21.

## 7. The faint "mesh / grid" in caves (G, ~50 %)
The same cap explains it. AC0's alpha (B0A2's sharpness) is 0.03125 in every frame, caves included (sec. 2). So the
tonemap's `lerp(dof*4, scene/32, dof.a)` shows about 97 % of the half-size DOF image (8737's depth-aware 4-tap
downsample, 640x360 guest, 480x270 host at the 0.75 scale) and only about 3 % of the full-resolution scene. A
half-resolution image upscaled at a non-integer host scale, with 3 % of the sharp image on top, gives a faint regular
pattern that shifts with the camera angle, and the whole picture is slightly soft.

The prediction: with Fix B the in-focus pixels take the full-resolution scene, and the grid should go away. If it
stays, the next suspects are the shadow-projection / attenuation path (lights-t20.md B1), and a probe of 44823DC0 is the
next step.
