# LP3 test 22: lights through occluders, mesh overlay, explosion glow, white-out check, fps (read-only, 2026-11-27)

Nothing was built, edited or committed. Code lines refer to HEAD 4c7b1bfc (the test-22 build is 9c9338a5+changes, i.e. 4c7b1bfc's
code). `render/` = app/src/renut_engine/gpu/render.
- L22 = `trabalho\diagnostico\logs-teste22`. The session runs 02:56:47-03:08:43, captures 206-228. Handheld, GPU 460.8 MHz.
- Scripts and outputs are in `trabalho\diagnostico\visual-t22\` (see README.txt there). They reuse the whiteout-t21 and
  perf-t21 parsers.
- Labels: **M** = measured, **E** = estimate from measured numbers, **G** = inferred.

Drawlog burst to capture map (from the `[drawlog]` timestamps against `[LP3 captura] request`):
206→2074, 207→3032, 208→4057, 209→4209, 210→4295, 211→5500, 212→6561, 213→6649, 214→7955, 215→8048, 216→9269,
217→9345, 218→9446, 219→9993 (black frame), 220→11536, 221→11959, 222→12601, 223→14451, 224→14666, 225→16903, 226→17166,
227→17316, 228→17470. The stale bursts are 6290, 7434 and 14389.

## 0. Verdict

| # | Finding | Confidence | Proven? |
|---|---|---|---|
| **A1** | **The flare and glow quads (VS 073F81F1) are drawn every frame for every source, covered or not.** UE3 skips a primitive only when its query counts 0. `lp3_renut_occlusion_min = 1` (occlusion.cpp:44-49, applied in `GuestPixels` :220-225) turns every real 0 into 1, so no flare source is ever culled. Examples: the 7-8 rig lamps (43 draws a frame in 216-218) and the head lamp seen from behind (47 draws a frame in 225, 226 and 228, with 8-13 screen-sized 2798DBD4 veils). | 90 % | M (draw census, sec. 1.2), and the code |
| **A2** | **The occlusion answers that set each flare's strength are stale, often far older than one frame, and can belong to another object.** In flare scenes the game reads **no** fresh count. In the bursts 216-228, 0 answers out of 125-268 per capture are real. 85-100 % are "stale", i.e. the last count of the same query *address*. In the 10 s windows 03:04:37-03:08:38, 7 000-11 000 answers per 10 s are "stale after the wait ran out", answered with a count of **any age** (occlusion.cpp:704-708). UE3 hands its pooled query objects to other primitives. In the same windows, only 43-62 % of consecutive real answers of one address are within 2x of each other, against 85-95 % in calm windows. So a covered lamp can be answered another primitive's visible count, or its own count from frames earlier when it was in view. That is the "light through the robot / through the character" and the "side lamp that is always strong". | 70 % | M for the answer kinds, ages and address instability. G for which answer each lamp got: no log ties a query to a flare draw (I1) |
| A3 | Queries that queued no draw are answered the 1000 fallback ("fully visible") every frame, and the same addresses repeat: 5 objects in every frame of the 208-210 cave, 2-3 in 220, 221, 224 and 225-228. A query with no draw counts 0 on the console. These are candidates for glows that never fade. | 60 % that some of them drive a glow | M for the answers. G for which effect they drive |
| A4 | The alternative "the flare is depth-tested on the console" is **refuted**. The guest sets depth control 00700770 (no Z test) on every flare draw. Occlusion is done only by the queries: 36-vertex boxes, VS 75B5565F, Z test on, tested against a 640x360 farthest-depth copy that PS 070E755B writes from the resolved scene depth BBCAB170. That shader's `gl_FragDepth` export is in the translation (ps_070E755B7C0EFAA9.glsl:345). The skinned rig and character meshes (VS 98E5EBE7) are in the depth prepass, so they are in that copy. | 85 % | M (drawlog f9345 lines 3274-3329, GLSL) |
| B1 | The faint "mesh" over the whole screen. Test 21's explanation (the DOF sharpness alpha pinned at 1/32) is gone in t22: AC0 alpha is exactly 1.0 in every capture without DOF. The remaining candidate is the **2798DBD4 veil**. It is a screen-sized quad (370-500 k px) that samples a 256x256 texture (45E36E00, hash DD36A10CF414103C) **in screen space, tiled** (`r5.xy = screen_uv * r1.x`, ps_2798dbd4b60cf4ee.hlsl). It is masked by the sprite and scaled by the occlusion-driven intensity. So it would show as a fixed pattern over the scene that gets stronger when lamps are in view, as the user describes. | 55 % | G. A/B in sec. 5 |
| B2 | The over-blurred and glowing cutscene (211, 220, 221). The fixed16 fix took away most of the DOF amplification. Out-of-focus areas are still **1.4-3.4x** too bright. In every DOF capture, the blur image's own colour (BC0 rgb / alpha) is **3.2-5.0x** the colour of the image it is made from (B00). By the shader's arithmetic that ratio should be about 1. | 60 % that a host bug is left in the 3A34 path | M for the ratio. Cause not found (I4) |
| C1 | The death and explosion glow that "spreads". The fire and explosion sources carry a lens flare whose **A582464A element is full-screen** (3 a frame in 224, 2 in 206/207/222, 200-500 k px each, perf-t21). Its strength comes from the same stale, pooled or 1000-fallback answers as A2/A3. Stale counts are 3+ frames old, so the glow also outlives the explosion. Bloom is no longer the spreader: B80 is 0.0002-0.03 instead of 0.18-0.34. | 45 % | G (same evidence as A2/A3) |
| D | Fixed16 fix (213157aa/4c7b1bfc): **it works, but only partly.** It passes four of the five planned checks (alpha, >1 texels, bloom, warnings) and fails the ratio check (AC0/B00 is still 1.4-3.4x above the bound). The outdoor frames are no longer white, but still show a pale haze (214, 215). | M | sec. 3 |

**Fixes, in order (sec. 4):**
1. **F1:** answer a query that queued no draw as occluded. code, small, safe.
2. **F2:** key the stale count by the occlusion box, not by the pooled query address. code, medium.
3. **F3:** limit "stale of any age" to 4 frames, and answer the floor after that. code, small.
4. **F4:** `lp3_renut_occlusion_min = 0`, as on the console, once F2/F3 are in. toml.
   - This one gives the fps: covered sources are no longer drawn.
   - Expected −6…−9 ms in the windows where the head lamp or the rig lamps are behind something. Flares cost 7.1-10.0 ms there in t22.
5. Before any code, run the toml A/Bs of sec. 5. They need no build.

## 1. Lights through occluders (a)

### 1.1 How LP3's flares are occluded (M)
Frame 9345 (capture 217, the rig with its lamps), in draw order:
- Draws 34-252 are the depth prepass (no pixel shader). It includes the skinned meshes 98E5EBE7: 15 084 / 10 710 / 29 664 / 46 470 / 28 671 / 5 013 indices. These are the same meshes the shadow pass draws later (D34C7C57, draws 480-487).
- The depth is resolved to BBCAB170 twice: after the prepass and after the base pass (f9345.txt lines 510 and 2949).
- Then BBCAB270 (640x360, depth only) is cleared to depth 0 (reverse Z, far).
- Draw 559 (PS 070E755B, rect list, dc 00700777 = Z always + write) writes the **farthest of 4 taps** of BBCAB170 into it
  (`gl_FragDepth = min(4 taps) - c255.x`).
- **53 query boxes** (draws 560-612): VS 75B5565F, 36 vertices, no PS, colour mask 0, dc 00700762 (GEQUAL test, no write), against BBCAB270.
- Then the translucents, and the flares at draws 719-761: 43 draws, all with dc 00700770 (no Z test), ONE+ONE into the 7e3 scene.

So whether a flare shows depends only on the query answers. UE3 culls a primitive whose count is 0. Otherwise the
coverage sets the flare's strength. Test 18 proved the strength part: with every query answered 1, the cave-exit
glow disappeared (ESTADO_LP3 "TESTE 18 (prova)"). The flare's strength travels in its UP vertex data (TEXCOORD1/2, read by
E5C7 `r1.www*r1.xyz*(1-r2.y)` and 2798 `r1.w*r2.w`). The drawlog does not log that data (vfetch 0 bytes).

### 1.2 The flares are drawn whatever the occlusion (M, flares22.txt)
| capture | scene | query boxes / frame | flare draws / frame (per PS) |
|---|---|---|---|
| 216, 217, 218 | rig with lamps in the fog | 50-62 | 43 (E5C7 25, CC1F 4, **2798 14**) in all 12 frames |
| 220 / 221 | rig cutscene, seen from behind / close | 45-54 / 28-31 | 19 / 13 (2798 6 / 4) |
| 225, 226, 228 | cave, **player's back to the camera** (head lamp facing away) | 46-66 | **47 (2798 14)** in all 12 frames |
| 227 | close to the light hole | 2-3 | 0 |
| 206, 207, 222, 224 | fires and explosion | 48-81 | 4-9 (E5C7 + **A582** full-screen element) |

In 225-228 the head-lamp source sits in front of the character's head while the camera is behind it. The full veil set
(8-13 × 2798 at 370-500 k px each, profile 03:05:59-03:08:41) is still drawn every frame. The contrast crop of 228
(visual-t22/crop.py) shows a grainy pink glow above the head. **That is the user's "light through the character".**

### 1.3 What the game was answered (M, occsum22.txt, occ_census22.txt)
Burst answers (4 frames each; the `[LP3 occlusion] burst` lines):

| capture | answers | real | stale (≤2 frames) | stale after the wait ran out (any age) | answered 1 (occluded) | fallback 1000 |
|---|---|---|---|---|---|---|
| 216 | 161 | **0** | 157 | 4 | 79 | 0 |
| 217 | 166 | **0** | 146 | 20 | 85 | 0 |
| 218 | 179 | **0** | 151 | 25 | 82 | 3 |
| 220 | 206 | 0 | 152 | 42 | 47 | 12 |
| 224 | 211 | 0 | 193 | 6 | 38 | 12 |
| 225 / 226 / 228 | 147 / 159 / 173 | 0 | 70 / 41 / 53 | 71 / **112** / **114** | 42 / 58 / 54 | 6 each |
| 214 (outdoors, no flares) | 261 | 76 (60 of them 0) | 183 | 2 | 168 | 0 |

10 s census, flare-heavy windows 03:04:37-03:08:38:
- 0-1 149 real answers per 10 s, out of 5 000-17 000.
- 4 000-15 000 stale answers per 10 s, of which 2 000-11 500 "after the wait ran out".
- The wait histogram puts almost every wait in "ran out", with the END already marked. The GPU is 2+ frames behind (`kFramesInFlight = 2`, video.h:28). So every count arrives through `HarvestLocked` at an age of at least 3 frames.
- Address stability ("consecutive real answers of one address within 2x") is **43-62 %** in 03:04:37-03:07:18, against 85-95 % in 03:00:52-03:02:23.

Mechanism (code, occlusion.cpp):
- `Answer` :695 answers the address's previous count when it is ≤2 frames old. When the allowance is empty, the wait at :704-708 ends at once, and the answer is `prev_answer` of **any age**.
- The record is keyed by the query **address** (`g_records`, :160). UE3 releases its queries to a pool after reading them and allocates them again the next frame, in visiting order.
- So:
  1. a covered lamp is shown at its last visible strength until a fresh 0 is harvested (3-4 frames, about 120-170 ms at 25 fps);
  2. whenever the pool hands the lamp an address that last served a visible primitive, the lamp gets that primitive's count. Nothing ever checks that the count belongs to the same primitive.
- The low stability in exactly the lamp windows fits (2).
- `lp3_renut_occlusion_min = 1` makes sure even a correct 0 never removes the draw.

What is not proven: which answer each lamp got. The 53 boxes and the answers are not linked in the log (I1).

### 1.4 Queries with no draw answered "visible" (M)
These `why no host draw` answers repeat for the same address in every frame of a burst:
- 4402B980, 4402F210, 44032EC0, 440334F0 and 440342B0 in all 12 frames of 208-210;
- 2-3 addresses in each of 212, 213, 220, 221, 224, 225-228.

They come from occlusion.cpp:541-543: the game queued no draw between BEGIN and END (`g_queued == 0`, counted at
queued.cpp:740), so `why = kNoDraw`. `Answer` then returns `FallbackSamples()` = 1000 (:767-769). On the console a query
with no draw counts **0**. 300-8 400 such answers per 10 s (e.g. 03:02:43: 8 418).

## 2. Performance, t22 against t21 (same parsers; cmp21_22.txt, cls22.txt, win22.txt)

| gameplay windows (GPU > 20 ms) | t21 | t22 |
|---|---|---|
| windows | 38 | 53 |
| fps mean | 24.8 | **26.4** |
| windows below 22 fps | 11 | **5** (one is the 02:58:52 load, 7.8 fps) |
| GPU per frame, mean | 38.4 ms | **33.8 ms** |
| render thread | 10.5 ms | 9.4 ms |
| occlusion wait per 10 s | 1785 ms | 1648 ms |
| base / prepass | 7.5 / 2.1 | 7.9 / 2.2 |
| dynamic lights (max) | 4.4 (13.8) | 2.4 (6.0) |
| shadow depth + projection + save/restore | 7.4 | 5.5 |
| **lens flares mean (max)** | 2.5 (11.3) | **2.4 (10.0)** |
| particles (max) | 1.7 (7.1) | 1.9 (7.1) |
| post + resolves | 7.4 | 7.8 (+0.3 ms from the fixed16 resolves, which are now always drawn) |

- The route was different (start area, caves, the rig cutscene, the lava cave), so this is not like-for-like. The
  t22 code changes touch only post (+0.3 ms).
- The slow t22 windows:
  - 03:04:37: 20.7 fps, GPU 42 ms. Shadowed lights 8.5, flares 4.7, lights 4.5.
  - 03:06:47: 18.8 fps, GPU 51 ms. Shadowed 9.5, base 9.1, **flares 7.6**, lights 4.3.
- **Flares** (detail.py): 2798DBD4 still dominates.

  | window | flare ms | 2798DBD4 draws / frame | k px / draw | scene |
  |---|---|---|---|---|
  | 03:03:17 | **10.0** | 11.7 | 413 | rig cutscene |
  | 03:05:59 | **9.4** | 13.1 | 403 | cave, head lamp |
  | 03:06:50 | 7.6 | 7.8 | 499 | cave, head lamp |
  | 03:08:11 | 7.1 | 10.7 | 368 | cave, head lamp |
  | 03:08:41 | 7.4 | 10.2 | 384 | cave, head lamp |

  All at 1.64 ns/px, as in t21. Most of those veils belong to lamps facing away from the camera or covered (sec. 1.2).
- `[LP3 stall]`: one, at 03:01:33 (a pipeline build). No fixed16 or mixed-units warnings.

## 3. White-out check (d) (M, probes22.txt, ratio4.txt)

| check (whiteout-t21 §6) | expected | t21 | t22 | |
|---|---|---|---|---|
| 44823BC0 alpha max (3A34 CoC weight) | above 1/32, up to 0.25 | 0.03125 | 0.065-0.25 | pass |
| 44823AC0 alpha (sharpness) | 0..1, not pinned | 0.03125 everywhere | 0.28-0.88 with DOF, **1.0** without | pass |
| AC0 texels > 1 | 0 | up to 1151 | 0 | pass |
| B80 bloom mean, outdoors | 0.01-0.05 | 0.18-0.34 | 0.0135-0.0296 (206, 214-218); 0.0002-0.002 elsewhere | pass |
| `[LP3]` fixed16 / mixed units / fallback-resolve warnings | none | — | none | pass |
| **AC0/B00 ≤ 0.25 (x ≤ 1)** | x ≤ 1 | 2.0-8.6 | **1.41-3.39** (no-DOF bursts exactly 1.00) | **fail** |

Frames:
- 206 and 214-218 are no longer white. The sky still shows a pale blue haze over the background, and the
  characters/objects are readable.
- 211 (close-up) and 220/221 (rig cutscene) are the most blurred. They have the highest x (2.6-3.4).

**The remaining amplification (B2):**
- B0A2 averages, per pixel, the blur colour `BC0.rgb / BC0.a` and the sharp colour (B00).
- 3A34 writes `(avg4(B00).rgb * W/4, W/4)` (ps_3A34F86A69F1CAB5.glsl:942-987), so BC0.rgb / BC0.a should equal its source colour.
- Measured over the probe rows of each capture, BC0.rgb / BC0.a against B00.rgb:
  - **3.6-4.0x** outdoors (206, 207, 211, 214-218, 220);
  - 4.7-5.0x in the cave (208-210, 221);
  - 3.2-3.4x in 222.
  - It is the same factor on r, g and b. A scalar of about 4 between 3A34's colour and its weight, or a ×4 on the B00 fetch inside 3A34 only.
- B0A2's own fetch of B00 is unscaled: x = 1.00 exactly whenever W = 0.
- Two possible causes. Neither is found yet (I4):
  - a fetch exponent of +2 on 3A34's fetch constant (header/device mismatch, as the `[flash] ... dword3 00000D10/00004D10` lines show for 44823E40);
  - a missing ×1/4 on the console side.
- The probe rows of B00 (16 of 270) and BC0 (16 of 180) are not the same screen area, but a 4x colour change in the sky is not plausible.

## 4. Fixes (file:line, expected effect)

### F1. A query the game drew nothing for counts 0 (small, exact)
- **Where:** occlusion.cpp:541-543.
- **Change:** keep the game-side case apart from the render-side case:
  ```cpp
  // The game queued no draw for it: the console's count is 0 (no pixel can pass).
  if (r.why == kReal && g_queued.load(std::memory_order_relaxed) == 0)
    r.why = kGameNoDraw;  // new Why
  ```
- In `Answer` (:667-688), treat `kGameNoDraw` as a real count of 0:
  - answer `GuestPixels(0, ...)` (= `lp3_renut_occlusion_min`);
  - real = true;
  - do not store it in prev_*.
- The render-side `kNoDraw` (EndMarkLocked :420-423: draws dropped on the host) keeps the 1000 fallback.
- **Expected:** the 1-6 persistent "visible" answers per frame become 1 (sec. 1.4). Any glow they drive fades as it does on the console.
- **Risk:** none while min = 1, because nothing is culled.

### F2. Stale counts only from the same primitive (medium)
- **Where:**
  - the game thread at `QueueCapture` (queued.cpp:739-740), while `g_counting`;
  - `Record` (occlusion.cpp:113-135);
  - the stale branches of `Answer` (:695, :704-708).
- **Change:**
  - **Box signature:** hash the first draw's 36 UP vertices into a box signature. Use the extents (max − min per axis, rounded to 1 %), which stay the same while the lamp moves, plus the vertex count.
  - **Map:** keep a small map `signature → {count, frame}` next to `g_records`. Fill it where prev_* is filled: `HarvestLocked` :288-291, Issue :492-495 and Answer :673-676.
  - **Stale answers:** answer the signature's count, not the address's.
  - **Mismatch:** when the address's prev belongs to another signature, do not use it.
- **Expected:**
  - a lamp is never answered another object's count;
  - the "through the robot" cases that come from pooled addresses go away;
  - address stability is no longer an issue.
- **Risk:** a hash per query on the game thread (36 vertices, cheap). Two boxes of equal size share counts. The 1 % rounding plus the box centre rounded to a coarse grid (for example 1 m) would separate them.

### F3. "Stale of any age" capped at 4 frames (small)
- **Where:** occlusion.cpp:704-708.
- **Change:** answer `prev_answer` only when `g_frames - prev_frame <= 4`. Otherwise answer `GuestPixels(0, ...)` (the floor, 1), not the old count.
- With kFramesInFlight = 2, a count is 3 frames old at best when the GPU is the limit, so 4 keeps the usable ones.
- **Expected:** a lamp that is covered or turned away loses its glow within about 4 frames, not "at all times". Sources newly in view stay dim for up to about 4 frames.

### F4. The console's culling, `lp3_renut_occlusion_min = 0` (toml, after F2/F3)
- With answers belonging to the right object and no more than 4 frames old, real zeros cull covered sources and meshes, as on the console.
- **Expected:** flare draws disappear while their source is covered:
  - −6…−9 ms in the head-lamp windows (03:05:59 9.4 ms, 03:06:50 7.6, 03:08:11 7.1, 03:08:41 7.4) whenever the head covers the lamp;
  - up to −10 ms in the rig scenes when the lamps are turned away;
  - fewer meshes drawn wherever real zeros are frequent (60-80 % of real answers are 0 in caves, sec. 1.3).
- **Risk:**
  - Objects that come into view stay culled until a fresh nonzero count arrives (3-4 frames), so pop-in when turning.
  - Keep min = 1 if pop-in shows on meshes. A host-side alternative that gives the same fps without culling meshes is I2's "skip zero-intensity flare draws".

### Not recommended
- `lp3_renut_occlusion_stale = false` with long waits: test 20 cost about 22.7 ms a frame.
- `lp3_renut_query_samples = 1` alone: every flare fades, visible ones too (test 18).

## 5. Tests and instrumentation

### Toml A/Bs (no build; `/switch/lp3-nx/lp3.toml`, same route: rig cutscene, the cave walking away from the camera)
1. `lp3_renut_query_samples = 1` (everything else as in t22).
   - It changes only the 1000 fallbacks (A3), because with stale on they are the only fallback answers here.
   - If a glow that never fades (cave 208-210, explosions in 224) goes away, A3/F1 is confirmed.
2. `lp3_renut_diag_skip_ps = "2798DBD4B60CF4EE"`.
   - The mesh overlay (B1): if it is gone, B1 is confirmed.
   - The fps in the head-lamp and rig windows: expect −6…−10 ms.
   - If the user cannot see the veil missing, this skip is the cheapest real fps fix.
3. `lp3_renut_occlusion_min = 0` for one short stretch: through-the-character glow and fps against pop-in. It is diagnostic only until F2/F3 are in.

### Instrumentation (one build, drawlog bursts only)
- **I1, query ↔ box ↔ flare.**
  - In `Lp3NoteQueryDrawLocked` (draw.cpp:2341-2346), add `query {g_open.query:08X} issue {g_open.issue}` to the box draw's drawlog line, plus the first vertex of the box (world position, from the UP vertex data).
  - For each VS 073F81F1 draw, log the first vertex's POSITION0 (the source position), TEXCOORD1 and TEXCOORD2 (colour and intensity) at `FlushDeferredVertices` (queued.cpp:1211).
  - In the burst answer line (occlusion.cpp:759), add `prev_frame` age, the issue the count came from, and (with F2) the signature match.
  - This ties each lamp to its query and its answer.
- **I2.** With I1's intensity, count flare draws whose intensity × c3.x < 1/255. If they are the majority of the 2798 veils, skipping them is exact and gives the F4 fps with no culling risk.
- **I3.** Census line: stale answers by age (3, 4, 5-8, >8 frames), and stale answers whose address changed signature (needs F2's hash).
- **I4, the DOF ×4 (B2).**
  - Extend the value probe to read the same normalised rows of 44823B00 and 44823BC0. Also give BC0's mean of rgb/a over texels with a > 0.01.
  - Log the device fetch constant dword3 (exp_adjust) of each texture slot of 3A34F86A and B0A2CA1F in its drawlog line. The current `exp 0` is the texture header's.
  - If 3A34's fetch of B00 has exp +2, the ×4 is the host honouring a fetch exponent the console applies to a different format path. Compare with how `[flash]` handles 44823E40.
