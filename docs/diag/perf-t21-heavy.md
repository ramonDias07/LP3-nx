# LP3 test 21: what is left of the fps drops in heavy combat (read-only investigation, 2026-11-27)

Nothing was built, edited or committed. Code lines refer to the working tree at bb5f9e6d/37bce914 (the test-21 build is
c64403de46+changes). `render/` = app/src/renut_engine/gpu/render.

- L = `trabalho\diagnostico\logs-teste21`. The five rotated logs (lp3_001.4 ... lp3_001) cover the whole session,
  00:19:39-00:29:10. The run was handheld, GPU 460.8 MHz (rex_stderr.log `[apm] SET ... GPU 460.8 MHz`), 3D at 960x540.
- Scripts and outputs: `trabalho\diagnostico\perf-t21\` (README.txt). The pass classification is `cls.py`. It uses the
  drawlog attributes of each pixel shader (`psattr.py`: VS, primitive, blend, depth control, index count, textures).
- Labels: **M** = measured, **E** = estimate from measured numbers, **G** = guess.
- "Screens" = multiples of 960x540 = 0.518 M pixels.
- The outdoor white-out is covered by whiteout-t21.md (DOF chain, `banjoTrim`). It is not repeated here. Section 4.7
  notes the one place where it touches performance.

## 0. Answer

Test 21 really is better.

| | test 20 | test 21 |
|---|---|---|
| Gameplay windows (GPU > 20 ms) | 42 | 38 |
| Mean fps | 17.3 | **24.8** |
| Windows below 22 fps | 33 | **11** |
| Mean GPU per frame | 52.5 ms | **37.5 ms** |
| Opaque base pass, mean | 22.7 ms | **7.5 ms** (the merged variant cache, perf-t20-basepass F1) |

**Every remaining slow window is GPU-bound.**
- The GPU is busy 96-100 % of the wall time: GPU ms × frames ≈ 10 s.
- The game thread still waits on Swap's frames-ahead limit (140-640 ms per 10 s).
- The render thread is busy 9-16 ms a frame. The main guest thread uses at most 83 % of a core.
- The occlusion waits (1.1-3.6 s per 10 s) overlap a saturated GPU, so they do not cost fps here.

The 11 slow windows fall into four groups. Excess is measured against a calm baseline of 31.6 ms (eight 28-30 fps
windows):

| Group | Windows (fps) | Captures | GPU | Excess over baseline (M) |
|---|---|---|---|---|
| S1 | 00:21:24-00:21:54 (20.4-21.8) | 185 | 44-49 ms | **lens flares +9.6 ms**, dynamic lights +4.4, shadowed lights +4.6 |
| S2 | 00:23:44-00:24:04 (18.6-20.9) | 189, 190, 191 | 46-54 ms | **flares +7.1**, lights +5.0, shadowed lights +3.0, base +1.9 |
| S3 | 00:24:35 (18.1) | 192 just before | 50-53 ms | **lights +7.0**, **flares +6.4**, shadowed lights +2.6, particles +1.2 |
| S4 | 00:27:05-00:27:25 (18.2-22.0), new area after a load | 195-198 | 43-55 ms | **lights +11.5** (8-15 ms of the GPU time is tagged generic variant), **shadowed lights +10.7** (9 shadowed lights a frame) |
| - | 00:25:05 (21.6), the enemy-death burst | 193 | 42 ms | particles 2.8-4.1 ms, 7-10 % of the GPU. Nothing dominates |

Ranked causes:

1. **Lens flares (VS 073F81F1).**
   - PS **2798DBD4** is one element: 14 draws a frame, each a 4-vertex quad covering 290-440 k pixels (0.55-0.85 of the
     screen). Together that is 4.6-5.9 M pixels a frame (9-11 screens) at 1.65 ns/px = **8-10 ms**.
   - These are additive, depth-off quads. The pixel shader samples one of its textures at screen-space coordinates,
     so the element is a screen-sized "veil/lens-dirt" layer. The large size is by design (G, from the shader code).
   - The same draw sequence of 47 flare draws appears in captures 185, 186, 188, 190 and 191: 7 sources, each with
     2 × 2798DBD4.
   - Test 20 had the same cost (11.5 ms at 16:18:58), so the robot-glow fix did not touch it.
2. **Dynamic light passes** (UE3 redraws each lit mesh once per light, ONE+ONE additive).
   - Normally 5.5-9.3 ms, and 13.8 ms in S4.
   - They are **not full-screen**: 2-56 k pixels per draw, 0.4-0.9 M pixels a frame in S1-S3. The game's scissor is
     applied (render/draw.cpp:3241-3283).
   - The cost is mostly geometry. The fit over 340 rows gives **5.8 µs per 1000 indices + 3.5 ns per pixel**, so
     about 60 % is vertex work.
   - In the fights, PS 64811575 goes from 35-37 to 63-81 draws a frame, and B7D06B69 (27 220 indices a draw) appears.
   - In S4, the light shaders of the new area ran on generic variants. 440A4F29 and 333AE40D shaded 1.7-6x the pixels
     that passed depth (late Z).
3. **Shadowed lights**: shadow depth + stencil marks + projection + UE3's scene save/restore.
   - 10 ms in S1 and **16 ms in S4**.
   - The save/restore part alone is 0.86 ms per shadowed light: a 7e3-encoding resolve of the scene (0.65 ms, about
     0.94 M pixels) plus the restore draw BC4654D7 (0.21 ms).
   - On the host this pair is redundant, because `lp3_renut_clear_spares_7e3_alias` keeps the 7e3 scene intact.
4. **Generic variants in the area first entered at 00:26:55.** 15.0 / 8.1 / 2.2 ms of rows tagged generic in the
   first three profile windows. uam compiled 89 new variants there (57 → 146).
5. **Particles / enemy-death effects: not the cause.**
   - 2.2-4.1 ms in the slow windows; at most 7.1 ms, in a window that held 30 fps (00:25:30, smoke cards).
   - At the death burst (capture 193, frame 7330): 155 effect draws, about 840 sprites, 37 glowing chunks A28594F1,
     28 chunks 0980BAF1 and 15 spark batches 79290739. They cost about 3 ms.
   - Pixels shaded equal samples passed, so there is no late-Z waste. The overdraw is real but cheap (1.74 ns/px).

**The user's hypothesis, verdict:**
- Particles: refuted as the main cost (about 10 % at a burst).
- Their lights: partly right. The fights add +4…+7 ms of per-light mesh redraws.
- The largest single item in S1-S3 is the lens-flare veil, at 6-10 ms.

Best fixes, ranked by gain over risk (section 4):

| Fix | What | Expected gain | Risk |
|---|---|---|---|
| F1 | Merge the test-21 run-time variants into the shipped DKSH cache | −5…−8 ms in the first 20-30 s of each newly entered area (S4) | No risk, same pixels |
| F2 | Lens flares: measure with a PS skip A/B, then draw the depth-off additive flare run into a half-resolution buffer and add it back | −6…−8 ms in S1-S3 | Medium |
| F3 | Skip UE3's scene save + restore around each shadowed light | −2.6 ms (3 lights) to −6.5 ms (S4) | Medium. Needs one counter first (I3) |
| F4 | Host sRGB views for gamma fetches (perf-t20 F3) | Flares and base pass −2…−4 ms | Low-medium, needs a picture A/B |
| F5 | Handheld dynamic resolution 432-540 | Toml only, not pixel-identical; about −20 % GPU in the slow windows | The user's call |

Light passes (cause 2) and particles have no cheap exact lever. Their costs are game-side load.

## 1. Timeline of test 21 and comparison with test 20

### 1.1 Per 10 s (M)

How to read the table:
- Pacing, GPU and render-thread (RT) numbers come from the renderer's 10 s lines (`win.py`).
- "Occl. wait" is the `[LP3 occlusion] ... waited N ms` total.
- The pass columns come from the GPU profile block 2-7 s after the pacing line (`cls.py`), in ms per frame.
- Rows in **bold** are below 22 fps.
- Captures were mapped to windows by their `[LP3 captura] request` times. Their drawlog bursts are frames 2695 (185),
  3190 (186), 4503 (187), 4818 (188), 5387 (189), 5417 (190), 5880 (191), 6372 (192), 7330 (193), 7412 (194),
  10160-13477 (195-205).

| pacing window (end) | fps | 1 % low | GPU ms | RT ms | occl. wait ms/10 s | captures | profile at | base | prepass | lights | shadowed lights (depth+proj+save) | flares | particles | post+resolves | generic-tagged |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 00:21:24 | **21.8** | 7.1 | 43.1 | 10.0 | 2762 |  | 00:21:26 | 7.0 | 2.1 | 5.8 | 9.2 | 8.4 | 0.0 | 5.9 | 2.0 |
| 00:21:34 | **20.4** | 13.6 | 48.7 | 9.4 | 2614 |  | 00:21:36 | 8.0 | 2.5 | 6.6 | 10.1 | 11.3 | 0.1 | 5.9 | 0.2 |
| 00:21:44 | **20.6** | 11.5 | 48.3 | 9.0 | 2390 |  | 00:21:46 | 8.0 | 2.5 | 6.7 | 10.0 | 11.3 | 0.1 | 6.0 | 0.0 |
| 00:21:54 | **21.7** | 7.4 | 44.9 | 9.8 | 2540 | 185 | 00:21:56 | 7.4 | 2.2 | 5.5 | 9.6 | 7.4 | 0.0 | 6.0 | 0.0 |
| 00:22:04 | 28.4 | 18.5 | 31.0 | 7.1 | 789 |  | 00:22:06 | 6.2 | 1.9 | 3.7 | 8.9 | 3.4 | 0.0 | 7.0 | 0.0 |
| 00:22:14 | 22.3 | 7.5 | 42.7 | 11.5 | 2310 | 186 | 00:22:16 | 7.1 | 2.0 | 3.4 | 10.2 | 4.0 | 1.2 | 6.9 | 0.3 |
| 00:22:24 | 24.7 | 16.3 | 34.8 | 11.6 | 1254 |  | 00:22:26 | 7.5 | 1.8 | 2.5 | 9.9 | 0.0 | 1.4 | 8.8 | 0.0 |
| 00:22:34 | 25.7 | 12.4 | 35.7 | 12.9 | 1542 |  | 00:22:37 | 7.0 | 2.1 | 3.9 | 7.2 | 0.3 | 0.7 | 8.2 | 0.0 |
| 00:22:44 | 25.4 | 16.3 | 33.6 | 11.4 | 1165 |  | 00:22:47 | 8.9 | 2.2 | 2.0 | 7.1 | 1.2 | 2.4 | 9.4 | 0.0 |
| 00:22:54 | 24.6 | 13.5 | 37.7 | 11.3 | 1310 |  | 00:22:57 | 8.3 | 2.1 | 1.8 | 6.0 | 0.0 | 1.9 | 9.0 | 0.0 |
| 00:23:04 | 23.5 | 8.3 | 40.8 | 14.0 | 2042 | 187 | 00:23:07 | 8.7 | 2.7 | 5.8 | 7.6 | 1.0 | 1.1 | 8.6 | 0.0 |
| 00:23:14 | 25.5 | 9.4 | 37.2 | 12.3 | 1622 | 188 | 00:23:18 | 8.4 | 2.4 | 5.6 | 7.1 | 2.2 | 0.5 | 8.4 | 0.0 |
| 00:23:24 | 27.3 | 9.1 | 33.2 | 10.2 | 1388 |  | 00:23:28 | 6.4 | 1.8 | 4.9 | 7.9 | 0.2 | 0.8 | 7.1 | 0.0 |
| 00:23:34 | 25.4 | 16.8 | 38.4 | 11.1 | 2192 |  | 00:23:38 | 8.7 | 2.5 | 5.4 | 9.5 | 2.0 | 0.9 | 7.7 | 0.0 |
| 00:23:44 | **19.5** | 6.3 | 48.2 | 16.3 | 2957 | 189,190 | 00:23:48 | 10.5 | 3.2 | 6.0 | 8.2 | 3.8 | 2.7 | 8.9 | 0.0 |
| 00:23:54 | **18.6** | 12.5 | 53.6 | 13.7 | 3030 |  | 00:23:58 | 9.1 | 3.2 | 7.3 | 8.5 | 8.8 | 2.2 | 8.2 | 0.0 |
| 00:24:04 | **20.9** | 8.0 | 45.7 | 12.3 | 2498 | 191 | 00:24:08 | 6.0 | 2.2 | 5.7 | 8.0 | 3.5 | 0.4 | 6.8 | 0.0 |
| 00:24:14 | 29.4 | 24.2 | 32.1 | 8.6 | 1374 |  | 00:24:19 | 5.7 | 2.1 | 5.3 | 7.2 | 0.7 | 2.6 | 5.4 | 0.0 |
| 00:24:25 | 24.4 | 9.6 | 38.7 | 11.2 | 2315 | 192 | 00:24:29 | 7.3 | 2.6 | 8.5 | 7.7 | 6.2 | 2.3 | 6.4 | 0.0 |
| 00:24:35 | **18.1** | 6.1 | 53.2 | 11.5 | 2271 |  | 00:24:39 | 7.6 | 2.9 | 9.3 | 8.1 | 8.2 | 3.6 | 6.7 | 0.0 |
| 00:24:45 | 24.5 | 12.7 | 40.4 | 11.3 | 2491 |  | 00:24:49 | 9.1 | 2.4 | 4.4 | 7.8 | 0.0 | 0.5 | 9.0 | 0.0 |
| 00:24:55 | 24.6 | 15.0 | 40.1 | 12.7 | 1685 |  | 00:24:59 | 9.5 | 2.4 | 3.4 | 9.1 | 0.0 | 4.1 | 8.8 | 0.0 |
| 00:25:05 | **21.6** | 10.6 | 41.9 | 15.9 | 1393 | 193 | 00:25:10 | 6.2 | 1.6 | 3.9 | 8.2 | 0.4 | 2.8 | 7.5 | 0.0 |
| 00:25:15 | 28.6 | 14.7 | 31.0 | 9.0 | 735 | 194 | 00:25:20 | 3.9 | 1.4 | 4.2 | 6.5 | 2.7 | 0.3 | 6.5 | 0.0 |
| 00:25:25 | 30.0 | 28.0 | 26.6 | 6.0 | 0 |  | 00:25:30 | 4.6 | 1.5 | 2.8 | 5.2 | 0.4 | 7.1 | 5.5 | 0.0 |
| 00:25:35 | 29.2 | 8.2 | 26.0 | 5.3 | 250 |  | 00:25:41 | 4.2 | 1.0 | 1.6 | 4.4 | 0.2 | 0.4 | 4.0 | 0.0 |
| 00:27:05 | **18.2** | 6.3 | 54.7 | 7.3 | 1118 | 195 | 00:27:02 / 00:27:12 | 4.8 / 5.0 | 0.6 / 1.8 | 13.6 / 13.8 | 12.1 / 16.2 | 0.0 / 0.7 | 1.8 / 2.2 | 8.0 / 8.9 | 15.0 / 8.1 |
| 00:27:15 | **19.8** | 6.0 | 48.4 | 14.6 | 2875 | 196,197 | 00:27:23 | 5.1 | 1.9 | 8.6 | 13.2 | 0.9 | 1.1 | 7.6 | 2.1 |
| 00:27:25 | 22.0 | 8.7 | 44.2 | 12.2 | 3599 | 198 | 00:27:33 | 5.9 | 1.9 | 7.0 | 11.7 | 0.6 | 1.7 | 7.6 | 0.0 |
| 00:27:35 | 25.7 | 9.0 | 36.8 | 12.4 | 2328 | 199,200 | 00:27:43 | 10.4 | 3.1 | 0.9 | 3.5 | 1.9 | 2.8 | 6.8 | 0.0 |
| 00:27:45 | 28.5 | 9.2 | 31.9 | 12.2 | 2018 | 201 | 00:27:43 | 10.4 | 3.1 | 0.9 | 3.5 | 1.9 | 2.8 | 6.8 | 0.0 |
| 00:27:55 | 26.9 | 21.1 | 36.9 | 11.8 | 3308 |  | 00:27:53 | 9.8 | 2.8 | 0.9 | 2.9 | 2.6 | 3.6 | 8.5 | 0.0 |
| 00:28:05 | 28.4 | 14.3 | 34.4 | 11.5 | 2859 | 202 | 00:28:03 | 10.6 | 2.8 | 0.5 | 3.4 | 1.9 | 3.2 | 9.5 | 0.0 |
| 00:28:15 | 29.6 | 11.2 | 28.2 | 8.5 | 284 |  | 00:28:13 | 8.3 | 1.8 | 0.5 | 3.2 | 0.6 | 1.8 | 9.4 | 0.0 |
| 00:28:25 | 27.9 | 12.4 | 31.8 | 8.0 | 980 | 203 | 00:28:23 | 9.8 | 1.9 | 0.7 | 2.5 | 0.1 | 5.1 | 8.0 | 0.0 |
| 00:28:35 | 29.8 | 23.8 | 31.1 | 4.8 | 530 |  | 00:28:33 | 8.5 | 1.0 | 0.5 | 6.2 | 2.6 | 1.0 | 6.1 | 0.0 |
| 00:28:45 | 29.4 | 19.4 | 25.7 | 5.6 | 795 |  | 00:28:43 | 8.1 | 1.2 | 0.1 | 4.2 | 1.4 | 0.7 | 8.1 | 0.0 |
| 00:28:55 | 29.7 | 18.7 | 28.0 | 6.7 | 202 |  | 00:28:54 | 9.1 | 1.7 | 0.5 | 2.8 | 0.6 | 2.8 | 7.4 | 0.0 |

Left out of the table:
- Loading and cutscene transitions: 00:25:45 (6.3 fps; render thread 72.8 ms; memexport VS 0FF548D3 5.6 ms) and
  00:26:25 (15.5 fps).
- Menu and video windows.

The 00:25:45 transition is the same memexport cost at scene changes as stalls-t20 #4. It is not part of combat.

Captures 204 and 205 (00:29:02-06) are in a 29.5 fps window.

### 1.2 Test 20 against test 21, gameplay windows only (M, same classifier)

| per frame, mean (max) | test 20 | test 21 |
|---|---|---|
| GPU total | 52.5 (88.7) | 37.5 (53.1) |
| base pass (opaque) | **22.7 (54.5)** | **7.5 (10.6)** |
| depth prepass | 2.1 (3.3) | 2.1 (3.2) |
| dynamic light passes | 4.3 (7.6) | 4.4 (13.8) |
| shadow depth / projection / save-restore | 1.7 / 2.5 / 3.0 | 1.7 / 2.7 / 3.0 |
| lens flares | **2.6 (11.5)** | **2.6 (11.4)** |
| particles + translucent fx | 1.4 (5.4) | 1.8 (7.1) |
| post + other resolves | 7.5 | 7.4 |
| fps, mean / minimum | 17.3 / 3.2 | 24.8 / 18.1 |
| windows below 22 fps | 33 of 42 | 11 of 38 |
| occlusion wait, mean per 10 s | 4849 ms (wait_us 50000) | 1785 ms (wait_us 4000, stale on) |
| render thread, mean | 18.6 ms | 10.5 ms |

The whole test-20 → test-21 gain is the base pass (F1 of perf-t20) plus the SD-I/O stall fixes. Flares, lights and
shadowed lights cost what they cost before. They are now what is left on top.

## 2. Ranking inside the slow windows (M)

### 2.1 Excess over a calm baseline

Baseline = mean of 8 profile windows at 28-30 fps in the same areas (00:22:06, 00:24:19, 00:25:20, 00:25:30, 00:27:43,
00:28:03, 00:28:13, 00:28:33). Baseline total: 31.6 ms.

Baseline per pass: base 7.3, prepass 1.9, lights 2.3, shadowed 5.5, flares 1.8, particles 2.4, post+resolves 7.0,
other 2.0.

| window | total | base | prepass | lights | shadowed lights | flares | particles | post+res |
|---|---|---|---|---|---|---|---|---|
| S1 00:21:36 | 48.7 (+17.1) | +0.7 | +0.6 | +4.3 | +4.6 | **+9.6** | −2.3 | −1.1 |
| S2 00:23:48 | 49.6 (+18.0) | +3.3 | +1.3 | +3.8 | +2.7 | +2.1 | +0.7 | +1.9 |
| S2 00:23:58 | 52.4 (+20.8) | +1.9 | +1.2 | +5.0 | +3.0 | **+7.1** | −0.1 | +1.2 |
| S3 00:24:29 | 45.1 (+13.5) | +0.1 | +0.7 | **+6.2** | +2.2 | +4.5 | −0.1 | −0.6 |
| S3 00:24:39 | 50.2 (+18.6) | +0.3 | +0.9 | **+7.0** | +2.6 | **+6.4** | +1.2 | −0.3 |
| S4 00:27:02 | 43.6 (+12.0) | −2.5 | −1.4 | **+11.3** | +6.6 | −1.8 | −0.4 | +1.0 |
| S4 00:27:12 | 53.1 (+21.4) | −2.3 | −0.2 | **+11.5** | **+10.7** | −1.0 | +0.2 | +1.9 |

### 2.2 By shader, slow windows (`detail.py`)

**Lens flares** (VS 073F81F192F18BFA, prim 6 = 4-vertex strip, blend 01000101 = ONE+ONE, depth control 00700770 =
Z test off, target the 7e3 scene).

| window | 2798DBD4 ms | draws/f | M px/f | k px/draw | ns/px | E5C7F46D ms (draws, k px/draw) |
|---|---|---|---|---|---|---|
| 00:21:36 | **9.78** | 14.0 | 5.94 | 424 | 1.65 | 1.57 (29.0, 55) |
| 00:23:58 | **8.31** | 14.4 | 5.06 | 351 | 1.64 | 0.52 (22.8, 17) |
| 00:24:39 | **7.62** | 15.8 | 4.56 | 288 | 1.67 | 0.58 (23.8, 33) |
| test 20, 16:18:58 | 9.73 | 14.0 | 5.89 | 420 | 1.65 | 1.76 (29.0, 46) |

- Outdoors (00:27:43-00:28:33) the sun flare A582464A takes 0.6-2.6 ms: 200-500 k px per draw at 2.9 ns/px.
- Burst frames 2695, 3190, 4818, 5417 and 5880 each hold the same 47 flare draws:
  - 14 × 2798DBD4, 29 × E5C7F46D, 4 × CC1F6CE6.
  - Ordered per source as E5C7, E5C7, CC1F, 2798, 2798, so 7 sources carry the 2798 element twice
    (f2696, draws 681-718).
  - The pictures show the rig with its lamps (185), or the rig at a distance (191). In 191 and 188 no strong glow is
    visible, so most of those 5 M pixels a frame add little.
- What the 2798DBD4 shader does (`deko3d_shaders/early_alpha_hlsl/ps_2798dbd4b60cf4ee.hlsl`, shaderMain):
  - It fetches slot 1 at the sprite UV (a mask).
  - It fetches slot 0 at `pos.xy/pos.w * c1.xy + c1.wz` (c1 = 0.5, −0.5, 0.5007, 0.5004), which is a screen-space UV
    times r1.x. So it is a screen-textured veil, revealed by the mask.
  - Both fetches are gamma (deko3d_variants.txt: `950=32775 951=32775`), so the translator's PWL de-gamma runs twice
    per pixel.
  - 1.65 ns/px is 6x the ROP or texture limit for one 64-bit additive pixel with 2 fetches at 460.8 MHz (E). The
    per-pixel ALU, the de-gamma included, is the limit.
- The size is the same with real occlusion answers (test 20, `occlusion_stale` off: 360-420 k px per draw) and with
  stale ones (test 21). So stale counts do not inflate the flares (M). Whether UE3 scales this element by the
  source's occlusion coverage is not settled (I1).

**Dynamic light passes** (prim 4, blend 01000101, depth control 00700762 = Z GEQUAL with no Z write, same index counts as
the base-pass meshes).

| window | ms | draws/f | M px/f | k px/draw | top shaders |
|---|---|---|---|---|---|
| 00:21:36 | 6.64 | 77 | 0.86 | 11 | 08AC48B3 1.54 ms (6 draws × 37 570 indices, 7 k px/draw, **36 ns/px**); 64811575 0.86 (37 draws) |
| 00:23:58 | 7.28 | 109 | 0.60 | 5.5 | 64811575 2.59 (**80.7 draws**); 08AC48B3 1.07 (5.2 draws, 1.7 k px/draw); B7D06B69 0.98 |
| 00:24:39 | 9.33 | 98 | 0.85 | 8.7 | 64811575 3.21 (65 draws); B7D06B69 2.71 (6 draws × 27 220 indices) |
| 00:27:12 | 13.81 | 58 | 2.21 | 38 | 440A4F29 3.01 **GEN** (0.516 M shaded vs 0.301 M passed); 3411E854 1.74 GEN; 333AE40D 1.26 GEN (0.302 vs 0.050) |

- Fit over all non-generic light rows: **5.8 µs per 1000 indices + 3.5 ns/px** (mean residual 0.10 ms).
  - 00:24:39: 98 draws × about 9000 indices ≈ 0.88 M indices ≈ 5 ms of vertex work, plus 0.85 M px ≈ 3 ms.
  - 08AC48B3 is pure geometry: a 37 570-index mesh redrawn once per light for 1-7 k pixels each.
- None of these draws is full-screen. Lights touch 0.8-1.7 screens a frame outside S4.

**Shadowed lights**, per shadowed light, in the order UE3 issues them (lights-t20 §1):
1. Save the scene: a resolve of BBCAB370 through the 0x36 view, with the 7e3 encode. About 0.94 M px and
   **0.60-0.73 ms**.
2. Clear the 8888 attenuation view to white.
3. Shadow depth 800x688 (host 600x516).
4. Two stencil marks (VS B13BF7B0, no PS): together about 0.23 M samples per light.
5. The projection 77858132, about 0.23 M px at 1.8 ns/px.
6. Resolve the attenuation.
7. Restore BC4654D7, a full-screen draw of 0.518 M px, **0.21 ms**.

Per-frame counts (frames.txt):

| capture | 0x36 resolves | restores | shadowed lights |
|---|---|---|---|
| 185, 191 | 4 | 3 | 3 |
| 195 | 9 | 7 | 7 |
| 196 | 11 | 9 | 9 |

The last 0x36 resolve of each frame is the one the post chain reads (8737CA74, 4D44F6C8 slot 0 = 44823E40).

| window | save/restore ms | shadow depth | projection + stencil | total |
|---|---|---|---|---|
| 00:21:36 | 3.4 | 2.4 | 4.4 | 10.2 |
| 00:27:12 | 7.7 | 2.1 | 6.4 | 16.2 |

**Particles** (prim 13 = quad lists into the scene; slot 0 = scene depth, so soft particles):

| window | ms | draws/f | M px/f | main shaders |
|---|---|---|---|---|
| 00:23:48 | 3.05 | 47 | 1.55 | 71C25927 2.29 (9 draws, 130 k px/draw) |
| 00:24:39 | 3.58 | 6 | 2.08 | AF88319C 1.57 (smoke card, 841 k px/draw); 3F2F1DEA 1.44 |
| 00:24:59 | 4.39 | 70 | 2.26 | 71C25927 1.84; 0F379F0A 0.85 |
| 00:25:10 (burst) | 3.65 | 94 | 1.65 | 71C25927 0.84; 04D0DFE4 0.62; 0980BAF1 0.46 (26 draws); A28594F1 0.43 (35 draws) |

- Fit: 1.74 ns/px + 17.6 µs per 1000 indices; the per-draw term is negligible.
- On every particle row, pixels shaded = samples passed: depth works, there is no late-Z waste.

### 2.3 CPU, occlusion, stalls, I/O (M)

- **Render thread** 9-16 ms a frame in combat (test 20: 18.6 ms mean). The record worker plays the lists; drains cost
  75-79 ms per 10 s.
- **CPU sampling** (rex_profile.log): CPU total 120-300 % of 400 %. "Main XThread" uses 10-83 % of a core in
  gameplay. Stack sampling was off, so there are no hot functions. Nothing is CPU-bound.
- **Occlusion** (`stale` on, `wait_us` 4000, budget 400):
  - In S1, S2 and S4 almost no query is answered real: "0 answered real ... 10139 after the wait ran out" at 00:21:34.
    The GPU is 2-3 frames behind, so no count is ready within 4 ms.
  - The token bucket caps the waits at 40 % of wall time: 2.3-3.6 s per 10 s.
  - Because the GPU is saturated in those windows, this costs latency, not fps.
- **No `[LP3 stall]` lines.** Captures took 0.3-1.0 s to write; capture 194 took 9 s. There is no FS-session stall:
  the test-20 I/O fixes held.
- **DKSH cache I/O:** at most 108 ms of file lock, off the render path.

## 3. The user's hypothesis, tested

1. **"Enemy-death sparks/explosion particles cause the drop."** Refuted as the main cause (M).
   - The burst capture 193 (00:25:03; the picture shows the orange goo burst on the ground) sits in a 21.6-24.6 fps
     window.
   - Every effect draw of the burst together (A28594F1 glowing chunks, 0980BAF1 chunks, 79290739 additive sparks,
     71C25927 / 0F379F0A sprites) costs 2.8-4.4 ms of 42-43 ms.
   - The worst particle window, 7.1 ms (smoke cards AF88319C / 1FEDA708), ran at 30 fps.
2. **"Their dynamic lights cause it."** Partly true (M).
   - The fights in S2 and S3 add +3.8…+7.0 ms of light passes over the calm baseline: more meshes redrawn per light
     (64811575 at 63-81 draws a frame against 35-37) and a heavy mesh, B7D06B69.
   - That cost is mostly vertex work, not pixels.
   - Frame 7330, at the burst itself, has *fewer* light draws (65) than the other captures (73-134).
3. **"Other lights may still cost too much."** True, and these are the two largest items:
   - the **lens-flare veil** of the rig's lamps: 6-10 ms whenever its 7 sources are in view, even when barely visible;
   - **shadowed lights**: 10-16 ms, of which 0.86 ms per light is avoidable host overhead.
4. **Are additive light passes drawn over far more pixels than expected?** No.
   - 2-56 k px per draw, 0.4-0.9 M px a frame. The game's window scissor reaches the host (draw.cpp:3241-3283).
   - Pixels shaded equal samples passed, except on generic variants in S4: 440A4F29 1.7x, 333AE40D 6x, E87E3CC0 2.2x
     (late Z from the kill in the generic variant).
   - The only full-screen additive draws are the flare quads (2798DBD4, 290-440 k px each). Their size is the
     element's own (screen-space texture), not a missing scissor.
5. **Is particle overdraw at full resolution the cost?** Not in these logs. Particles reach 1.2-4 M px a frame
   (2.4-7.7 screens) at 1.74 ns/px, which is 2-7 ms. The flare veil alone is 4.6-5.9 M px.

## 4. Fixes, ranked by gain over risk

### F1. Ship the test-21 run-time variants (tools only, exact) — S4

- Same procedure as perf-t20-basepass F1:
  1. Pull `/switch/lp3-nx/deko3d_shaders.bin`, `deko3d_variants.txt` and `pipeline_list.bin` into
     `diagnostico\sd-cache-teste21` (MTP/FTP locks).
  2. Run `tools\lp3_variant_cache.ps1 -From ..\diagnostico\sd-cache-teste21` through the fila.
  3. Ship the merged `out\deko3d_shaders\deko3d_shaders.bin`.
- This session added 146 variants (89 of them at 00:26:55-00:27:25).
- **Expected (E):** in 00:27:02-00:27:23, the generic-tagged 15.0 / 8.1 / 2.2 ms drop to roughly half. Late Z also
  goes (440A4F29 shades 0.30 M instead of 0.52 M). That is **−5…−8 ms in the first 20 s of that area**, so 18 → about
  21-22 fps there.
- Risk: none.
- **Interaction with the white-out fix:** whiteout-t21.md "Fix A" retranslates every shader. That changes every
  glsl_opt text, and with it every variant key (plume_deko3d.cpp:2829, FNV-1a of the GLSL). Every area would then go
  back to a generic phase like test 20's (base pass 2x). Prefer its Fix B (draw.cpp + resolve_copy_ps only), or
  rebuild the merged cache from the new GLSL before shipping Fix A.

### F2. Lens flares (VS 073F81F1): measure, then draw them at half resolution — S1, S2, S3

- **F2a: A/B first (diagnostic, small).** Add a string cvar `lp3_renut_diag_skip_ps` (comma-separated PS hashes,
  default empty).
  - Matching draws are dropped where `sasrt_gpu_skip_inert_draws` drops inert draws (render/draw.cpp:13551, before the
    fast path), and counted in the 10 s line.
  - Test with `2798DBD4B60CF4EE`. Expected: −7.6…−9.8 ms in S1-S3. The screenshots then show whether the veil matters
    visually.
  - If the user cannot see the difference, shipping that skip list in the defaults is the cheapest real fix. It is
    not pixel-identical.
- **F2b: half-resolution flare run (close to exact).** A sequence of consecutive draws with VS 073F81F1, blend
  01000101 and depth control xx770 (no depth test) goes into a host RGBA16F target of half the scene's size (480x270),
  cleared to 0 at the first draw of the run. At the first draw that does not belong to the run, that target is added
  bilinearly to the 7e3 scene in one full-screen ONE+ONE draw.
  - Why this is valid: additive blending commutes, and these draws neither test nor write depth. The only difference
    is the filtering of soft sprites.
  - Where:
    - target selection in `BindTargets` and the fast path's target check (render/draw.cpp, around 2612 and the
      `FastDrawLocked` target branch);
    - the composite with the other host-side full-screen copies (the `DrawResolveCopy` family, draw.cpp:16408);
    - a key such as `lp3_renut_flare_half`.
  - **Expected (E):** 7.5 M px → 1.9 M px at about 1.6 ns/px ≈ 3.0 ms, plus the composite at about 0.3 ms. That is
    **−8 ms in S1, −6.5 in S2, −5.5 in S3**: S1 at about 24 fps instead of 20.5.
  - Risk: medium. It needs a new pass and attention to the 7e3 range. The UE3 flare sprites are soft, so the visual
    change should be small (screenshot A/B).
- **F2c:** the gamma de-conversion in this shader would shrink with host sRGB views (F4).

### F3. Remove UE3's scene save + restore around each shadowed light (emulator-side, same pixels if guarded) — S1, S4

Why the pair is dead work on the host (M):
1. `ClearTargets` spares the 7e3 alias when the 8888 attenuation view is cleared (render/draw.cpp:16249,
   `lp3_renut_clear_spares_7e3_alias`).
2. The restore BC4654D7 writes only the 0x36 target.
3. Every later 0x36 resolve takes the 7e3 pixels, because the light's additive draws go into the 7e3 view after the
   restore (`lp3_renut_view_prefer_7e3`, `SyncColorViewLocked`, draw.cpp:17030 onwards).
4. In the drawlog, the only reader of each save texture (44823E40) before the next save is the restore draw that
   follows it (f2696 lines 2851/2913, 3017/3053, 3127/3177). The frame's last 0x36 resolve (line 3733) feeds the post
   chain and must stay.

The fix:
- Treat a 0x36-view resolve as **pending** (as `HandOverResolveLocked` does, draw.cpp:16540; resolve path 17773).
- When the next draw that samples the pending destination is a 4-vertex full-screen draw that writes the 0x36 view of
  the same EDRAM with opaque blend (the restore), drop both the copy and the draw.
- At the next resolve through that EDRAM, carry the 7e3 alias. This is what `lp3_renut_view_spared_7e3`
  (draw.cpp:99, 17041-17060) already does for "an image holding only a clear that spared its 7e3 view". Without it,
  a light with no additive draw would resolve the 8888 alias (the NOT-carried branch).
- Materialise the copy if anything else samples it first.

**Expected (M per unit, E in total):** 0.65 ms (resolve) + 0.21 ms (restore) per shadowed light.
- S1: 3 lights → **−2.6 ms**.
- S4: about 7.5 restores a frame → **−6.5 ms**.

Risk: medium. Prove it first with I3. Picture A/B in the cave and in the S4 area.

### F4. Host sRGB views for gamma-only fetches (perf-t20-basepass F3) — everywhere

- Measured upper bound on 1501B17E: 551 → 271 instructions.
- 2798DBD4 de-gammas both of its fetches, and the light and base shaders de-gamma most of theirs.
- **Expected (E):** −30…−40 % of those shaders' ALU time:
  - flares −2.5…−3.5 ms when present;
  - base pass −2…−3 ms;
  - light passes about −1 ms (their pixel part).
- Risk: the mid-tones are darker than the Xenos PWL, so it needs a picture A/B. It also needs a new DKSH cache (see
  the warning in F1).

### F5. Handheld dynamic resolution (toml only, not pixel-identical) — the user's decision

- The renderer already has it (render/graphics_options.cpp:36-66). Handheld is off by the user's choice of 2026-11-22.
- Example: `banjo_renut_dynamic_resolution_handheld = true`, `banjo_renut_dynamic_handheld_low = 432`,
  `banjo_renut_dynamic_handheld_high = 540`, `banjo_renut_dynamic_gpu_ms = 34.5`. Heights must be multiples of 36:
  432, 468, 504, 540.
- **Expected (E):** at 432 lines, 0.64x the pixels. About 60 % of the slow-window GPU time scales with pixels (flares,
  particles, the pixel part of lights and base, resolves, post at the scaled sizes). So 50 ms → about 39 ms (−22 %),
  only while the GPU is over 34.5 ms.

### F6. Smaller levers (low gain)

- **Occlusion wait** `lp3_renut_occlusion_wait_us = 1000` (toml).
  - In S1, S2 and S4 the 4 ms waits nearly never got a real count (0-74 real answers per 10 s).
  - No fps gain while GPU-bound. It gives back up to 2-3 s per 10 s of game-thread time and some input latency.
  - It matters only after F2/F3 make the GPU faster than the game thread.
- **Light passes:** there is no cheap exact lever.
  - They are UE3's per-light mesh redraws, about 60 % vertex.
  - A host-side cache of transformed positions shared between the base pass and the light passes (`skin once`-like)
    would be large and risky.
  - The UE3 dynamic-light and shadow settings are in the encrypted ini (perf-t20).
  - F1 covers the S4 part (generic variants), F3 the shadowed-light overhead.
- **Shadow maps:** `renut_shadow_resolution` already follows the internal resolution (600x516). Shadow depth costs
  only 2.1-2.4 ms and is largely vertex-bound, so a lower option would gain less than 1 ms.
- **Particles at half resolution:** not worth it. They cost 2-4 ms in the slow windows, and their 0706 blending is
  order-dependent, so an off-screen buffer would not be exact.

### 4.7 Overlap with the white-out bug

The white-out (whiteout-t21.md) is the DOF/bloom chain. Its passes cost 4-6 ms a frame ("post" here) in every window,
not only the slow ones. Fixing it does not change their cost. The only performance coupling is the DKSH cache
invalidation noted in F1. The outdoor sun flare A582464A (0.6-2.6 ms at 00:27:43-00:28:33) is a lens flare, not part
of the white-out chain.

## 5. Instrumentation for one console test (test 22)

Keep `renut_gpu_profile = 10` with counters, `lp3_renut_occlusion_stale = true`, the drawlog on capture, and the same
route. Fight near the rig and kill a few enemies.

- **I1. Flare geometry and strength.**
  - Where: when a Begin*Vertices draw with VS 073F81F1 is flushed (backend/queued.cpp:1211 `FlushDeferredVertices`, or
    the drawlog's draw line, draw.cpp around 10481).
  - In drawlog frames only, log:
    - the 4 vertices' screen bounding box in guest pixels (position / w × viewport);
    - the vertex colour or alpha of the first vertex;
    - c3 and c4 (already printed as "additive ps constants");
    - the last occlusion answer that the game read before the draw. The burst lines are already interleaved; add the
      query address to the draw line.
  - This settles whether the veil element's size or strength depends on the occlusion count (G: UE3 scales flare
    elements by screen coverage).
  - If the alpha is near 0 on most draws, a skip rule "alpha below 1/255 → do not draw" becomes exact.
- **I2. `lp3_renut_diag_skip_ps`** (F2a) set to `2798DBD4B60CF4EE` for half of the run: 5 minutes on, 5 off, same
  route. Read the flare rows, the fps and the screenshots.
- **I3. Save/restore census** for F3, in the 10 s resolve-view line (draw.cpp:17013):
  - the number of 0x36 resolves whose destination was sampled first by a full-screen 4-vertex draw into the same
    EDRAM's 0x36 view;
  - the number sampled first by anything else;
  - the number never sampled before the next resolve to the same destination.
  - F3 is safe if the second count stays 0 outside the frame's last resolve.
- **I4. Scissor in the drawlog**: add the host scissor rect (`vs.scissor`, draw.cpp:3283) to the draw line of blended
  draws. It confirms per-light scissoring in the bursts. Cheap.
- **I5.** Turn stack sampling on in rex_profile for one 60 s combat stretch, in case F2/F3 move the limit to the CPU.

What to compare in test 22: the S1/S2 flare rows, 2798DBD4 k px per draw and ns/px, the generic-tagged ms in the area
after the load (should be about 0 with F1), the restore and 0x36 resolve counts, and the fps in the windows marked
above.
