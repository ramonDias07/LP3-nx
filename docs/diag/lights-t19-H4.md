# LP3 test 19, lights: H4 (the 540p internal resolution breaks the post-process chain; dropped post shaders)

Read-only. Paths: R = trabalho/lp3-nx, D = trabalho/diagnostico. Scratch in D/luzes-t19/H4 (f3636.txt / f3636_sum.txt =
the test-17 draw log frame 3636 summarised: every draw's PS, target, resolve textures).

## 1. Verdict: H4 is mostly refuted (confidence ~80 %)

### What is scaled (SurfaceRenderScale, R/app/src/renut_engine/gpu/render/graphics_options.cpp:211-252; one caller,
surfaces.cpp:1624 GetHostSurfaceSlow)
- multisampled -> the 3D scale; LP3 shadow depth 800x688 / 400x344 are not "shadow maps" for IsShadowMap (square only)
  -> scaled to 600x516 / 300x258; IsPostProcessBuffer (w*4<=1280 AND h*4<=720) -> 1x; narrow strip (16x512 LUT) -> 1x;
  small depth -> 1x; everything else (1280x720 views, 640x360 colour+depth, 640x360 4x view BBCA02F0, 256x256) -> 0.75.
- Seen in t19 (D/logs-teste19/logs/lp3_001.log): targets 960x540, 480x270, 600x516, 300x258, 192x192 (scaled);
  320x180, 128x128, 16x512 (1x). No 240x135, no 64x64 or 1x1 TARGET (the 64x64 hits are texture uploads).

### LP3's post chain (t17 frame 3636, draws 698-718) and the scale crossings
scene 1280x720 (0.75) -> 8EE9EA10 / 5EEAA7F5 / 8737CA74 into 640x360 (0.75) -> 3A34F86A / 2A2CA189 / 272958142 into
320x180 (1x) -> A04ED5E6 / 7B54A951 / 1BB4EF1B blurs at 320x180 (1x) -> B0A2CA1F back into 640x360 (0.75) -> tonemap
4D44F6C8 at 1280x720 (0.75) reading 44823E40 scene, 44823B80 320x180, 44823D00 LUT, 44823AC0 640x360 -> C77695D3.
There is NO eye-adaptation / average-luminance chain (no 64x64->1x1 targets in 20 draw-log windows); the "luminance"
44823B80/BC0 are 320x180 fp16 at 1x. So "luminance averaged over a partial area" has nothing to act on.

### Why the crossings are sampled correctly
- All post-chain PS sample with normalized interpolated UVs (texture(..., TEXCOORD)); host image = exactly scale x guest
  size (640x360 -> 480x270 etc., no rounding, no padding), so a normalized UV hits the same image point at any scale.
- Shaders that use texel units get the per-texture scale code (draw.cpp:4543 `index = binding.slot |
  binding.scale.code << kResolutionScaleShift`; shader_common.h renutTextureScale/renutGuestSize; deko3d_glsl_opt.py
  pass_scalecodes). In R/out/deko3d_shaders/glsl_opt only 11 of 647 PS do; in the post chain only 070E755B (depth
  2x2 downsample), whose offsets are vec2(1,0)/guestSize -> correct.
- VPOS: gl_FragCoord / SharedConstants.resolution_scale, set per draw to the bound target's scale (draw.cpp:14018).
  3 PS use it (A37D247C, C8DECD93, F9EEEFD8), none in the post chain.
- Resolves: rect scaled by the SOURCE surface, destination made at the source's scale (draw.cpp:17162, 17220-17229);
  4x half-size view resolved from its 1x grid at the same scale code (surfaces.cpp:1362 SampleGridAliasLocked).
- Aliases / EDRAM wipes are per guest tiles (surfaces.cpp:1105, 1174), scale-independent.
- Scale remakes ("another scale") only at the 4 scale switches of t19 (57 in the whole run); the ~500 remakes /10 s
  of 44813E40 are "another fetch description" and equally present at 720p (t13: 1024, t14b: 1628).
- Residual: at 0.75 the guest half-texel / PCF offsets are 0.75 host texel, so 640->320 downsamples and shadow PCF filter
  slightly differently; energy is preserved -> no exposure or bloom-width change expected.

### Earlier tests at 720p (t11, t13, t13b, t14b: "Internal heights: handheld 1280x720", no 960x540 in their logs)
- Haze already existed at 1x (washed-t11.md, tests 10/11), white cave at 1x (cave-white-t14b.md); t13 folha shows the
  strong fire glows too. t14's 540p artefact was the LUT (fixed, scale-colour-t14.md).
- t19 capture 163 (05:05:00) was taken in a 1x window (04:59:38 960x540 ... 05:04:59 "Render resolution 1280x720" ...
  05:05:50 960x540) and is not white; the white captures 161/162/165/167 are at 0.75, so t19 alone cannot separate them.

### Strand 2 (dropped draws)
- None of the 25 post-chain PS (list above + 3E55D8BE, BB02F9F0, F1A6B771, BC20793B, 70339EEE, 84FA0D97) is among the
  192 "not in the shader cache" hashes of t19, and all appear in the t19 GPU profile (4-53 blocks each).
- Capture 161 (white, 05:03:58) sits in windows with 6 and 80 dropped draws (05:03:21, 05:04:11); the 97,524 window is
  05:06:02. Dropped draws are scene materials (floor, translucency, fog volumes); they can remove darkening geometry in
  165-171 but cannot explain 161.

### Coordinator lead: tonemap slot 2 = 44823D00 "guest hash 0000000000000000"
44823D00 is the stacked 16x16x16 grading LUT, not a luminance input. It is filled once a frame on the GPU by
CopyStackedFromResolveLocked (textures.cpp:1048, called at 2290-2296, which sets `t.uploaded = true` but never sets
content_hash) from resolve destination 44823D40 (16x512, written by PS 21F2435A, kept at 1x by the strip rule: "colour
target 16x512 kept at the console's size", 4 lines in t17 and t19). The draw log's "guest hash 0" is a logging artefact
(draw.cpp:10323-10326 prints content_hash for any uploaded texture). Copies happen: "stacked texture 44823D00 ... copied"
saturates its 8-line cap in t17 and t19; the scaled-destination warning ("over a scaled resolve destination") is 0.

## 2. What refutes it in one console run
banjo_renut_render_height_handheld = 720 (section 4), same save, the same scenes (robot light, 161/162/165/167 places).
White bloom / haze / trails still there -> H4 refuted. Gone -> H4 holds; then section 3 locates the pass.

## 3. Instrumentation (no new cvar: the draw log is the switch, banjo_renut_diag_draw_log_s, default 0)
R/app/src/renut_engine/gpu/render/draw.cpp, function DrawLog (line 10293). After the first RGPU_INFO (ends line 10311):
```cpp
  // lp3-nx (2026-11-26, lights H4): the targets' scale, to compare with each slot's (below)
  RGPU_INFO("[drawlog]   target scale {:.3g}", targets.scale.Factor());
```
and replace the slot loop's `source` and RGPU_INFO (lines 10324-10328) with:
```cpp
    const std::string source = t && t->stacked && t->uploaded ? std::string("stacked copy")
                               : t && t->gpu_written ? std::string("resolve")
                               : t && t->uploaded  ? fmt::format("guest hash {:016X}", t->content_hash)
                                                   : std::string("not uploaded");
    RGPU_INFO("[drawlog]   tex slot {}: {:08X} base {:05X}000 fmt {} {}x{} {} scale {:.3g} host {}x{}", r,
              g_drawlog_tex[r].va, f.BasePage(), u32(f.Format()), w, h, source, t ? t->scale.Factor() : 0.0f,
              t ? t->alloc_width : 0u, t ? t->alloc_height : 0u);
```
(Members checked: Targets::scale (draw.cpp:15766), HostTexture::scale / alloc_width / alloc_height / stacked / uploaded /
gpu_written / content_hash (textures.h:51,74,93,103), RenderScale::Factor (render_scale.h).) Toml for the run:
banjo_renut_diag_draw_log_s / _until_s / _every around the bad scene. Proof of H4 = a slot whose host size is not
scale x guest size, or a post PS whose texel-unit math lacks the scale code.

## 4. Toml-only A/B (keys exist: banjo_renut_tuning.cpp:334)
`banjo_renut_render_height_handheld = 720` (also the default). Nothing else must change: CodeForHeightLocked returns 1x
for 720 (surfaces.cpp:407-409); banjo_renut_smaa_after_ps can stay; dynamic handheld is already false. Expect: no
"Render resolution 960x540" line, profile sizes 1280x720/640x360; GPU ~34 ms a frame and ~22 fps as in t14b (t19: 23.6
ms, 26.3 fps). Per this analysis the lights should look the SAME.

## 5. If it held
Fix shape: keep every target that feeds the bloom chain (640x360 colour/depth and the 4x view) at 1x, or recognise LP3's
800x688/400x344 as shadow maps. It would explain bloom/haze only; not trails (temporal) nor the vanished floor (dropped
draws). Better leads: the resolve exponent bias -5 on the 320x180 and scene resolves (flags EC000000; "resolve of
320x180 with exponent bias -5", blur_renut_resolve_exp_bias) and the 7e3/0x36 view paths.
