# LP3 test 24: lights through bodies, fire/embers and facing-light fps, DOF ×4 (read-only, 2026-11-27)

Nothing was built, edited or committed. Code lines refer to HEAD 43f0d78a (the test-24 build is 43f0d78aa1+changes, with an
uncommitted shader pak). `occlusion.cpp` = app/src/renut_engine/gpu/render/occlusion.cpp.
- L24 = `trabalho\diagnostico\logs-teste24`. The session ran 07:13:35-07:23:3x. There are 26 captures (246-271) and 40 album
  shots from 07:15:16 to 07:23:19.
- Scripts and outputs are in `trabalho\diagnostico\t24-light-fire\` (README.txt there).
- Labels: **M** = measured, **E** = estimate from measured numbers, **G** = inferred.
- The test-24 config is t23 + 43f0d78a: `occlusion_min = 0`, `empty_zero = false`, stale on, by-box on, `stale_max_frames = 4`, and
  **`stale_min = 1`** (a late answer is never below 1). The commit also adds `lp3_renut_diag_const_ps` logging for 3A34F86A and B0A2CA1F.

## 0. Verdict

| # | Finding | Confidence |
|---|---|---|
| **L1** | **The lights showing through bodies come from `stale_min = 1`.** It lifts late zeros to 1 (occlusion.cpp:995-1015). The census counts **206 314 lifted answers in the session, 56 % of all late answers**. UE3 then draws a covered source at 1/box-area strength. Distant lamp boxes are only 4-16 guest px when visible, so a count of 1 is **6-25 % of full strength**. That strength multiplies the screen-sized 2798DBD4 veil and the full-screen A582464A element. Hence fainter than in t22, but visible. | 85 % (M + G) |
| L2 | No flare element has its own visibility threshold. All five flare PSs (E5C7F46D, 2798DBD4, CC1F6CE6, FA748389, A582464A) are linear in the vertex intensity r1.w·r2.w·r3.w × c3.x × c0.x (= 8), with no step or max. A count of 1 is therefore not invisible for any of them. c3.x is a per-source constant that is stable across frames (0.01-1), so it is not the occlusion value. | 90 % (M, shader text) |
| L3 | The box key, which would make a stale 0 safe, never runs. The query boxes are vertex-buffer draws (VS 75B5565F, 36 vertices, `vfetch 16777216 bytes`), so `capture->vertices` is empty and queued.cpp:742 skips `NoteQueuedBox`. Box hit/miss 0/0, "no box" 366 554. | 95 % (M) |
| **F1** | **Facing lights:** the lens flares cost **10-13 ms** in the worst windows: 2798DBD4 alone 9.4-10.8 ms, 13.8 draws a frame of 418-474 kpx each. The mean flare cost went from 1.3 ms (t23) to **2.3 ms** and the maximum from 9.2 to **13.1 ms**. This is the same lift as L1: covered sources now draw their flares. | 80 % (M; the link to L1 is E) |
| **F2** | **Embers outdoors cost no light.** In the ember fights (07:18-07:19:35), dynamic lights take 0.3-0.6 ms and 5-8 light draws a frame, the same as a frame without embers. The cost there is **particle overdraw** (3.9-9.2 ms; DC69F237 up to 3.0 ms; B5D06F6D at 691 kpx a draw when the effect is at the camera, the "enveloped" moment) plus **a one-time ~2 s compile hitch** at the first fight effects. | 85 % (M) |
| F3 | **In caves the user's hypothesis holds.** The explosion at f14797 (album 37) has 130 light draws and 1.6 M indices, against 70-76 draws and 0.93-0.97 M in calm frames of the same cave. Lights take 7.2 ms against 3.3-5.2 ms, so its light adds **2-4 ms**. | 80 % (M) |
| B2 | **DOF ×4 is still there** (BC0 rgb/a ÷ B00 = 3.98-4.03 in 14 frames with full coverage). The new lines **refute** a +2 exp_adjust (I4): every fetch has exp 0 and the conversion is off. They also refute a ×0.25 the host does not apply: the 0.25 is an inlined literal and is present in the GLSL. The shader arithmetic gives rgb/a = mean(B00) exactly, and B0A2 reads B00 at the probe's value. The factor appears inside draw 459 and is **not proven**. | ×4: 95 % (M); cause: open |
| P | fps t24 against t23: mean 26.5 against 27.9; minimum 19.6 against 22.0; 3 windows under 22 fps against 1. GPU 34.3 against 31.8 ms. The difference is flares (+1.0 ms mean) and lights (+0.5 ms mean), on a different route. | M |

## 1. Lights through bodies (occ_census24.txt, occburst24.txt, census24/leak24/lifted24/persist24.txt)

### 1.1 What answers the late queries (M)
| kind (burst notation) | session census | in bursts | answered 1 |
|---|---|---|---|
| real, fresh (R) | 191 244 (127 245 are 0) | 603 (444 are 0) | - |
| stale, no wait (S) | 326 858 | 3867 | 1965 |
| stale after the wait ran out (L) | (in stale) | 557 | 217 |
| too old, > 4 frames (O) | 38 765 | 469 | 469 (all) |
| fallback 1000, "no host draw" (F) | 28 707 (28 263) | 268 | - |
| **lifted by stale_min** | **206 314 (56 % of late answers)** | | |

What the same address answered just before a late 1 (bursts):

| previous answer | count |
|---|---|
| stale 1 (S1) | 1040 |
| none (O, address seen for the first time) | 454 |
| none (S) | 327 |
| its own fresh real 0 (R0) | 251 |
| too old 1 (O1) | 156 |
| a stale nonzero count | 60 |

Ages of the stale 1s: 1 frame 778, 2 frames 1197, 3 frames 172, 4 frames 35.
The pattern "R0 at frame n → S1 at frame n+1" means the query's own fresh 0 is re-answered as 1 one frame later.

### 1.2 Flare frames (leak24.txt, persist24.txt; M)
- **Cave with the rig's lamps** (f14113, 14450, 14948, 14990; album 35-39): 47 flare draws a frame (E5C7 29, 2798 14, CC1F 4) and
  **0 real answers**. For example, f14948 has S 136 (26 answered 1, 32 small counts, 78 visible), L 19, O 8 and F 4.
  Per address, 2-12 queries answer 1 in every frame and 5-15 flip between 1 and ≥ 16 px.
- **Head lamp** (f4778, 4947; album 4-6, the glow on the back): 6 flares (E5C7 3, A582, FA74, 2798) and 15 fallback answers of
  1000 per burst. The fallback says "fully visible".
- **Rig** (f10008): 43 flares. **f12259** (album 26, huge glare): 41 flares, R 23 (15 of them zero).
- Distant lamps' visible counts are tiny and stable: S8, S4 and S16 in the 07:23:14 burst. A floor of 1 is 6-25 % of those boxes.

### 1.3 Fixes (ranked)
1. **(a) Make the box key work for vertex-buffer queries (the real fix).**
   - In `QueueCapture` (queued.cpp:739-743), when `capture->vertices` is empty, read the box from guest memory on the game thread:
     - stream 0's fetch constant: `Constants.VertexFetch[17 - stream]` at device +0x480 +0x270 (d3d.h);
     - its stride: `kDeviceOffsetStreamStrides` 0x3268, u8, stride/4;
     - its base through `CpuToGpuAddress`.
   - Pass the box to a new `NoteQueuedBoxGuest(...)`, next to `NoteQueuedBox` at occlusion.cpp:654-663.
   - Then let a **box hit** with age ≤ 2-4 answer its own last count, 0 included, at occlusion.cpp:957-961 and :995-997. Gate it with a new key, e.g. `lp3_renut_occlusion_stale_zero_by_box`.
   - Keep the `StaleMin()` floor only for address-keyed answers (`box_state` 2/3) and too-old answers (:1005-1015).
   - E: this removes most of the 206 k lifts without bringing back t23's popping, which came from another primitive's 0 on a pooled address. Cost: 36 vertices a query, about 120-200 queries a frame, under 0.05 ms a frame.
2. **(b) Interim, no box: keep a stale 0 when it is the address's own fresh 0.**
   - Store a `prev_fresh` flag next to `prev_answer` at the fresh real answer (occlusion.cpp:919-935).
   - At :995, `answer = (last == 0 && prev_fresh && age <= 2) ? 0 : std::max(last, StaleMin())`.
   - E: this covers the 251 "R0 → S1" roots and the S1 chains that grow from them (part of the 1040). It does not cover the 454 first-seen O answers.
   - Risk: the same address may already belong to another primitive. t23's popping can come back for those, so test it on the console.
3. **(c) The 1000 fallbacks** ("no host draw", 28 263): these light the head-lamp glow at f4778/4947. `empty_zero = true` (occlusion.cpp:765-766, `kGameNoDraw`) answers 0 there instead. The question is whether the game issues empty queries for sources that should be visible. t23 found the fallbacks harmless for meshes; for flares the 1000 is "fully visible". It is worth an A/B together with (a).

## 2. Fire/embers and facing-light fps (cls24.txt, win24.txt, blocking24.txt, flaredetail24.txt, fx24.txt; M)

### 2.1 Facing lights
| time | lens flares | of which 2798DBD4 | note |
|---|---|---|---|
| 07:20:05 | 11.7 ms | 9.52 ms, 13.8 draws/f, 418 kpx/draw | rig lamps (album 16-17) |
| 07:22:38 | 10.25 ms | 9.40 ms | cave |
| 07:22:58 | 5.7 ms | | |
| 07:23:19 | **13.08 ms** | 10.76 ms, 474 kpx/draw | cave, album 39 |
| 07:21:47-07:22:18 | A582464A 2-3.6 ms | (2.9 ns/px, full screen) | vehicle tail lights (album 30-31) |

2798DBD4 runs at 1.65 ns/px over a near-full screen per draw. Each extra visible source costs about 0.7 ms. The 07:23:11
window runs at 19.66 fps, with GPU 48.9 ms and render thread 15.0 ms (flares 13.1 + lights 6.0 ms).

### 2.2 Embers
- **Outdoors (07:18:14-07:19:35, album 10-14).**
  - Lights take 0.3-0.6 ms. Frames 7371/8540/8663/8721 have 5-8 light draws and 83-99 k indices, against frame 7149 without embers at 7 draws and 94 k (fx24.txt). **The embers add no dynamic light here.**
  - Particles take 3.9-9.2 ms. The peak, 07:19:25, is 9.24 ms over 10 screens: DC69F237 3.02 ms, B5D06F6D 1.64 ms (691 kpx/draw, the effect at the camera), AF88319C 1.35 ms, 1FEDA708 0.95 ms. Elsewhere DC69F237 takes 1.3-3.7 ms.
  - Pacing: 07:18:21 at 24.9 fps (1 % low 10.8), 07:18:31 at 23.7 (low 7.2), 07:19:21 at 26.7 (low 16.0), 07:19:31 at 28.3 (low 11.0).
- **One-time hitch at the first fight effects (07:18:09-22, blocking24.txt).**
  - 6 blocking and 10 background run-time uam variants.
  - Pipeline builds "for a draw" of particle VSs: C3810E62 658 ms, EC996236 559 ms, 822AA235 488 + 299 ms. About **2 s blocked** in all, which produces the 7-11 fps 1 % lows above.
  - There is also a 153 ms LP3 stall at 07:21:13.
- **Cave explosion (f14797/14800, album 37).**
  - 130 light draws and 1.6 M indices, against 70-76 and 0.93-0.97 M calm. 64811575 has 76 draws against 29.
  - Profile 07:23:08: lights 7.2 ms (64811575 72.5 draws/f, 2.36 ms) against 3.3-5.2 ms.
  - **The explosion's light costs 2-4 ms in caves.** The user's hypothesis is right there and wrong outdoors.

### 2.3 Fixes ranked by ms saved
| # | fix | where | saves (E) |
|---|---|---|---|
| 1 | Occlusion fix (a), or (b), from §1.3 | queued.cpp:739-743; occlusion.cpp:654-663, 957-961, 995-1015 | flares back to t23 levels: **about −1 ms mean, −4 ms at the peaks** (13.1 → about 9). It also fixes L1. |
| 2 | Merge the run-time uam variants and pipelines of this route into the shipped cache (perf-t21 F1). The 16 variants and 4 particle VS pipelines are in L24's variant and blocking lines. | shader pak / pipeline cache lists | the ~2 s hitch at the first fight (1 % lows 7-11 fps) |
| 3 | Cap the flare veil: limit 2798DBD4/A582464A to N draws a frame or render them at half resolution | (new, game-specific key) | up to 5-9 ms in facing-light windows; changes the look, so A/B against the reference |
| 4 | Particle overdraw near the camera (B5D06F6D, DC69F237) | (no existing key) | 1-3 ms at the peaks; not proven, content-bound |
| 5 | Explosion lights in caves (64811575 ×76) | (no cheap lever found) | 2-4 ms while the explosion lasts; leave as is |

## 3. DOF ×4 (B2): the new constant and fetch lines (probes24.txt; drawlog frame 2410 draws 457-465)

### 3.1 Still ×4 (M)
| frame | BC0 texels with a > 0.01 | rgb/a ÷ B00 |
|---|---|---|
| 3680, 6532, 6826, 8540, 8663, 8721, 10008, 10425, 11758, 11914, 12048, 12157, 12259, 12421, 12544 | 5018-5120 of 5120 | **3.98-4.03** |
| 2410 / 4778 / 4947 / 8882 / 14113 (partial coverage) | 3260 / 4658 / 4663 / 3984 / 171 | 3.6 / 4.4 / 4.4 / 4.7 / 2.2 |
| 7149, 7344, 7371, 8244, 14450-14990 (no DOF) | 0 | -, and AC0 = **0.25 × B00 exactly** |

### 3.2 What the new lines rule out (M)
- **Frame 2410 chain:**
  1. draw 457 (8737CA74) writes BBCAB7F0 (edram format 5, bias 0), resolved to B00 (fmt 29 16_16_16_16_EXPAND, signs 55, num 1);
  2. **draw 459 (3A34F86A)** writes BBCAB5F0 (format 5, bias 5), resolved −5 to BC0 (fmt 26 16_16_16_16, signs 00, num 0);
  3. draws 460/461 (BC20793B) blur BC0 in place;
  4. draw 462 (B0A2CA1F) writes BBCAB7F0 from BC0 and B00, resolved −5 to AC0.
- **Fetch constants.**
  - 3A34 slot 0 = B00 is `85004956 0EFE005D 002CE27F 00000D11 00000000 00000A00`: dword3 bits 13-18, the exp_adjust, = 0.
  - B0A2 slot 0 = BC0 is `82804802 0F2E805A 0016613F 00280D10 00000003 00000A00`: exp 0.
  - B0A2 slot 1 = B00 uses the same words, the same host descriptor 100001BA and the same sampler 01A00000 as 3A34's slot 0.
  - The host's per-slot word has exp 0 and scale code 4 (the resolution scale). The variants carry no conversion constant (950+ absent), so the GLSL reads the plain sample (`_431` false).
  - **I4 is refuted.**
- **Constants.**
  - 3A34: c3 = (250, 1/150, 8, 0) and c4 = (0.75, 0.85, …).
  - The weight W = max(min(c4.x|c4.y, (|468.75·mean|w|| − 250)/150)^8 …), c3.w) ≤ 0.85. BC0's alpha maximum, 0.2124 = 0.85/4, fits: the alpha is right.
- **Arithmetic.**
  - 3A34, in glsl_opt and glsl, both: `_952 = (Σrgb, 468.75·Σ|w|)·0.25`, `_987 = (_952.rgb·W, W)·0.25`. So rgb/a = mean(B00) exactly. The ×0.25 is an inlined literal (c255 = 0.25, 468.75).
  - B0A2: `0.25·(4·BC0.rgb + s·B00)/(4·BC0.a + s)`. When BC0 is empty, AC0 = 0.25·B00 exactly, so B0A2's read of B00 equals the probe's B00.
- **Resolve.**
  - 3A34's blend is 00010001, so Lp3DeferredDrawBias defers 5 (draw.cpp:604-608).
  - The resolve then uses rt_bias 5 and exp_bias 0 with clamp ±1 (draw.cpp:18015-18024) through `DrawCopyFromSlotLocked` (:18144). That is a uniform scale and clamp, and it cannot change rgb/a. Values are below 1, so nothing is clamped.
  - The ×4 is the same in t23 (popping-t23 §3), so it does not depend on 43f0d78a.

### 3.3 What is left (G)
The factor appears between 3A34's B00 taps and BC0, on rgb against alpha. Equivalently, 3A34's taps return all channels at 4× what
B0A2's identical fetch returns, with W saturating at c4. Neither the logs nor the GLSL can produce this. Three things remain:
1. The pak binary for 3A34 is not the glsl_opt text (the pak is uncommitted).
2. Something per-draw in 3A34's shared UBO differs from what the diag prints. That would be `v[0].x` bits 20-25 (exp) or `v[24].x` (conversion), the words the no-spec variant reads at GLSL lines 292-294.
3. A probe artefact specific to BC0's first resolve.

**Not proven, so no source fix.** One build of diagnostics settles it:
1. Hash-check the pak's 3A34F86A entry against `out/deko3d_shaders/glsl_opt/ps_3A34F86A69F1CAB5.glsl` (shader-pak.md procedure).
2. In draw 459's diag line, print the shared UBO's `v[0].x`, `v[24].x` and `v[83].w` as bound.
3. Read back BBCAB5F0's host image right after draw 459, before the resolve, on the probe's rows.

If (2) shows a nonzero exp, the fix is the host word builder for that slot. If the pak differs, rebuild the pak. Meanwhile, the
workaround key from popping-t23 §3 (`lp3_renut_diag_dof_blur_scale`, 3A34's colour output × 0.25) restores the console's rgb/a.
A/B it against the YouTube refs.

## 4. fps: t24 against t23 and t22 (same parsers, gameplay windows with GPU > 20 ms; cmp23_24.txt)
| | t22 | t23 | t24 |
|---|---|---|---|
| windows | 53 | 57 | 44 |
| fps mean | 26.4 | 27.9 | 26.5 |
| fps min | 7.8 | 22.0 | 19.6 |
| windows under 22 fps | 5 | 1 | 3 |
| GPU ms | 33.8 | 31.8 | 34.3 |
| render thread ms | 9.4 | 9.5 | 9.5 |
| occlusion wait ms / 10 s | 1648 | 1449 | 1736 |
| base | 7.9 | 7.2 | 7.5 |
| prepass | 2.2 | 1.7 | 1.9 |
| lights mean (max) | 2.4 (6.0) | 2.6 (12.0) | 3.1 (15.2) |
| shadow depth / projection / save | 1.2 / 1.8 / 2.5 | 1.4 / 1.9 / 2.6 | 1.2 / 2.2 / 2.7 |
| **flares mean (max)** | 2.4 (10.0) | 1.3 (9.2) | **2.3 (13.1)** |
| particles mean (max) | 1.9 (7.1) | 2.1 (9.6) | 2.3 (9.2) |
| post | 5.2 | 5.3 | 5.2 |
| resolves | 2.6 | 2.6 | 2.6 |

- The 15.2 ms light maximum (07:15:22) is the start of a cutscene with generic variants, not gameplay.
- The routes differ between tests (t24 spends more time in the lamp-lit caves), so treat the deltas as indicative.
- The flare row is the one that tracks the occlusion change: t22 (floor 1) 2.4, t23 (floor 0) 1.3, t24 (stale floor 1) 2.3.
