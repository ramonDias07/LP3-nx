# LP3 test 14b: why the heavy pixel shaders cost 10-22 ns a pixel

Log: diagnostico/logs-teste14b-2026-11-25/logs/lp3_001.log (+ deko3d_variants.txt, deko3d.log in the same folder).
Shaders: out/deko3d_shaders/glsl_opt/ps_<HASH>.glsl. Read-only study; I built nothing. To count instructions I compiled
single variants with out/deko3d_tools/uam-build/uam.exe into the scratchpad. That is the same uam: its fully generic
05A9 DKSH matches the cache entry 50F95F6E175434B6 (1634 instructions). Scripts: scratchpad shadercost/py
(dksh_info.py, variants.py, compile_variants.py, whatif.py, fold_high.py).

"Measured" means read from the log or from a DKSH. "Estimate" means derived from those numbers. "Guess" means not
checked.

## 0. Answer in one paragraph
These pixel shaders are **ALU-bound by instruction count**. Textures, formats and anisotropy are not the cause.
- The specialised variants that run are 376-1148 Maxwell instructions a pixel. Between 50 % and 66 % of that is the
  translator's emulation of Xenos fetch conversions: gamma PWL de-gamma, biased signs and exponent adjust, applied to
  every fetch.
- For fetch constants 8 and up (05A9 has 5 of them, 8D4B 4, 6568 3), this conversion code is still selected at run
  time, so every conversion is computed for every channel.
- Worked example, 8D4B (1 full-screen draw): 1128 instructions × 0.775 M pixels / 12.1 ms = 72 G instructions/s.
  That is 61 % of the 118 G/s peak (256 lanes × 460.8 MHz). The time is simply the instruction count.
- The game's own math is about 220-470 instructions (the "all plain" compiles in section 1). That is roughly what the
  Xenos microcode implies: 1-2 KB of microcode, about 150 vec4+scalar ALU slots.

## 1. Instruction counts (measured: uam DKSH; the instruction count leaves out the scheduling words; "kill" = SPH KillsPixels)
| PS | fully generic | pipeline-generic (drops 901/903/909) | specialised (as drawn, deko3d_variants.txt) | fetch slots 8+ folded (gamma / plain) | all fetches plain (no conversion) | GPRs (spec.) |
|---|---|---|---|---|---|---|
| 05A9CCCC3387C966 | 1634 kill | 1207 kill | **1148** no kill | 828 / 545 | 391 | 77 |
| 8D4B922E5DD4821B | 1818 kill | 1251 kill | **1128** no kill | 877 / 674 | 472 | 67 |
| 6568680B1ED4DE4E | 1307 kill | 758 kill | **661** | 550 / 454 | - | 53 |
| 639B3DC041570631 | 1018 kill | 546 kill | **487** | 422 / 374 | - | 40 |
| B27A8C2008AC0338 | 931 kill | 517 kill | **458** | 406 / 358 | 220 | 40 |
| 095A6D5E52777AB7 | 718 kill | 469 kill | **410** | (no slot 8+) | - | 34 |
| 3AD6C6823D6CD1B3 | 876 kill | 435 kill | **376** | (no slot 8+) | - | 46 |
| A582464AECB2E34C | 626 kill | 324 kill | **270** (909 early-Z) | (no slot 8+) | - | 31 |
| 6E2F73BB24B8D9EA | 27 kill | 27 kill | **11**, writes gl_FragDepth | - | - | 6 |

How the columns relate:
- "Pipeline-generic" is the variant a draw gets while its own variant is not built yet
  (plume_deko3d.cpp:2661-2668 genericDrops; 2848-2882). It keeps 926 and 950-957 but drops 903 (the alpha function),
  so it keeps the discards: KillsPixels = 1. Because the base pass writes depth (depth control 0x766: Z on, Z write on,
  GEQUAL), the depth test then runs late.
- The specialised variant (903=8: alpha always passes) has no kill, so the hardware tests depth early.
  banjo_deko3d_early_z (909) never applies here: it is only used for draws that write no depth
  (banjo_renut_tuning.cpp:390).

What the translator adds that a hand-written shader would not (glsl_opt/ps_B27A8C2008AC0338.glsl):
- Per fetch: a conversion block. It loads the sign/gamma/exponent bits from g_UboShared (v[24..27]) or from the
  constants 950-957. It then runs the PWL de-gamma: clamp, 3 compares, 6 selects, ×261120, FMA, trunc rounding and
  ×1/1023, about 14 operations a channel, then the ×2-1 select and ×exp2(exponent) (lines 234-277, 341-384).
  - pass_fetchconv folds this only for fetch constants 0-7 (tools/deko3d_glsl_opt.py:1290 and :1296,
    `if r >= 8: return`; draw.cpp:8142 `textureFetchMask & 0xFFu`; pipeline.cpp:514).
  - For slots 8 and up, the "if" is flattened by uam (bra = 1-10) into selects over every conversion of every channel.
  - In the shaders that run, 32775 = gamma on xyz is the common word (deko3d_variants.txt), so the de-gamma is real
    work, not dead code.
- Alpha test emulation: DK_ALPHA_FUNC is read from UBO v[34].w, with dk_alpha_pass and the "vivaEarly" quad-uniform
  early discard using dFdxFine/dFdyFine (lines 199-223, 334-340, 670-676). It is generic-only; 903=8 folds it.
- Smaller items, cheap or folded:
  - blend-skip discard (900), VS-kill discard (914), zero-input macros (906), output trim, target bias and gamma encode;
  - the 7e3 clamp (990 = 1, isnan plus clamp, about 8 operations);
  - Xenos rsq/log clamp to ±v[83].w, a run-time bound and not a literal (lines 618-620).
- No loops. In the specialised variants the only branch left is the exit (bra = 1).

## 2. Which variant was in the profile blocks (from the log, partly inferred)
- PC cache shipped in test 14: 2475 entries. Of the 9 heavy shaders, only 8D4B's specialised variant was in it
  (3831C012BE60C806). The SD held 2690 entries at start (line 12): test 14 added the rest. Missing from the PC cache:
  05A9 F838F116FF6E36A3, B27A 2B37B8E6C122B677, 3AD6 ACDF5DA8AED18F55, 639B A6D90A7B4CE0ECBA, 6568 440118A3D3A7229F,
  A582 AA7C7721CB83B1EB, 095A 920999BE80AE19C9.
- **B27A:** its specialised variant (903 8) compiled in the background at 21:27:32.0 (log line 3059), before the heavy
  windows (21:27:33 onward). Its cost a pixel stays at 11.4-13.6 ns in all 6 windows, so the specialised variant ran
  throughout.
- **8D4B:** 15.0-15.6 ns a pixel in all 4 windows, and the specialised variant was in the cache, so it ran.
- **A582:** specialised variant compiled at 21:27:33.1 (log line 3163).
- **05A9:** no compile line. Only the first 64 non-blocking compiles are named (plume_deko3d.cpp:2238), and test 14b
  did 193. Its cost fell from 27 to 22 to 17 ns a pixel between 21:28:14 and 21:28:35. That fits a late swap from the
  pipeline-generic variant (late Z) to the specialised one. This is an inference.
- Stage totals at the end: 713 stages given the generic variant, 446 swapped in; 5 blocking compiles, 3.56 s in all.
- Conclusion: the steady-state numbers are mostly the specialised cost. The generic variant adds 5-17 % more
  instructions plus late Z, in the first 60-90 s after a new area.

## 3. What each heavy shader is in UE3 terms (inferred from state and code)
- All of B27A, 639B, 3AD6, 05A9, 6568, 095A and 8D4B are **opaque base-pass material shaders**. They draw into the
  1280x720 7e3 scene (host format 10) with blend 00010001 and depth 0x766 (GEQUAL, Z write), after the depth prepass.
  Their code:
  - 6-15 texture fetches;
  - a two-layer blend weighted by vertex colour COLOR0;
  - 1-2 normal maps rebuilt with z = sqrt(1 - x² - y²);
  - a directional light from v[254], v[252] and v[253];
  - specular exp2(log2(N·H)·power).
- 8D4B is 1 draw covering 84 % of the screen, with 2 layers and 2 normal maps: the ground or terrain mesh. 095A is a
  second large ground mesh. 05A9, B27A and 639B are many-draw props and rock materials.
- A582 (additive 01000101, no Z, 1-2 draws covering the screen, the same texture pairs at two UVs) looks like an extra
  dynamic light's additive pass over the same ground.
- 6E2F73BB: shadow-depth PS, 800x688 D24S8. It writes `gl_FragDepth = saturate(T4.x*c3.x + c4.x)` (UE3's linear
  shadow depth). 139 draws and 5.1 M fragments a frame, about 9x overdraw, all with late Z because of the depth write.
  It cannot go through banjo_gpu_depth_only (draw.cpp:10217 needs no kill and no depth write).
- None of the expensive work is SSAO, DOF, bloom or fog. The whole post chain at 640x360/320x180 costs under 3 ms.
  UE3 post SystemSettings would buy little. Shadows (6E2F, 3.5 ms) and scene-colour resolves (2.2 ms) are the only
  ini-reachable items.
- **UE3 ini:** trabalho/game_root/LostPlanetGame/CookedXbox360/Coalesced_INT.bin is AES-encrypted (header a5 ab 82 f4).
  Its SystemSettings cannot be read or edited without the key from default.xex, or a hook on GSystemSettings after
  load. There is no ini-only lever today.

## 4. Textures and samplers (measured: not the cause)
- DXT and DXN stay compressed: BC1/BC2/BC3/BC4/BC5 (render/format.cpp:270-287). Test 14b uploads are guest formats 18
  (DXT1, 39) and 20 (DXT4_5, 9), up to 1024²; host format 55 = BC1_UNORM.
- No anisotropy: "samplers made: 4096 without anisotropy" (log line 3420); the game asks for none.
- Trilinear only where the fetch constant asks for it (textures.cpp:2844-2845). Mip chain capped at
  MaxMipLevel (textures.cpp:825).
- Main depth is D32F_S8 (host 33) for D24FS8; the shadow maps are D24S8 (host 76).
- Fetch cost: 9 trilinear BC fetches × 1.6 M pixels = 14 M fetches, about 3-4 ms of texture-unit time at 16 TMU.
  That is well under the ALU time.

## 5. The ~5 colour resolves of format 77 (2.2-4.7 ms)
- Host format 77 = R10G10B10A2_UNORM. "[formats] colour target 1280x720: guest format 54 (2_10_10_10_AS_16_16_16_16),
  EDRAM colour format 2, host format 77": these are the scene and light-buffer resolves through the 10-bit view, plus
  about 2 a frame of "7e3 encoded" view syncs (SyncColorViewLocked: 228 per 10 s).
- Colour hand-over (window 21:28:55): 1159 not drawn, 835 drawn after all.
  - All "drawn after all" fall under cause 7 (213, "a draw writing the target") or 9 (622, "other").
  - Cause 9 is the target being **bound again** for drawing (BindTargets, draw.cpp:2513-2516). UE3 resolves the scene
    and keeps rendering into it (translucency, lights).
  - The copy is needed. Hand-over can only skip it when a whole clear comes first (235 taken at a whole clear).
- Plus 228 "drawn at once: format or kind" per 10 s: resolves into another format, which hand-over cannot do.
- Cost check: 5.3 full-screen passes × (4 B read + 4 B write) × 0.92 M pixels = 39 MB, about 1.7-2.0 ms at
  20-25 GB/s. They are bandwidth-bound and already near the floor.
- Only fewer resolves (UE3 distortion / light shafts off, ini locked) or a narrower format would cut this.
- Depth resolves (1.1-1.3 ms): 201 of 204 hand-overs were drawn after all ("other"), for the same reason.

## 6. Ranked levers
Gains are per frame, 720p handheld. Scene A = 21:27:43-21:28:04 (88-95 ms); scene B = 21:28:45-21:29:15 (40-42 ms).

### Settings and files only (no new code)
1. **Ship a complete specialised DKSH cache.**
   - What: pull /switch/lp3-nx/deko3d_shaders.bin (2690 entries plus what 14b added) and deko3d_variants.txt from the
     SD. Run `tools/deko3d_variant_cache.py --generic --variants deko3d_variants.txt --runtime-log <14b logs> --merge
     <SD cache>` (perf-t13 item A), then push it back.
   - Measured: 8 of the 9 heavy specialised variants were missing from the shipped cache. Pipeline-generic → specialised
     is -5…-17 % instructions plus early Z. Test 14b had 5 blocking compiles (3.5 s).
   - Gain: steady state 0-3 ms (estimate); the first minute in each new area, the generic phase and the hitches go
     away. Risk: none (same pixels).
   - Keep `banjo_deko3d_background_compile_share = 100` (banjo_renut_tuning.cpp:548) until no "run-time variant" lines
     appear.
2. **540p internal resolution in handheld.**
   - Keys: `banjo_renut_render_height_handheld = 540` (tuning.cpp:334) and `banjo_renut_smaa_after_ps =
     "C77695D32754A122"` (tuning.cpp:329). Blocked by the test 14 colour bug (docs/diag/scale-colour-t14.md, in progress).
   - The heavy shaders are pixel-bound, so they scale with the pixel count (×0.5625).
   - Gain (estimate): scene A -20…-25 ms, scene B -7…-9 ms. The 800x688 shadow map does not scale.
   - Risk: softer image, plus the colour bug until it is fixed.
3. **Docked at 768 MHz.** Set `banjo_renut_render_height_docked = 720` and `banjo_renut_display_height_docked = 720`
   (tuning.cpp:345, :350); the built-in values are 1080. Gain: about -40 % of all GPU time (clock ratio 1.67, estimate).
   Risk: none.
4. `renut_format_7e3_rg11b10 = true` (ultimate.cpp:340), **not exact**: the 7e3 scene in 4 B instead of 8.
   - Halves the scene's ROP, additive-blend and 7e3-encode bandwidth. The format 77 resolves are already 4 B.
   - Gain 1-2 ms (guess).
   - Risk: no alpha; UE3 may read the scene alpha. A/B on screenshots.
- There is no UE3 ini lever: Coalesced_INT.bin is encrypted (section 3).
- Not worth trying (measured):
  - anisotropy keys: the game asks for none;
  - depth-prepass removal (perf-t13 B): the prepass VS B2D63EF2 is only 1.6-3.2 ms, and it is what makes Zcull reject
    hidden base-pass pixels;
  - banjo_deko3d_gpr32: its list is another game's shaders.

### Code (exact first)
5. **Extend the fetch-conversion constants to fetch slots 8-15** (exact).
   - Measured: specialised 05A9 1148→828 instructions (-28 %), 8D4B 1128→877 (-22 %), 6568 -17 %, 639B -13 %,
     B27A -11 %.
   - Gain: scene A -3…-5 ms, scene B -3 ms, -6 ms where 05A9 fills the screen (estimate, time ∝ instructions).
   - Recipe:
     - tools/deko3d_glsl_opt.py:1260-1330: accept r < 16 (new IDs, for example 974-981; _fc_decl, signs/gamma/exp),
       and handle the EXP regex for v[2..3].
     - render/draw.cpp:8141-8147: mask `0xFFFFu`, words [20..23].
     - Grow PipelineKey::sasrt_words from 20 to 24 (draw.cpp:7923-7925 static_assert).
     - render/pipeline.cpp:514-517: loop to r < 16 with the new IDs; pipeline.cpp:841-844 zeroes the A/B off half.
     - tools/deko3d_variant_cache.py key code.
     - Then regenerate glsl_opt and the whole DKSH cache.
   - Risk: low (same pixels by construction); one cache rebuild.
6. **Cheaper exact PWL de-gamma** in the translator.
   - The curve is convex (slopes 0.249/0.499/0.997/1.994 per segment, continuous at 64/96/192 of 255). It can be
     written as max of 4 FMAs, plus the existing trunc rounding: about 9 operations a channel instead of about 14.
   - Gain -10…-20 % of these shaders' instructions, so -3…-8 ms (guess; not compiled).
   - Needs a bit-exact sweep of all 256 inputs. Where: the conversion emitter in tools/deko3d_glsl_opt.py, or the
     translator that writes the 261120 blocks.
7. **Host sRGB views for gamma-only fetches (rgb gamma, alpha linear)** (not exact).
   - BC1/2/3_UNORM_SRGB, R8G8B8A8_UNORM_SRGB in render/format.cpp plus the view per fetch, and the 926 plain bit for
     those fetches.
   - Upper bound measured ("all plain"): 05A9 1148→391, 8D4B 1128→472, B27A 458→220 (-52…-66 %).
   - Gain: -35…-50 % of the base-pass shader time, -8…-20 ms (estimate).
   - Risk: sRGB is darker than the Xenos PWL in the mid-tones (input 0.5 gives 0.214 instead of 0.248, -14 %; input
     0.25 gives 0.051 instead of 0.062). It also de-gammas before filtering, which is closer to the console's hardware.
     Needs an A/B.
8. **Shadow-depth PS 6E2F73BB**: put its linear depth in the VS (z = T4.x*c3.x + c4.x, depth clamp) and drop the PS.
   The rasteriser can then run Z-only with Zcull.
   - Exact only if the light projection is orthographic (check that VS 5FFDEA21 writes w = 1).
   - Gain up to 2-2.5 of its 3.5 ms (guess). Risk: medium.
9. **UE3 SystemSettings through a hook or the AES key**: whole-scene shadows or shadow resolution (6E2F 3.5 ms),
   distortion and light shafts (scene-colour resolves 2.2 ms), MaxDrawDistanceScale and DetailMode (per-draw vertex
   cost: B27A draws with 0 pixels cost about 26 µs each, 05A9 about 60 µs).
   - Gain 3-6 ms (guess). Effort: high (key in default.xex, or a hook after the ini load).
- The colour resolves have no hand-over fix (section 5).
