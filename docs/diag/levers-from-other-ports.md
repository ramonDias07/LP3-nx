# LP3 levers from other ports (progressive notes)

## Key finding 1: Deadpool (UE3, working) turns OFF five base defaults that LP3 still has ON
Deadpool dist/switch/deadpool-nx/deadpool.toml ("Renderer & Texture safety fixes (prevents black floor / missing textures)")
and commit cc060d4a flip the source defaults:
  banjo_deko3d_native_16bit=false, banjo_renut_dynamic_texture_rows=false, banjo_renut_keep_unused_targets=false,
  blur_renut_texture_pool=false ("OFF by default for UE3 to avoid stale render target reuse"), banjo_renut_stream_redeem=false,
  banjo_async_present=false, spin_hint_yield=false, blur_small_alloc_mb=0.
LP3 (lp3-nx app/src, newer base): all of these default ON (true / 32) and no LP3 toml sets them.
(cvar default comparison: scratchpad dp_cvars.txt vs lp3_cvars.txt)
The base itself documents this: lp3-nx docs/off-by-default.md:225-245 section 7 "Keys on in the base that a port turned
off for its game" (all deadpool-nx rows), plus "deadpool-nx also turned on blur_renut_edram_inherit (off here, port 86)".
None of it is in LP3's tomls / lp3-notes.md.

## Key finding 2: Deadpool f33b6316 "Near-Death EDRAM view inheritance"
- blur_renut_edram_inherit default flipped false->true (LP3: banjo_renut_tuning.cpp:802 still false).
- SyncColorViewLocked: when no fp10 carry happens (same view already synced, or format pair not 3F->36), Deadpool calls
  new InheritEdramSurfaceLocked(surface) (EDRAM inherit copy of other views' tiles) instead of only warning
  "Resolve through a view of format .. its pixels are not carried over". LP3 draw.cpp:16427 has no such fallback
  (its g_view_sync[4] path only logs). Code is in deadpool-nx-renut draw.cpp around 2555-2680 (refactor of
  InheritEdramBeforeDrawLocked into InheritEdramSurfaceLocked) and 15710-15735.
- Deadpool ea2dffc5: FastDrawLocked sets textures_refilled = true in the "else if (textures_inputs)" branch
  (draw.cpp:11168) -- check LP3 equivalent.

## Key finding 3: target exponent bias handling differs (Deadpool base is older)
Deadpool's base predates blur_renut_target_bias_rgb (blur-nx 2026-11-17, ports 155-156). In Deadpool the colour of a
biased target is NOT scaled by 2^bias on write and the fp10 view encode multiplies by 2^bias. LP3 (bias_rgb=true) scales
the colour at write (shader_common.h banjoTrim, constant 927) and sets the encode param0=1 (draw.cpp:16524).
A/B: blur_renut_target_bias_rgb=false reproduces Deadpool's (working UE3) behaviour.

## Deadpool toml differences vs LP3 app/katamari_switch_defaults.toml (Deadpool value first)
banjo_renut_alpha_to_mask_test false (LP3 true; Deadpool also hard-disabled it in code, 8c90b5ca: `if (false && ...AlphaToMaskTestOn())`),
banjo_renut_smaa false (LP3 true; irrelevant: smaa_after_ps is N&B's 981A6A58F2ABFA42), banjo_renut_anisotropy_cap 2 (LP3 0),
banjo_deko3d_eager_kicks false (LP3 true), banjo_renut_deferred_chain true (LP3 default false), banjo_renut_core_layout false,
katamari_hand_matrix_copy/multiply/translation/sphere_box false, blur_guest_cas_relaxed false, blur_guest_fences_split false,
banjo_stall_watch_seconds 0 (LP3 10), log_level off, banjo_xma_frame_cache true.
Deadpool's README resolution: render_height handheld 720 / docked 1080 (dynamic res keys exist in LP3 too).

## gears2-nx (UE3, own rexglue deko renderer, not renut) host patches gow2/host-patches/
- 0035 clamp-7e3-scene-on-resolve: "Gears of War 2's scene had -0.17 and 74.5 in it, and its post-processing and motion
  blur turned them into black smears"; copy out of a 7e3 target: vec4(greaterThan(t,0))*min(t,31.875) (NaN -> 0).
- 0036 resolve-copy-dest-exp-bias: scene x8 in EDRAM, resolved with -3. LP3/renut already has blur_renut_resolve_exp_bias (on; log shows
  "resolve of 320x180 with exponent bias -5").
- 0041 empty-mip-recheck-and-lod-bias: "level 2 flat surfaces" (symptom 3: flat grey areas).
- 0025 same colour target for EDRAM format aliases (12 = 3, 10 = 2): black scene.
- 0029 depth bias for GEQUAL colour passes after a depth prepass; 3118958 skip the depth prepass (black world).
- 0043 real occlusion queries; perf hooks (sleep in D3D GPU wait sub_82977688), patch_local_regs (24.9->27.3 fps).
renut: dishonored_renut_clamp_7e3 (on) clamps ONLY 7e3 targets with exponent bias 0 (draw.cpp:8027-8040; LP3 log shows
"[7e3] a pipeline with the 7e3 clamp (constant 990 = 1)"). Biased 7e3 targets (UE3 bloom/exposure gather, Blur's bias-5 targets)
are NOT clamped, and with blur_renut_target_bias_rgb the colour is scaled at write: negatives/NaN/>31.875 survive into the
luminance chain -> a NaN/Inf average luminance gives a black tonemap. Lever: clamp at the 7e3 resolve (gears2 0035) or extend
the 990 clamp to biased targets (clamp after the bias).

## singularity-nx (UE3, gears2's SDK renderer)
- SDK 0006 (518c245): linear textures (the Scaleform glyph atlas, k_8 1024x1024) rechecked every frame -> missing letters.
- SDK 0008 (d393459): texture descriptor table 8192 filled -> every new texture empty (black). 32768 + release unused.
- 2fb093f: small vertex/index ranges (text, HUD) always checked whole.
- 0014: vertex buffers read by shader (vfetch) cached: 23-25 -> 27-30 fps. 0002: occlusion results read early: render thread 15%->2% waiting.

## LP3 test 10 logs (diagnostico/logs-teste10-2026-11-25/logs)
- "DRAWS NOT DRAWN: 4430 (... no host shader 4430 ...)" per 10 s window (then 2825, 511): draws dropped for a missing host shader.
- 132x "Resolve through a view of format 06 (1280x720) of EDRAM last drawn as 36 (1280x720): its pixels are not carried over" -> exactly
  the path where Deadpool f33b6316 falls back to InheritEdramSurfaceLocked.
- 23x "[flash] texture 44823D00 (format 6) made from guest memory over resolve destination 44823D40"; "[flash] texture 44823E40 ...
  header (same data) is stale".
- GlobalShaderCache-Xbox360.bin: 54 containers, all 54 already in out/renut_shader_dump (470 files). Material shaders live in the
  compressed .xxx packages: Deadpool shipped "all 13,307 UE3 shaders in the game's .xxx packages" (README:50,170); its tools/lzx_tool.c
  (libmspack lzxd) is the decompressor; scan the decompressed packages with renut_shader_dump.find_shader_headers(aligned=False).

## Mass Effect (masseffect-nx, UE3, own renderer) docs
- post-chain.md: UE3-on-360 pattern: resolve 7e3 scene (raw through the UNORM10 2_10_10_10 view = "ResolverDirect7e3", and biased fmt 32
  with exp bias -3 = "ResolverWithBias"), reuse the EDRAM in another format, then RESTORE the texture back through the raw view
  (f2), additive lights then need f2->f3 conversion (raw 10-bit bits -> 7e3 floats). Also 32-bit word copy (conversion_copy_32) between
  32bpp views. Shader roles by constant names: PS uber blend (SceneShadowsAndDesaturation, SceneMidTones, SceneInverseHighLights,
  GammaColorScaleAndInverse = the "tone mapping" of this UE3 generation), SimpleElement copy PS (Texture, Gamma, SCENE_COLOR_BIAS_FACTOR).
- native-renderer.md:258 "black screen at output: gamma ramp enabled before the game wrote one -> identity ramp". LP3: banjo_renut_game_gamma=false -> ruled out.
- image-defects-feros.md 6.x: Scaleform GFx draws with table-less runtime shaders built by the game's D3D, NOT in any package. The
  textured-cxform PS (oC0 = tex*c2+c3: every bitmap/gradient fill = icons, backgrounds, bars) was missing -> all those draws dropped,
  while solid shapes and text (other shaders) drew. EXACTLY LP3's symptom 2. Fix: add those runtime containers to the package.
  Also: a glyph page/texture allocated at the address of an old freed resolve destination was sampled from the stale resolve image
  (blank letters/icons) -> masseffect_native_resolved_cpu_overwrite. Pause menu VS CD057930742AFE84 missing too (dropped draws).

## LoS1-nx (github.com/FurryLilManChild/LoS1-nx, Castlevania LoS, Mercury engine, renut base from mof-nx) - the "losnx" project
- progress-log: codegen speed options (sa2-nx's set) 14 -> 22.2 fps (+59%); LP3 already has them in its toml (cr_as_local,
  non_volatile_as_local, non_argument_as_local ... checked).
- 540p at stock clocks: renut_resolution / sa2_render_height_handheld, reblue-XenosRecomp-540p-scale.patch, fragscale-aware package:
  heavy scene GPU 35-40 -> 20-23 ms. Game engine cvars from the toml (los_engine_vars: R_ShadowMaps=0 +35%).
- renderer: FVF declarations built inside the device need registered copies (frames were black) - b06a6086.

## dishonored-nx (github.com/cznn999/dishonored-nx, UE3 on Renut/deko3d!) 0.50
- src/renut_engine/gpu/render/occlusion.cpp: REAL occlusion query results (dishonored_renut_occlusion_queries, _wait_us 50000,
  _budget_ms 400): "the GPU drew what walls hide (3,600-3,900 draws a frame, 36 ms of GPU)"; "5 fps looking one way, 30 the other".
  LP3 today: blur_renut_occlusion_queries answers every query "1000 samples passed" (test 10 log) -> UE3 culls nothing ->
  ~3000 draws/frame, 60 ms GPU. Guest layout there is Dishonored's (sub_82A548C0 batch +812, harvest sub_827428B0), to be found in LP3.
- 480p internal (dishonored_render_height_*) + CAS/FSR upscale; 4 cores via forwarder NPDM (LP3 already has 0xF cores).

## mk9-nx (github.com/Thorhax/mk9-nx, UE3 Mortal Kombat 9, renut/deko3d)
- docs/mk9-notes.md "Shaders from the game files": runtime dump alone -> "logo backgrounds white, 3D scenes mostly missing";
  UE3 keeps material shaders in RefShaderCache/LocalShaderCache inside the .xxx packages; shaders/tools/ue3_shader_scan.cpp
  (from masseffect-nx) + ue3_shader_locate.cpp (b5fe1561): 1,184 packages, 21,093 distinct containers, every runtime one among them.
  MK9/ME packages: 9E2A83C1 00020000 csize usize, 128 KB blocks LZO1X. LP3's GFxUI.xxx starts 9E2A83C1 00020000 00004540 0001CFFE
  (same chunk layout, fully compressed packages with .uncompressed_size sidecars); the codec must be checked (LZO / zlib / LZX;
  Deadpool ships tools/lzx_tool.c = libmspack lzxd).
- Direct3D rewrites containers at bind (vertex-declaration patching): those only come from runtime capture (LP3 already captures).
- 17fba28d: "huge flat-coloured triangles": render thread records a frame's draws only once the game reached Swap (mk9_record_after_swap).
- eb615249 / "Single-sample host targets": MS depth resolve reads 0 on deko3d -> black floor / fog over everything. LP3 msaa_level=1 already.
- Deadpool also: masseffect_io_summary_s=0, masseffect_io_warning_ms=0, switch_perf_count_calls=false, log_level off (LP3 test 10 log
  has ~3000 SLOW io warning lines; logging to SD costs frame time in perf tests).
- LP3 drop path: draw.cpp:13537 `if ((!host_vs || (ps && !host_ps)) && ++g_dropped_draws[kDropHostShader]) return false; // missing
  from the shader cache`. Test 10 captured 12 new shaders (07FD0E7F..., 0EB1DF9D..., 1D5EE36A..., 3671FBAB..., 40F14621...,
  5FFDEA21..., 6E2F73BB..., 71A5A8B7..., 79317214..., BF794E72..., C840DC22..., E8B55A32...), none in out/renut_shader_dump yet, while
  4430 draws per 10 s were dropped. One of them may be the tonemap/uber composite or the GFx fill PS.
