# LP3 test 23: objects vanishing and coming back, residual DOF brightness, fps (read-only, 2026-11-27)

Nothing was built, edited or committed. Code lines refer to HEAD 06b71bff (the test-23 build is 06b71bffd5+changes; only
`app/renut_manifest.toml` differs). `occlusion.cpp` = app/src/renut_engine/gpu/render/occlusion.cpp.
- L23 = `trabalho\diagnostico\logs-teste23`. Session 05:36:55-05:48:35, captures 229-245, 95 album shots 05:38:30-05:48:34.
- Scripts and outputs: `trabalho\diagnostico\popping-t23\` (README.txt there).
- Labels: **M** = measured, **E** = estimate from measured numbers, **G** = inferred.
- Census rows are stamped at the **end** of their 10 s window (the 05:41:01 row covers 05:40:51-05:41:01).
- Test-23 config (log line 05:37:26): stale on, by-box on, max 4 frames, `empty_zero` **off** ("one the game drew
  nothing for is answered the fallback"), `lp3_renut_occlusion_min = 0` (real answers log "0 host samples ... = 0 guest pixels").

## 0. Verdict

| # | Finding | Confidence | Proven? |
|---|---|---|---|
| **P1** | **The popping comes from zeros that are not the primitive's own fresh count.** `min = 0` now lets UE3 cull on them. Before, in t22, the same answers were raised to 1. There are two kinds: (a) **stale answers keyed by the pooled query address**: 42 % of them are 0, and the 0 can belong to another primitive; (b) **"stale too old"** answers, which always give 0 (`OccludedAnswer()`, occlusion.cpp:977, = min = 0). | 90 % | M (sec. 1.2-1.4) |
| **P2** | **`lp3_renut_occlusion_stale_by_box` never ran.** The census shows "box had a count **0**, had none **0**, no box **498 748**" over the whole session. Every late answer was keyed by the address, as in t22. Cause: the query boxes are VB draws, not UP draws. The drawlog shows `vs 75B5565F ... vertices 36 ... vfetch 16777216 bytes`, so `capture->vertices` is empty, and queued.cpp:742 never calls `NoteQueuedBox`. | 95 % | M |
| P3 | Fresh real zeros are not shown to cause the popping. The clear flicker shots fall in windows where 0-7 % of the answers are real. In the all-real windows (05:43:21-31, 05:44:31-51) the album shows no popping. The query boxes are drawn after the depth copy (frame 1917: clear BBCAB270 → draw 178 070E755B → draws 179+ boxes, dc 00700762 GEQUAL). Residual risk (G): the 640x360 occlusion depth is held at 480x270 on the host, so a box under one host pixel can count 0 where the console counts 1 (tiny distant objects only). | 75 % | M for the windows, G for the tiny-box risk |
| P4 | Empty queries and the budget/timeout fallback are **not** involved. Over the whole session: empty answered occluded **0** (key off); "not ready within the budget" fallback 445, answered **1000**. The only timeout path that answers 0 is "too old". | 95 % | M |
| B2 | **The DOF blur image is exactly ×4 too bright per texel.** BC0's new per-texel rgb/a over **all** 5120 texels is **4.00-4.06×** B00's mean in all 8 frames where every texel has a > 0.01. This settles audit N3's doubt: it is a scalar ×4, not a statistic. | 85 % that it is a host bug (by the B0A2/3A34 arithmetic) | M for the factor, cause open (sec. 3) |
| F | fps t23 vs t22 (different route): **27.9 vs 26.4** mean, min 22.0 vs 7.8, windows < 22 fps **1 vs 5**, GPU 31.8 vs 33.8 ms, lens flares 1.3 vs 2.4 ms. | M | sec. 4 |

**Fix:** never answer 0 from anything but the query's own fresh count. Add the key `lp3_renut_occlusion_stale_min`, default 1
(sec. 2.1). Then make the box key work for VB draws (sec. 2.2).
**Toml-only mitigation now:** `lp3_renut_occlusion_min = 1`. It stops the popping for certain (UE3 never sees a 0) and should
keep most of the lighting gain. It costs the culling fps (sec. 2.3).

## 1. Evidence

### 1.1 Album shots that show it (M, `popping-t23\sheet23_*.jpg`, `pick_81_94.jpg`)
| shots (time) | what changes, camera still | census window(s): real / stale / too old (zero answers) |
|---|---|---|
| 17-23 (05:40:53-05:41:00), cave | **the player character** is gone in 17, 19, 20, 21 and 23, and present in 18 and 22 | 05:41:01: real **0**, stale 1 623, too old **2 202**, fallback 1 572 |
| 24-28 (05:41:22-28), cave | the player is gone in 25, 26 and 27, back in 28 | 05:41:31: real 1 136 (705 zero), stale 5 303, too old **2 777** |
| 81-94 (05:48:27-34), cave, player still | the far rig appears only in 86; ice pieces and blue shapes come and go (85, 89, 93); rock parts change | 05:48:31: real 874 (210 zero), stale **14 058**, too old 1 051. The log ends at 05:48:35 |
| 2/3 (05:38:37/39), opening cutscene | the crouching character is missing in 3 | 05:38:40: real **0**, stale 4 379, too old **6 894** (57 % of answers are 0) |
| 35-37 (05:43:24-29), 46 (05:44:33) | no popping seen | 05:43:31: **all real** (19 303, 15 377 zero), 0 stale / 0 too old; 05:44:41: all real |

The popping appears where the game gets almost no real answers. It does not appear where real answers are the norm.

### 1.2 Session census (M, census23.txt)
| | answers | of them 0 (culls with min 0) |
|---|---|---|
| real (own fresh count) | 367 369 | 241 346 (66 %) |
| stale, address-keyed (no wait 284 711, after the wait 162 632) | 447 343 | about **188 000** (E: 42 % zero in the bursts, sec. 1.3) |
| stale too old (> 4 frames), answered occluded | 49 761 | **49 761** (all) |
| fallback (no host draw 40 139, budget 445) | 40 584 | 0 (answered 1000) |
| empty queries answered occluded | 0 | 0 |
| by-box lookups: hit / miss / **no box** | 0 / 0 / **498 748** | - |

About half of all zero answers (≈ 238 k of ≈ 479 k) come from the stale paths. From 05:45:11 to the end, real answers are a
minority in every window. They are 0-40 % of the answers, and under 15 % in 16 of the 21 windows: for example 05:46:11
has 0 real out of 16 636, and 05:48:31 has 874 out of 16 254.

### 1.3 Burst answers (M, bursts23.txt, zsum23.txt, flip23.txt)
- Zero share by kind (all 3 689 burst lines): stale 1 101 / 2 616 (42 %), stale after the wait 336 / 805 (42 %), too old 150 / 150,
  real 19 / 38. No burst has more than 38 real answers.
- Stale zero share by count age: 1 frame 34 %, 2 frames 48 %, 3 frames 43 %, 4 frames 33 %.
- **Flips**: an address that answers 0 and ≥ 16 px inside the same 4-frame burst. The zeros of such addresses are:
  stale 211, stale after the wait 96, too old 47, real **8**.

### 1.4 The two mechanisms, as answer sequences (M, `seq.py`; answer@age, O = too old, S = stale, L = stale after the wait)
- **Too old → 0 on large visible objects.** Burst at 05:40:49.9 (capture 233, 3 s before shots 17-23):
  ```
  4402F580 O0@5 S159467@2 S32271@2
  44032D60 O0@5 S81065@2  S81156@2
  44029F60 O0@6 S0@2      S185040@2
  44031EF0 O0@5 S14553@2  S15524@2
  ```
  In the first frame of the burst the render thread had not marked the END yet ("END marked at the start false" on every
  line), and the last counts were 5-6 frames old. So the queries were answered 0. One frame later the same objects count
  81 k-185 k guest pixels, i.e. large objects close to the camera, which fits the player. Any hitch that puts the pipeline more than 4 frames
  behind culls every queried object for a frame ("vanish and come back").
- **Address-keyed stale counts from other primitives.** Burst at 05:46:01.5 (capture 239) and at 05:48:23.8 (capture 245, just
  before shots 81-94). In these bursts no fresh count exists, and the camera is nearly still:
  ```
  4401DDA0 S0@2     S52077@1 S222397@2
  44025D30 S49279@1 S1055@1  S0@1   S0@2
  4401D2A0 S386@1   S63864@1 S0@1   S2841@2
  4401CD20 L7519@3  L7519@4  L0@3
  44026A40 L0@3     S51736@2 L51736@3
  ```
  The counts of one address jump between 0 and tens of thousands from frame to frame. A still object does not do that. It is
  UE3's query pool handing the address to other primitives (visual-t22 A2). Since P2 left the box key off, every one of
  these zeros reached the game.
- Why t22 did not pop with the same answers: `min = 1` turned every one of these zeros into 1 (`GuestPixels`, occlusion.cpp:284-285).

## 2. Fix

### 2.1 Floor every non-fresh answer at 1 (small, removes the popping)
- **New key** `lp3_renut_occlusion_stale_min` (INT32, default **1**, range 0-1000, init-only). Its meaning: the least a stale,
  stale-after-the-wait or too-old answer is answered as. 0 = test 23's behaviour.
- **Where:**
  - occlusion.cpp:968: `answer = last;` → `answer = std::max(last, StaleMin());`
  - occlusion.cpp:977: `answer = OccludedAnswer();` → `answer = std::max(OccludedAnswer(), StaleMin());`
  - Leave the fresh real answer (:894) and `lp3_renut_occlusion_min = 0` as they are, so a fresh 0 still culls, as on the console.
  - Leave `kGameNoDraw` (:890) on `OccludedAnswer()`, and keep `empty_zero` off: shadow queries through
    BeginIndexedVertices are not seen.
  - Census: count the stale answers lifted from 0 to the floor (new counter `g_stale_lifted`), and add "lifted N" to the
    10 s line (:1098+).
- **Why 1 is safe for the flares:** UE3 culls only on 0. A flare's strength is its count over its box area, so 1 pixel
  is invisible. Test 18 proved it: with every answer 1, the cave-exit glow disappeared. A covered lamp whose stale answer is 0 stays dark at 1.
- **What it costs:** those flares are drawn again at near-zero strength, and so are meshes wrongly culled today, which is the
  point. Flare cost was 1.3 ms mean in t23 against 2.4 in t22. Expect part of that difference back (E: +0.5-1 ms mean, more in
  head-lamp windows when stale answers dominate).
- **What it does not fix:** a stale **nonzero** count from another primitive can still light a covered flare (VT22 A2). That
  needs 2.2.

### 2.2 Make the box key work for VB draws (medium; restores F2)
- **Where:** queued.cpp:742-743 calls `NoteQueuedBox` only when `capture->vertices` is non-empty (UP / Begin*Vertices).
- **Change:** when `g_counting` is set and `capture->vertices` is empty, read the box from guest memory on the game thread.
  The data is complete at the draw call: UE3 fills its dynamic VB before drawing.
  - The address is the stream-0 vertex fetch constant of VS 75B5565F (from `capture->state`), plus
    `call.start_vertex × stride`.
  - The stride comes from the fetch constant or the shader's vfetch. The pipeline line gives fetch types `2A23BA ...`;
    check that the position is 3 big-endian floats.
  - Read `min(call.count, 256)` vertices.
  - Add `occlusion::NoteQueuedBoxGuest(u32 address, u32 stride, u32 count)` next to `NoteQueuedBox` (occlusion.cpp:633), with the same `MakeBox`.
- **Census:** add "boxes made N of M queries" to the 10 s line. Success = box hits ≫ no box.
- **After that:** an optional key `lp3_renut_occlusion_stale_zero_by_box` (default false) can let a box hit of age
  ≤ 2 answer a real 0. This brings back the fps of culling covered flares in stale windows. Test it only after 2.1 has
  shown no popping.

### 2.3 Toml-only options (no build)
| setting | popping | lights | fps |
|---|---|---|---|
| **`lp3_renut_occlusion_min = 1`** (recommended now) | **gone**: no answer is ever 0, so UE3 culls nothing | Most of t23's gain should stay (G). Too-old answers now give 1 (invisible), not the any-age counts of t22. Fresh/stale zeros give 1 (invisible). Pooled nonzero counts can still light a covered lamp, as in t22/t23 | Loses all culling: flares and occluded meshes are drawn again. Toward t22: flares 2.4 ms mean, 7-10 ms in head-lamp windows; base + prepass +0.5-1 ms (E) |
| `lp3_renut_occlusion_stale_max_frames = 0` (any age) | Too-old zeros gone (about 10-20 % of the stale zeros, E). The stale address zeros stay, so the **popping stays** | t22's "light from frames ago" comes back | ≈ t23 |
| `stale_max_frames = 8` | fewer too-old zeros; popping mostly stays | slightly older lamp strengths | ≈ t23 |
| `lp3_renut_occlusion_stale_by_box = false` | **no change**: the box path never ran (P2) | none | none |
| `lp3_renut_occlusion_wait_us` higher | fewer stale answers, so less popping | better | Bad: long waits cost up to 22.7 ms a frame (test 20) |

## 3. B2, the residual over-bright / blur (M, probes23.txt)
Test 23's probe gives BC0's (3A34's blur, 320x180) **per-texel** mean of rgb/a. Compared with B00's mean rgb (the
image 3A34 blurs), ratio per channel:

| frame | BC0 texels with a > 0.01 | rgb/a ÷ B00 | AC0 b ÷ B00 b (0.25 = in focus) |
|---|---|---|---|
| 2014 | 5120/5120 | 4.01 4.01 4.01 | 0.88 |
| 3647 | 5120/5120 | 4.00 4.00 4.00 | 0.41 |
| 4082 | 5120/5120 | 4.02 4.01 4.00 | 0.38 |
| 6059 | 5120/5120 | 4.04 4.04 4.04 | 0.34 |
| 12069 | 5120/5120 | 4.01 4.01 4.01 | 0.63 |
| 13853 / 14363 / 14753 / 14937 / 15493 | 5045-5120 | 3.96-4.12 | 0.51-0.54 |
| 1917 / 7912 (part coverage) | 3191 / 2603 | 6.1 / 3.6 | 0.65 / 0.31 |
| no-DOF frames (9202, 9396, 16118-18546) | 0 | - | 0.25 exactly |

- With every texel counted, the ratio is **4.00 ± 0.06 in 10 different scenes**, with the same factor on r, g and b.
  Scene content cannot do that. Audit N3's objection (a ratio of W-weighted means) does not apply to these rows. So BC0's
  colour is 4× the colour it is made from.
- By B0A2's arithmetic, `0.25·(4·blur.rgb + s·sharp)/(4·blur.a + s)` (audit N4), the blur colour must equal the sharp
  colour (factor 1) for the output to stay at 0.25·colour. With a factor of 4, a pixel is too bright by `(16a + s)/(4a + s)`:
  up to **4× in linear** where it is fully out of focus. In focus (W = 0) it is exact. The measured AC0/B00 of 0.31-0.88 against
  0.25 (1.2-3.5×) fits a partly out-of-focus frame. After the tonemap this shows as the paler, hazier, glowing out-of-focus areas.
- The resolves do not explain it: BC0 is written at edram bias 5 and resolved at −5 (net 0). An exponent scales rgb and a
  alike, so it cannot change rgb/a.
- **Still open: where the ×4 comes from.** Candidates: a +2 exp_adjust on 3A34's fetch of B00 honoured by the host (VT22 I4), or a
  ×0.25 the shader takes from a constant the host does not apply. Note B00's alpha reaches 4.535 (frame 2014 resolve #4).
  If 3A34 uses B00.a as a weight, its scale matters too.
- **Log next (one build):**
  1. In 3A34F86A's and B0A2CA1F's drawlog lines, the device fetch constant dword3 (exp_adjust) per texture slot, and PS constants c0-c8.
  2. The probe of B00 and BC0 on the same normalised rows.
  3. A diag key `lp3_renut_diag_dof_blur_scale` (float, default 1.0) that multiplies 3A34's colour output (not its alpha) on the host.
     An A/B at 0.25 against the YouTube refs 21-26 / 33-34 shows whether the haze is this factor.

## 4. fps, t23 against t22 (perf-t21 parsers; cmp22_23.txt, win23.txt, cls23.txt)
| gameplay windows (GPU > 20 ms) | t22 | t23 |
|---|---|---|
| windows | 53 | 57 |
| fps mean (min) | 26.4 (7.8, a load) | **27.9 (22.0)** |
| windows below 22 fps | 5 | **1** |
| GPU a frame, mean | 33.8 ms | **31.8 ms** |
| render thread | 9.4 ms | 9.5 ms |
| occlusion wait a 10 s | 1648 ms | 1449 ms |
| base / prepass | 7.9 / 2.2 | 7.2 / 1.7 |
| dynamic lights (max) | 2.4 (6.0) | 2.6 (12.0) |
| shadow depth + projection + save/restore | 5.5 | 5.9 |
| **lens flares mean (max)** | 2.4 (10.0) | **1.3 (9.2)** |
| particles (max) | 1.9 (7.1) | 2.1 (9.6) |
| post + resolves | 7.8 | 7.9 |

- Windows with flares above 2.5 ms: 20 in t22, 10 in t23. t23's 9.2 ms is 05:44:17, the rig with its lamps in full view
  (shots 40-42), so the lamps are rightly visible there.
- The route differs (t23: opening cutscene, crash site, caves, rig, vehicle cave), so this is not like-for-like.
- The base/prepass and flare savings partly come from culling. Some of that culling was wrong (sec. 1). Fix 2.1 or
  `min = 1` gives part of it back (sec. 2).
- Slowest t23 windows:
  - 05:38:20 (19.2 fps, cutscene start, real 0, 425 ms waited);
  - 05:45:11 (19.6 fps, a load);
  - 05:47:11-05:47:31 (22.2-23.1 fps, GPU 36-42 ms, render thread 14.8-15.0 ms).
