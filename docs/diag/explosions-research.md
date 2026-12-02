# Explosions: GPU cost research (2026-11-29, read-only, Opus)

Goal: cut the +6..+16 ms GPU that creature explosions add (calm ~29 ms, fights 35-45 ms, ~22 fps).
Measured cost split (ESTADO_LP3 28/11 09:10 and t43): particles PS 71C25927 +2.0 ms (13 quad lists, ~9 draws of
~130 kpx, blend 01000706 = SRC_ALPHA/INV_SRC_ALPHA, depth test on, no depth write), 0F379F0A +0.8 (same state),
flares of the explosion lights 2798DBD4 +1.9 + composite +1.0 (already half res, t35), 08AC48B3 +1.1 (vertex-bound,
6 draws of a 37k-index mesh per light: most likely the 6 cube faces of a point-light shadow), shadow depth
AA0607A6 +1.0, debris in the depth prepass B2D63EF2 +0.7.
Not re-proposed (ESTADO "Ja tentado e descartado"): dynamic resolution 432-540 (t41, mixed with 2 other changes,
no attribution), FogVolumes, DropParticleDistortion (no reader), Distortion (already off, the t43 win).

## Local facts found for this note
- **UE3 has its own downsampled-translucency path in LP3's code.** Fields bAllowDownsampledTranslucency (+96),
  bDownsampleSceneTranslucency (+100), bAllowDownsampledTranslucencyBehindFogVolumes (+104) have real readers:
  - renut_recomp.200.cpp:13547 (loc_82A0060C): `lwz r11,96(GSS)`, then a per-primitive/material flag (`lwz r10,68(r11)`):
    the per-draw "goes to the downsampled buffer" decision;
  - renut_recomp.265.cpp:12547 (~0x82A71580) and renut_recomp.96.cpp:13907 (~0x82A63520): `+100 && +96` gate a pass
    (scene renderer side);
  - renut_recomp.100.cpp:7290/7340 (~0x82730C80): console Exec toggles of +100/+104 that also force +96 = 1.
  The game's real values are not in the logs yet: the t42/t43 `[LP3 ue3] bools` line is printed before the engine
  initialises (all False, Bloom and LensFlares False too), and later lines only list fields we changed.
- **Target format**: Xenos RB_COLOR_INFO format 10 = 2_10_10_10_AS_10_10_10_10 (render/format.h:136). With the
  defaults renut_format_10bit_exact=true and renut_format_edram_as_variants=true it is **R10G10B10A2_UNORM, 32 bpp**
  (format.cpp:87-91): already full-rate blending on Maxwell. Only a 7e3 target (format 3/12) is FP16 64 bpp here
  (renut_format_7e3_rg11b10=false). So "particles into RG11B10/RGBA8 instead of FP16" is not a lever for these draws
  unless a log shows the scene target is format 3/12 in fights.
- **Maxwell compression/ZCULL already on**: colour targets get DkImageFlags_HwCompression (plume_deko3d.cpp:751),
  banjo_deko3d_depth_compression=true, banjo_deko3d_zcull exists (banjo_renut_tuning.cpp:205, 1831). No free lever
  there; Maxwell's tiled caching (16x16/32x32 bins) helps only while a draw's pixels fit the L2 tile, which big
  overlapping sprites over a whole 960x540 frame defeat.
- **Flare-half path** (draw.cpp:3200-3470): redirects only PS 2798DBD4/E5C7F46D, refuses any draw with depth test
  (`kFlareFbDepth`, dc & 1/2) and any blend other than ONE+ONE (`kFlareFbBlend`), clears to 0 and composites
  ONE+ONE with ui_upscale_ps (bilinear). The run/end machinery (ends on clear/resolve/read/other draw/frame) is
  reusable as is; the depth and blend refusals are what a particle version must replace.

## Ranked techniques
| # | Technique | Source | Maps to LP3 how | Expected gain | Image risk | Effort / kind |
|---|---|---|---|---|---|---|
| 1 | ParticleLODBias +1 (UE3's own particle LOD; explosions are "Direct Set" LOD bursts) | UE3 VFX Optimization / Cascade LOD (docs.unrealengine.com/udk/Three/VFXOptimization.html); t42-system-settings.md sec. 1.3 | cvar lp3_ue3_particle_lod_bias already exists (live). New reason to retry: the t42 crash was proved to be KickLocked's missing return, not this cut | 0 to -2 ms (only emitters that have LOD levels; unknown until tried) | explosions thinner/fewer sprites | **toml only**; A/B with prints, alone in one test |
| 2 | UE3 downsampled translucency (bAllowDownsampledTranslucency +96, bDownsampleSceneTranslucency +100) | UE3 SystemSettings (docs.unrealengine.com/udk/Three/SystemSettings.html); readers above | the engine itself draws flagged translucents into a small buffer and composites with its own shaders; renut just sees new targets | 0 (no material flagged) to -2 ms | engine-made halos; path may be untested on 360 (crash), new shader variants (DKSH stall once) | small code: 2 cvars in the lp3_ue3 table (written after init, as Distortion); first log the game's values |
| 3 | Off-screen half-res particles with depth (Cantlay), extending the flare-half run to 71C25927/0F379F0A | GPU Gems 3 ch. 23 (developer.nvidia.com/gpugems/gpugems3/part-iv-image-effects/chapter-23-high-speed-screen-particles): 2x2 = 1.8x, 4x4 = 2.0x faster on a fill-bound scene | half depth = max of 4 (or nearest-depth) from the scene depth, 1 pass ~0.1-0.2 ms at 480x270; particle blend becomes colour SRC_ALPHA/INV_SRC_ALPHA, alpha ZERO/INV_SRC_ALPHA (transmittance), clear (0,0,0,1); composite dst = dst*A + C (src ONE, dst SRC_ALPHA). Replace kFlareFbDepth/kFlareFbBlend refusals for these hashes; check the PS's VPOS/screen-UV use (soft-particle depth fade) is rescaled | -1.5 to -2.2 ms of the 2.8 ms (+ any other alpha PS added to the list) | soft edges, small halos at silhouettes; order vs other translucents kept by the run ending at any other draw | medium code (reuse run machinery, new depth-downsample + composite pipelines) |
| 4 | Discard near-zero alpha (alpha test ~2/255) on SRC_ALPHA-blended particle draws | UE3 overdraw = layers x pixels (VFXOptimization); particle trimming, E. Persson (humus.name, "Particle trimming") | big sprites have wide transparent corners; a discard skips the ROP read-modify-write there (bandwidth, the suspected bound). Force the pipeline's alpha test (or inject in the translated PS) only for 71C25927/0F379F0A | -0.3 to -1.0 ms | none visible at <=2/255 (HDR target: check alpha is not scaled) | small code, live cvar |
| 5 | MSAA trick: quarter-res 4xMSAA alias (Lost Planet 1, Capcom) | Ericson, realtimecollisiondetection.net/blog/?p=28; Beyond3D Halo Reach debrief (beyond3d.com/content/articles/116/4) | 480x270 4xMSAA colour + depth: PS runs 1/4, depth test per full-res pixel (exact edges). deko3d cannot alias the 960x540 depth as MSAA: copy it per-sample with a sample-rate pass writing gl_FragDepth; resolve by texelFetch(sample) in the composite | -0.5 to -1.5 ms (PS 1/4, ROP still per sample; Maxwell MSAA compression helps) | blockiness inside sprites, edges exact | high code; only if #3's halos are rejected |
| 6 | Scene target to 32 bpp (renut_format_7e3_rg11b10) | Wronski, bartwronski.com/2017/04/02/small-float-formats-r11g11b10f-precision/ | only if a fight log shows the particles' target is format 3/12 (7e3 -> RGBA16F); format 10 is already R10G10B10A2 | 0 (format 10) or -1..-3 ms whole frame (7e3) | **no alpha**: LP3's DOF weight lives in alpha (t21/t26) -> likely breaks DOF; banding | toml (init-only) but high risk; verify format first |

## Not a lever / notes
- Maxwell framebuffer compression and ZCULL: already on (above).
- Soft-particle depth fade: costs one depth fetch per pixel; it only matters if #3 is done (UV rescale), not a cut by itself.
- Xenia/XenonRecomp/UnleashedRecomp: they emulate EDRAM blending at full rate on desktop GPUs and do not cut particles;
  nothing applicable found. No public write-up found of UE3 Switch ports (Borderlands, BioShock, Arkham) cutting
  particles; Digital Foundry coverage only reports reduced particle density/alpha dips (e.g. Dusk, Ys X), i.e. #1.
- 08AC48B3 (+1.1 ms, 6 draws per light) is shadow geometry of the explosion lights, not particles: levers are
  UE3-side (LightEnvironmentShadows +208, DynamicShadows +204 is forbidden by R5) and belong to a separate test.
- One change per test (lesson of t41/t42): order 1 -> 2 -> 4 -> 3.
