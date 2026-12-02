# LP3 test 20: why the opaque base-pass pixel shaders cost so much (1501B17E, F5D8193B, 279FEC76, F9804410)

Read-only study. I built nothing and changed no code. To count instructions I compiled single variants with the
project's own uam (`F:\ClaudeAUX\lp3\lp3-nx-out\deko3d_tools\uam-build\uam.exe`) into the scratchpad. The method is the
same as in shader-cost-t14.md.

- L = `trabalho\diagnostico\logs-teste20`. The profile rows come from `t20_prof.py` over `t20_all_concat.log`.
- My scripts are in the scratchpad `t20\` folder: `pershader.py` (one PS over time), `opaque.py` (opaque, blended and
  prepass sums per window), `frame1.py` / `cmp.py` / `dups.py` (drawlog frames), `compile_all.py` / `w3.py`
  (instruction counts) and `fit.py` (linear fit).
- Labels used below: **M** = measured, **E** = estimate from measured numbers, **G** = guess.

## 0. Answer

1. **The slow phase is mostly the generic shader phase. The scene is only part of it.** 1501B17E (and F5D8193B and
   279FEC76) are new in test 20. Test 19 still logged "Shader 1501B17EC096503C is not in the shader cache"
   (logs-teste19 lp3_001.log, 05:05:12). None of their pipelines or variants could be in the shipped DKSH cache
   (25 623 variants, built from sd-cache-teste19).
   - From 16:14 to about 16:17 the draws ran on the **generic** pipeline or variant while uam compiled the real ones in
     the background.
   - uam compiled **633 variants**, about 450 ms each, from a single thread (end of log: "DKSH cache 1465 hits, 633
     added").
   - **Measured:** the generic 1501B variant has **1143 Maxwell instructions and SPH KillsPixels = 1** (late Z). The
     specialised variant has **551 instructions and kills = 0** (early Z).
   - **Measured:** at the same opaque pixel load, the base pass cost halves once the specialised variants arrive
     (section 2).
2. **After the swap, these shaders are still ALU-bound.** In the specialised 1501B, **280 of the 551 instructions (51 %)
   are the translator's Xenos fetch conversions**: PWL de-gamma on 7 of the 9 fetches, slot 8 included. With every fetch
   plain, the same shader is 271 instructions (M). The pixel count is 1.0-1.7 M a frame, 2-3x the 960x540 target even
   with early Z working. That part is not explained yet. Section 4 has the test-21 counter that settles it.
3. **The test ran handheld**, at GPU 460.8 MHz, not docked. Proof: rex_stderr.log "[apm] SET configuration 0x92220008
   ... GPU 460.8 MHz", every "clocks:" line says GPU 460.8 MHz, and "WindowSwitch: handheld mode". The docked toml keys
   (720/720) were not in use.

## 1. Facts from the log (M)

### 1.1 The profile split shows a step at about 16:17, not a change of scene

- Command: `pershader.py t20_all_concat.log "PS 1501B17E"`.
- Cost per pixel = ms ÷ (M pixels shaded); the per-draw term is fitted separately below.

| window | GPU ms/f | 1501B ms | draws/f | M px | ns/px | zcull w0 / w1 |
|---|---|---|---|---|---|---|
| 16:15:41 | 79.8 | 27.5 | 114.9 | 1.620 | 17.0 | 220442 / 203302 |
| 16:16:02 | 88.7 | 21.6 | 68.8 | 1.276 | 16.9 | 162015 / 90706 |
| 16:16:43 | 74.2 | 25.7 | 64.3 | 1.608 | 16.0 | 180785 / 194718 |
| 16:16:53 | 54.9 | 17.0 | 45.7 | 1.089 | 15.7 | 110813 / 106884 |
| 16:17:04 | 40.4 | 8.0 | 30.5 | 0.622 | 12.8 | 53369 / 43559 |
| 16:17:14 | 48.4 | 8.4 | 31.2 | 0.900 | **9.3** | 64483 / 43851 |
| 16:18:25 | 53.9 | 13.4 | 57.9 | 1.300 | 10.3 | 151106 / 229480 |
| 16:18:58 | 60.8 | 16.8 | 63.0 | 1.734 | **9.7** | 153868 / 100728 |

**Least-squares fit** (`fit.py`, `ms = a·draws + b·Mpx`):

| PS | before the step: a, b | after the step: a, b | step | max residual |
|---|---|---|---|---|
| 1501B | 59 µs/draw, 13.0 ns/px | 18 µs/draw, 9.4 ns/px | 16:17:00 | 1.7 ms |
| F5D8193B | 191 µs/draw, 8.1 ns/px | 24 µs/draw, 6.8 ns/px | 16:16:40 | 0.06 ms after; 1.1 ms before |

- F5D8193B's per-pixel cost by window: 14-16.7 ns/px up to 16:16:22, then 7-9.7 ns/px from 16:16:53 on.
- 279FEC76: 16.6 ns/px at 16:15:41, then 10.3-11.0 ns/px.

### 1.2 The renderer's own counters show a long generic phase

These are from the 10 s lines. The "specialised bools" line reads: draws, of them on the generic pipeline while theirs
was built, pipelines built.

- **On the generic pipeline, per 10 s:**
  - 1087-3365 at every line from 16:14:17 to 16:16:39;
  - 770 at 16:16:49, then 216-449 from 16:16:59 to 16:18:19;
  - 0-4 from 16:18:29 on.
- **uam compiles (cumulative):** 0 at 16:14:07, 325 at 16:17:09, 504 at 16:19:09, 633 at the end.
  - The average is about 450-475 ms a compile, so the uam thread was about 85 % busy for 3 minutes.
  - "stages given the generic variant meanwhile" reached 1263 by 16:18:39; "swapped in" was 560.
- **Blocking compiles:** "blocking (prebuild waits)" reached 231. These are generic variants that were not in the cache
  and were compiled inline by the prebuild worker (deko3d.log, for example "base 42550 bytes 2ff1f1bb..." =
  F5D8193B's GLSL).
- **1501B:** its only named compile is "background run-time variant ... base 39950 bytes 2d77ade8a2612d52: 901
  65520u" (16:14:32). That is the bool-generic pipeline's PS variant (`v1` below). The specialised one is not named,
  because only the first 64 compiles are named (plume_deko3d.cpp:2236).

### 1.3 The variants (M, uam DKSH; "kills" = SPH KillsPixels, which makes Z late)

The constants are those in deko3d_variants.txt. Instruction counts leave out the scheduling words.

| PS | fully generic | v1 = bool-generic pipeline (alpha_func 0) | plume-generic (drops 901/903/909) | **specialised (as drawn)** | specialised, all fetches plain |
|---|---|---|---|---|---|
| 1501B17E | 1143 kill | 1143 kill | 610 kill | **551, no kill** | 271 |
| F5D8193B | 1142 kill | 1142 kill | 618 kill | **559, no kill** | 279 |
| 279FEC76 | 1469 kill | 1469 kill | 697 kill | **638, no kill** | - |
| F9804410 | 923 kill | 923 kill | 513 kill | **454, no kill** | - |

- Specialised 1501B constants: 901=65520 903=8 926=3, 950/951 = 32768 (plain), 952-957 = 32775 (gamma xyz), 977=1,
  978=32775 (slot 8 gamma), 990=1.
- An extra compile with only `903=8` (1501B): 1084 instructions, no kill. Folding the alpha test gives early Z but only
  -5 % of the instructions. The generic variant's cost is the fetch conversions it has to work out at run time.

### 1.4 The base pass at the same pixel load, before and after (`opaque.py`)

Sum of opaque "960x540 color+depth | PS" rows.

| window | GPU ms/f | opaque ms | opaque M px | ns/px | blended ms |
|---|---|---|---|---|---|
| 16:16:02 (generic phase) | 88.7 | 54.2 | 6.52 | 8.3 | 17.1 |
| 16:15:51 (generic phase) | 87.2 | 55.6 | 6.40 | 8.7 | 14.9 |
| 16:17:24 (after) | 62.4 | 27.2 | 6.30 | 4.3 | 13.5 |
| 16:17:44 (after) | 52.7 | 20.2 | 5.48 | 3.7 | 11.2 |

At the same 6.3-6.5 M opaque pixels a frame, the opaque work drops from about 54 ms to about 27 ms. The blended work
does not change. This is the measured size of the generic phase in this area.

## 2. How a draw reaches the generic variant (code, M)

1. **render/pipeline.cpp:1502-1548 (GetPipelineSlow).**
   - A key with any specialisation (alpha_func, fetch_pad, sasrt_words, fetch_types, bools; `Specialised()` at
     :1285-1300) that is not built yet goes to a prebuild job (`SpecialisedPipeline`, :1231-1281).
   - Meanwhile the draw takes a generic key: `generic.alpha_func = 0` (:1531), fetch_types, fetch_pad and sasrt_words
     cleared. Its PS has the run-time alpha test (discard, so late Z) and every fetch conversion is chosen at run time.
     That is `v1`: "901=65520 929=0 904=1 913=1" in deko3d_variants.txt.
2. **Prebuild worker (pipeline.cpp:1140-1166).** It runs `Build`. In Build, plume `loadVariant` (plume_deko3d.cpp:3096-3103,
   2757-2882) looks for the full variant:
   - If the variant is not in the cache, the request is queued on the single uam thread (`queueAsync`, :2686-2723; a
     draw's request goes before the background ones but after the blocking ones and the other draws').
   - The pipeline then gets the plume-generic variant (`genericDrops`, :2661-2668: drops 900/901/903/904/905/906/909,
     920-923, 929, bools). That variant still kills.
   - If the plume-generic variant is not in the cache either, it is compiled inline: "blocking (prebuild waits)".
3. **The swap.** The specialised variant swaps in after its uam compile: "swapped in", `refreshPipeline`.
4. **Constant 909 (early depth) is never set for these draws.** It is only for draws with no depth or stencil writes
   (pipeline.cpp:545-553, `!(dc & 4u)`; RB_DEPTHCONTROL 0x00700766 has bit 2, Z write, set). It is not needed: without a
   kill the hardware tests depth early on its own. In the 16:21:00 window (specialised), 1501B has 10 312 tiles past
   Zcull but only 0.001 M pixels shaded. B27A8C20 at 16:18:58 has 1482 tiles past Zcull and 0 pixels.

## 3. Hypotheses, ranked

### H8 (new): new shaders run their generic variants for minutes while uam works through the backlog — about 85 %

Evidence:
- 1501B, F5D8193B and 279FEC76 are new to the NRO in test 20 (section 0).
- The cache could not hold their variants. uam compiled 633 variants in the session.
- The bool-spec "on generic" counter stays in the thousands until 16:16:49.
- Per-pixel cost steps down 35-50 % at 16:16:53-16:17:14 (F5D8193B and 1501B).
- Instruction counts: generic 1143 (kill) against specialised 551 (no kill).
- The opaque base pass halves at equal pixel counts.
- The per-draw term also drops: 59 to 18 µs/draw for 1501B, 191 to 24 for F5D8193B. The vertex shaders were generic
  too.

What I could not pin down: whether 1501B spent the phase on `v1` (1143 instructions) or on the plume-generic variant
(610). The ~13 ns/px fit points to `v1` for most of it.

- **Confirms:** test 21 with the test-20 SD cache merged (F1). In the same area, 1501B should run at ≤ 10 ns/px from its
  first window, and the "on the generic pipeline" counter should stay near 0. Plus the profile tag I1.
- **Refutes:** 1501B still at 15-17 ns/px with I1 saying "specialised".

### H1: early Z off — true only during the generic phase, about 20 % as a cost factor of its own

- `v1` and the plume-generic variant kill (late Z). The specialised variant does not. 909 does not apply (section 2,
  item 4).
- Pixels per draw did not drop at the swap: 1501B 23.8 k px/draw at 16:16:53 against 28.8 k at 16:17:14. So late Z
  added little shading on top of the instruction count.
- **Confirms:** I2 (shaded pixels much higher than pixels passing depth, only on rows tagged generic).

### H9 (new): 2-3x the screen in shaded pixels even with early Z — open (50 / 50 between two causes)

- Even in the specialised phase, 1501B shades 1.0-1.7 M pixels a frame against a target of 0.518 M. All opaque rows
  together shade 4-12x the screen.
- The prepass does cover the base pass:
  - Frame 2976 has 260 prepass draws. Every 1501B, F9804410, F5D8193B and 279FEC76 draw has a prepass draw with the
    same index count (`cmp.py`).
  - Both passes use the same depth base, BBCAB1F0.
  - Zcull rejects 59 % of the sky draw 271D4F89, which comes right after the prepass, so the depth is populated.
- That leaves two causes:
  - (a) **Helper lanes from micro-triangles.**
    - The prepass alone sends 0.65-0.75 M triangles a frame into a 0.52 M-pixel target: frame 2976 has 2.18 M indices.
    - 1501B alone sends 330 k triangles in 122 draws.
    - If the counter counts 2x2 helper lanes, triangles of 1-4 pixels give 2-4x the pixels covered.
  - (b) **Several surfaces that genuinely pass GEQUAL at the same pixels** (coplanar layers).
- I found no duplicate draws: slots 7-8 are per-object lightmaps (32x32-256x128 BC1). 84 distinct (index count,
  texture set) out of 122 draws.
- **Settled by I2:** pixels passing depth (SamplesPassed) against pixels shaded.
  - Ratio ≈ 1 → (b), real overdraw.
  - Ratio 2-4 with the specialised variant → (a). The only levers are then geometry LOD (UE3 settings, which are
    encrypted) or fewer instructions per lane.

### H3: the translated shader is heavy — true for the steady state, about 90 %

- The specialised 1501B has 551 instructions; 280 of them are fetch conversions (all-plain variant: 271).
- Cost per lane-cycle is 50-70 % of the ALU peak: 9.4 ns/px × 460.8 MHz × 256 lanes = 1109 lane-cycles a pixel, for
  551 instructions. F5D8193B: 6.8 ns/px for 559 instructions.
- That is the same picture as test 14 (shader-cost-t14.md §0, 61 % of peak).
- The conversions are the per-channel PWL (clamp, 3 compares, 6 selects, ×261120, FMA, trunc rounding, ×1/1023:
  glsl_opt ps_1501B... lines 296-303) on 7 gamma fetches.
- I checked an exact max-of-4-FMA form of the PWL. The curve is convex and continuous at 64/96/192 of 255, so it is
  exact. It saves only the 3 offset selects a channel, because the trunc rounding still needs the segment slope. It is
  not worth doing: this updates shader-cost-t14 lever 6 downwards.

### H2: texture cost — about 10 %

- DXT stays BC (shader-cost-t14.md §4).
- "samplers made: 16384 without anisotropy" (the game asks for none).
- Mip range from the fetch constant (textures.cpp:825, :2900-2904).
- ns/px follows the instruction count across variants.
- Not excluded: missing or streamed-out mip levels on the 1024² layers, which the drawlog does not show (I4).

### H4: the profile misattributes — about 10 %

- Timed-frame totals match the all-frame GPU time and the fps: 16:15:08 profile 63.7 against 65.8 ms; 16:16:02 88.7
  against 77.6-90.3.
- Spans are per list (gpu_profile.cpp:228-233).
- One oddity: C77695D3 (one full-screen 960x540 draw) shows 2.362 M px at 16:18:58 against 0.518 M elsewhere. Some
  unlabelled work after it is counted under it. That does not touch the base-pass rows.

### H5: vertex cost — minor

- The fitted per-draw term (18 µs × 63 draws) is 1.1 ms of 1501B's 16.8 ms after the swap, and about 4 ms of 21.6 ms
  before it.
- The prepass (VS B2D63EF2) costs 1.3-4.3 ms a frame.

## 4. What to do

### F1. Ship the test-20 run-time variants (exact; tools only, no code) — main fix

1. Pull from the SD into `diagnostico\sd-cache-teste20`: `/switch/lp3-nx/deko3d_shaders.bin`, `deko3d_variants.txt`
   and `pipeline_list.bin` (lp3_switch.py get; MTP/FTP locks as usual).
   - Check that the cache now holds about 25 623 + 633 entries.
2. Run `tools\lp3_variant_cache.ps1 -From ..\diagnostico\sd-cache-teste20` through the fila.
   - It merges that cache: `--merge`, `--list`, `--variants`, `--runtime-log`, `--generic`.
3. Ship `out\deko3d_shaders\deko3d_shaders.bin` with test 21.
4. Keep the glsl_opt files byte-identical between the merge and the NRO build. A variant's key is the FNV-1a of the GLSL
   text plus its defines (plume_deko3d.cpp:2829). Any change to glsl_opt makes every cached variant of that shader
   miss.

- **Expected (E):** in the 16:15-16:17 area, opaque base pass ~54 → ~27 ms. The frame goes from ~88 to ~55-62 ms, as
  measured in the same area after the swap (16:17:24: 62.4 ms; 16:17:44: 52.7 ms).
- **Risk:** none. The pixels are the same.
- Repeat this after every test. Each new area with newly added shaders pays the generic phase once.

### F2. Shorter generic phase for areas not visited yet (code, optional, small)

- **(a) Name every draw-requested compile with its queue latency.** The current log names only the first 64
  (plume_deko3d.cpp:2236-2240). Log the time queued → done, so a hot shader's wait is visible.
- **(b) Give the plume-generic fallback early Z when the pipeline's alpha function is "always".**
  - Keep 903=8 in `genericDrops` (plume_deko3d.cpp:2665-2667) when its value is 8.
  - Add a "903=8" variant per PS to `tools/deko3d_variant_cache.py --generic`.
  - Gain: late Z goes away during the phase, but only -5 % of the instructions (1084 against 1143). Do it only if I2
    shows late-Z waste (H1).
- **(c) Not low-risk:** a second uam thread (core 3), or ordering the async queue by draw count. uam re-entrancy is
  unverified.

### F3. Steady state (not exact, A/B)

- **Host sRGB views for gamma-only fetches** (shader-cost-t14 lever 7). Measured upper bound here: 1501B 551 → 271
  instructions, F5D8193B 559 → 279.
  - E: about -40 % of these shaders' time, -5…-8 ms in the 16:18:58 scene (1501B 16.8 ms).
  - Mid-tones are darker than the Xenos PWL, so it needs a screenshot A/B.
- **Docked run:** 768 MHz against 460.8. About -40 % of all GPU time. Test 20 was handheld.

## 5. Test-21 instrumentation (diagnostic; default off or log-only)

### I1. Variant state in the GPU profile label

- Where: `ShaderProfileLabel` (render/draw.cpp:2492-2535).
- What:
  - Add a state to the key `k` and to the name: " [generic pipeline]" when the draw's lookup was provisional (bool-spec
    pending: `c.provisional = LastPipelineProvisionalLocked()`, draw.cpp:12340); " [generic variant]" when the plume
    pipeline is provisional (`Deko3DGraphicsPipeline::provisional`, plume_deko3d.h:382).
  - Recompute `f.profile_label` when that state changes (draw.cpp:12483-12488 recomputes only on target or key
    changes).
- Expected: rows such as "PS 1501B17EC096503C [generic pipeline]" during the first minutes of a new area, then only the
  plain row.

### I2. Pixels passing depth beside pixels shaded

- Where: gpu_profile.cpp `Write()` (:84-96) and `Collect()` (:236-258).
- What:
  - A third query pool and `ReportCounter(..., 2)`, which is DkCounter_SamplesPassed. The id is already used and
    proven on the console by render/occlusion.cpp:75 and :212 in test 19.
  - Print "[x M pixels shaded; y M passed depth; zcull ...]".
- How to read it:
  - shaded ≫ passed, only on generic rows → late-Z waste (H1).
  - shaded / passed ≈ 2-4 on specialised rows → helper lanes from micro-triangles (H9a).
  - ≈ 1 → real overdraw (H9b).

### I3. A swap line for the hot shaders

- When a provisional pipeline's PS variant swaps in, log PS hash, seconds on generic and the variant's queue wait. Cap
  at 64 lines.

### I4. Mip levels in the drawlog texture line

- In the drawlog "tex slot" line (draw.cpp:10369), add `MinMipLevel`/`MaxMipLevel`/`MipFilter` from the fetch and the
  host texture's mip_levels. This tests H2's remaining gap.

### Toml for test 21

- Keep `renut_gpu_profile = 10.0` and `renut_gpu_profile_counters = true`.
- Play the same route as 16:14-16:19. Compare against the tables in section 1:
  - 1501B ns/px per window;
  - opaque ms at equal M px;
  - "on the generic pipeline" counts.
- If the run is docked, note it. The 720/720 keys then apply and every number scales by about 0.6.
