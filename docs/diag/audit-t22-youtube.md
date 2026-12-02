# LP3 test 22 against the YouTube references: full visual audit (read-only, 2026-11-27)

Nothing was built, edited or committed. This audit reuses visual-t22.md, whiteout-t21.md, perf-t21-heavy.md and lights-t20.md
and does not repeat their work. It compares every reference picture with our closest frame, lists every visible
difference, and ties each one to the logs.

- **Ref N** = the user's reference `images\N.png` (YouTube). **L22** = `trabalho\diagnostico\logs-teste22`. "cap NNN" =
  `L22\lp3_diag\quadros\captura_NNN.bmp` (lossless 1280x720). "album HHMMSS" = `L22\album\20261127HHMMSS00-*.jpg` (the
  Switch's own JPEG screenshot).
- Capture times: 206 02:58:51, 207 02:59:25, 208-210 03:00:00-08, 211 03:00:49, 212/213 03:01:29/32, 214/215 03:02:19/22,
  216-218 03:03:04-11, 219 03:03:30 (black, 960x540), 220 03:04:33, 221 03:04:51, 222 03:05:14, 223 03:06:27,
  224 03:06:37, 225-228 03:08:07-29.
- Labels: **M** = measured, **G** = inferred. "VT22 A1" etc. = finding A1 of visual-t22.md.
- New script: `diagnostico\visual-t22\phase4.py` -> `phase4_t22.txt` (README updated).

## 0. Read this first

1. **The references are the PC version, not the Xbox 360.** Ref 12 shows "USE (Mouse) TO CONTROL PLAYER CAMERA". PC settings
   (resolution, anti-aliasing, shadow resolution, lens-flare and DOF quality) can differ from the 360, which is what the
   port runs. Sharpness, aliasing and shadow detail differences are expected. Brightness, glow and occlusion
   differences are still meaningful, because those come from the same game logic.
2. Our picture is rendered at **960x540** (handheld, `banjo_renut_render_height_handheld = 540`) and upscaled
   bilinearly to 1280x720. SMAA is off (`banjo_renut_smaa = false`). The log says so: "internal resolution (handheld
   fixed 540 ... bilinear upscale, not exact)", lp3_001.3.log.
3. No test-22 frame exists for refs 9-10, 14-19 (the exact head-lamp cave), 20 and 27-31. Section 1 gives the closest
   frame (t21 or another t22 spot) or says "none". Those scenes are the first thing to capture in test 23 (sec. 5).
4. **Test 23 runs with `empty_zero = false`** (ESTADO_LP3, 04:30). So VT22 F1 is **off**: queries the game drew nothing
   for are still answered 1000 ("fully visible"). Test 23 will not fix whatever those answers drive (sec. 2, N5).

## 1. Reference -> our frame -> every visible difference

Class: **K** = known, explained in an earlier report (which one, and whether test 23 should fix it). **N** = new in this
audit (sec. 2). **U** = unexplained (sec. 4 says how to settle it). **D** = by design or a port setting, not a bug.
**OK** = matches.

| Ref | Our frame | Visible differences (ours vs reference) | Class / evidence |
|---|---|---|---|
| 8 | - | Not a game picture (a terminal line). | - |
| 9, 10 | none in t22. t21 198/199 were the worst white-outs | Cannot be compared in t22. In t21 the whole sky was white. | **U**: capture the Gale cutscene in t23. Expect it to be like 220 (DOF x≈3, VT22 B2) |
| 11, 12 | cap 206 | (a) Sky and fog lighter, lower contrast; distant rocks fainter. (b) The fires have white-hot cores and a wider warm halo. Ref 11 has orange flames. (c) Ref 12's red glow cloud over the crash centre is weaker and spread wider in ours. (d) Edges more aliased, textures softer. | (a,b) **K**: VT22 B2, DOF out-of-focus brightening, x = 2.09 in 206 (probes22.txt). Out-of-focus fire is brightened, so it saturates to white. Not addressed by t23. (c) **K**: VT22 C1, 4 A582 full-screen flare elements a frame (flares22.txt 2074). t23 partly. (d) **D**: 960x540, no SMAA |
| 13 | cap 207 | (a) **A pink/magenta cast over the whole frame**: the snow far from the fire is lit pink. In ref 13 only the area next to the fire is orange. (b) Fire core whiter. (c) Overall lighter. Rock shapes, cast shadows and composition match. | (a) **K**: VT22 C1 (2 A582 full-screen elements a frame in 207). Their strength comes from stale/pooled answers (VT22 A2). t23's by-box stale answers and 4-frame cap should reduce it. (b,c) **K**: B2, x = 1.47 |
| 14, 15 | t22: none at this spot. Closest: cap 208-210 (another ice cave), t21 203 | 208/210 show a bluish-white glow on the character's head and shoulder. Ref 14/15 show the character dark, with only the suit LEDs lit. | **K**: VT22 A3. 5 query addresses with no draw are answered 1000 in **every** frame of 208-210, plus a head-lamp flare set (E5C7 x3, A582, FA74, 2798) each frame. **Not fixed by t23** (empty_zero=false, N5) |
| 16-19 | same as 14/15 | In the original the head lamp is a small point with a faint, short-lived blue halo ("very light, fades fast"). Ours keeps a strong halo whenever the lamp is in view or behind the head. | **K**: VT22 A1/A2/A3. The A1/A2 part should improve in t23 (min=0 culls real zeros; 4-frame cap). The A3 part stays (N5). B2 adds x1.41 in 208-210 |
| 20 | none in t22 (t21 204 was white) | - | **U**: capture in t23 |
| 21 | cap 211 | (a) Whole frame much paler and bluer. (b) **The near character is washed with the fog colour and partly see-through, with a dotted, stair-stepped outline.** In ref 21 he is blurred but dark. (c) Background over-blurred. (d) Snow particles match. | (a,c) **K**: B2, x = 2.63. (b) **N4**: a near-field ghost from the half-res DOF image. 211 has **no** near-field DOF pass (07DEB2C3 absent from frame 5500), so it comes from B0A2 + the tonemap |
| 22 | cap 214 | Close. (a) Fire core whiter, halo larger. (b) Sky a little paler and hazier. (c) The far creature silhouette is softer. | (a,b) **K**: B2, x = 2.41. **No flare draws in 214** (flares22.txt 7955), so the fire glow here is DOF, not flares |
| 23 | cap 215 | **Much hazier.** The giant creature that dominates ref 23 is barely visible; foreground snow is pale. | **K**: B2, x = 2.31. Also the mist pass (5EEAA7F5 x4 + F5FFDD9F) runs in this scene (whiteout-t21 H3, small). No flares. Not addressed by t23 |
| 24 | album 030225 | Hazy blue-white; creatures in the background barely visible; fire pink-white; the near snow pipe is blown out. Ref 24 has crisp dark creatures. | **K**: B2 (215 three seconds earlier: x = 2.31) |
| 25 | cap 216 | (a) Lamps larger and brighter. (b) **A rainbow-coloured lens-flare ring (arc) across the left half** (crop of 216). Not in ref 25. (c) The rig body is washed out; the picture is lighter overall. (d) Light shafts present in both. | (a,c) **K**: VT22 A1/A2 (43 flare draws, 14 of them 2798 screen-sized veils, every frame) plus B2 x = 2.45. t23 should help where lamps are covered. (b) **K** (not named before): the ring is element CC1F6CE6 (4 draws a frame). Same strength source as A2 |
| 26 | cap 217, 218 | (a) **The two front lamps merge into one big glow**; in ref 26 they are two small points. (b) The rig is flat bright blue-white; ref 26 shows its details and contrast. (c) Lighter overall. (d) Volumetric shaft at the top right: present in both. | **K**: A1/A2 + B2 (x = 2.50/2.55). The 14 additive screen-sized 2798 veils a frame lift the whole picture: G, their intensity is not logged (VT22 I1) |
| 27 | none | User: "the overlap is almost invisible" in the original. | **K**: A1/A2 (lamp glow over the rig's own body). **U** until captured. t23 should help |
| 28 | none | User: when the rig turns away, no light at all in the original. | **K**: A1/A2. With min=0 and fresh zeros, t23 should cull |
| 29 | none | User: a side lamp that is faint in the original is strong all the time in ours, in fog. | **K**: A2 (stale or pooled answers). t23's by-box key should fix it if A2 is the cause |
| 30, 31 | none | User: the head lamp and rig lamps show through the character and the rig in ours. Original: only when unobstructed. | **K**: A1 (min=1 never culls) + A2. Measured in 225/226/228: 47 flare draws a frame while the head lamp faces away (VT22 sec. 1.2). t23 should fix it |
| 32 | closest: album 030454, cap 221 (different shots) | Album 030454: the near rig lamp becomes a huge white blob over a third of the screen. 221: a large white glow under the rig. Ref 32: very close lamps are bright, but compact. | 221: flare strengths are low (c3.x 0.014-0.12, flares22.txt), and x = 3.39, so the white mass is mostly **B2** (out-of-focus brightening of the lit fog), not flares. Album 030454: no drawlog (**U**) |
| 33 | album 030435, cap 220 | (a) **The rig's four lamps show through its body.** The rig walks away from the camera; ref 33 shows no lamp glow at all. (b) **A white hot-spot in the clouds at the upper right**; ref 33 only has a lighter cloud area. (c) Lower contrast, softer sky and rocks. (d) Fine fixed pattern visible in the smooth sky (N2). | (a) **K**: A1/A2 (220: 19 flare draws, 6 of them veils). t23 should fix it. (b,c) **K**: B2, x = 3.14, the highest outdoors. (d) **N2** |
| 34 | album 030439 | Close. (a) Lamps visible through the rig again. (b) Hot-spot in the sky. (c) Slightly softer. | as 33 |
| 35 | album 030501 (about 10 s earlier in the same cutscene) | **The near vehicle is replaced by a flat, fog-coloured, see-through shape with stair-stepped, dotted edges**; its red tail lights are faint smudges. In ref 35 the vehicle is a black silhouette with bright red lights. | **N4** (same artefact as 211, stronger). No drawlog at 03:05:01 (**U** for the exact pass) |
| 36 | cap 222, album 030513 (same subtitle line) | Very close. (a) Red tail-light glow larger; a red haze spreads over the bottom left. (b) Cave slightly lighter. (c) Faint horizontal streaks on the rock (222 crop). | (a) **K**: VT22 C1. 222 draws 2 E5C7 + **2 A582 full-screen elements** a frame for the tail lights (flares22.txt 12601). (b) B2, x = 2.09. (c) see N1 |
| 37, 38 (same image), 39 | album 030535 | (a) **A wide red horizontal glow band across the bottom** (about half the screen wide). Ref 37 has compact tail-light glows. (b) The near character on the right is blurred; ref 39 is a different moment, where he is in focus. | (a) **K**: same as 36a (A582 full-screen element on the tail lights). G, no drawlog at 03:05:35. (b) not comparable |
| 40, 41, 42 | album 030602 (same line as ref 41); t21 185 | **The rig in the cave mouth is a bright, smeared blue blur with a vertical light beam.** In ref 41/42 it is a little soft but detailed, and its lamps are not flaring. The character, floor reflections and cave walls match closely. | **K**: A1/A2 (t21 185: 47 flare draws, 7 sources, perf-t21) + B2 (185: x = 1.26 in t21). No t22 drawlog at 03:06:02. t23 should remove the flares if the lamps are covered or facing away |
| 43 | album 030618 (same line) | (a) **Lamp halos larger and the rig brighter**, with a strong light cone from the left lamp. (b) Overall brighter than ref 43 (the user's note). Composition and the rest match. | **K**: A2 (strength from stale or pooled answers) + the 14 additive 2798 veils (VT22 A1/B1). **U** for how much each one adds: needs I1/I2 of visual-t22 |
| 44, 45 (same image) | cap 224, 212, 213 | (a) 224: orange sparks and a warm wash over the floor and the character. (b) 213: the burning remains light the character's legs and the floor strongly. (c) The user says the original explosion lights only its own small area and fades fast. | (a) **K**: VT22 C1, 3 A582 full-screen elements a frame in 224. (b) **U**, and **C1 does not apply**: 212/213 have **0 flare draws**, no DOF (x = 1.00) and bloom ≈ 0 (B80 0.0005). The lit-mesh passes there (PS 64811575 etc.) carry only the cave's two directional lights (same c12/c13 in every draw). So that orange light is the effect sprites themselves (79290739 spark batches, 228614A9 x10 a frame and the other additive draws), which is game content. Their duration and brightness against the console is unmeasured |
| 46 | cap 223, 227 | Close: glowing ice holes in the ceiling with light shafts, orange embers, lava. Ours has slightly larger bloom around the holes. | **OK** (minor). 223 has no flares and no DOF (x = 1.00) |
| (no ref) | album 030806 / cap 225 | **Horizontal bright streaks on the dark rock wall** (the user's "mesh", ESTADO_LP3) | **N1** |
| (no ref) | cap 219 | Black frame at 960x540 | Capture artefact during a transition (VT22: "black frame"). No visible issue reported |

## 2. New findings (not in visual-t22.md)

### N1. The "mesh" on the dark rock (album 030806, cap 225) is bound to the geometry, so it is not the 2798 veil (M)
- ESTADO_LP3 records the user pointing at the horizontal bands on the dark rock in album 030806 as "the mesh".
- In the contrast crop of the same spot (album 030806 and cap 225, one second apart), the bands:
  - stop exactly at the rock's silhouette;
  - do not continue over the ice spike in front of the rock or onto the floor;
  - have a vertical seam at about x = 1030, where they jump, as at the boundary between two mesh pieces.
- VT22 B1 attributes the mesh to the 2798DBD4 veil, which is a screen-space tiled texture masked by a radial sprite. A
  screen-space layer would cross silhouettes and cover the character too. So **B1 does not explain this case**. The veil
  may still add a pattern near lamps.
- Candidates, in order:
  1. **Shadow banding (acne) from shadow maps rendered at 3/4 size.** The log says: "resolve destination 448238C0
     (800x688, depth) made again at 600x516" (lp3_001.3.log). The game's shadow bias and filter offsets are tuned
     for 800x688 texels. With 44 % fewer texels and the same bias, self-shadowing stripes appear on surfaces at grazing
     angles to a light. 225 has 3 shadowed lights (3 x PS 77858132). Polygon offset is honoured (`rr6_depth_bias`
     defaults to true, draw.cpp:1077-1103), so a missing depth bias is not the cause. (G, 45 %)
  2. The rock's own texture (strata). No reference shows this spot. (G, 30 %)
  3. A normal or texcoord problem on that material, such as a lost component giving one-axis streaks. The normal maps
     are signed DXT1 (fmt 18, signs 3F). (G, 25 %)
- Settle it with no build (sec. 4, T1/T2).

### N2. A fixed 4-pixel lattice over every frame, from the 960x540 -> 1280x720 bilinear upscale (M)
- phase4.py measures the gradient energy of each capture by column phase (x mod 4) and row phase (y mod 4).
- All 22 lossless t22 captures show a 9-44 % modulation in x and 12-44 % in y, with **the same phase in every capture**
  (phase4_t22.txt):
  - x mod 4 = 3 and y mod 4 = 3 are the strongest in all 22;
  - phase 1 is the weakest in 21 of the 22. It is strongest in smooth, foggy frames: 215 0.44/0.42,
  216 0.34/0.37, 218 0.32/0.33.
- The t21 captures show it too (185-189: 0.07-0.12 in x, 0.12-0.20 in y).
- A pattern fixed to the screen at a 4-pixel pitch is exactly what a 3:4 bilinear upscale produces: every 4 output pixels
  map to 3 input pixels with a repeating sharpness pattern. The original renders at the display resolution, so it has no
  such lattice.
- This is a second, separate "faint mesh". It is visible over smooth fog and sky (refs 33-39 are such scenes) and
  does not move with the camera.
- It is **D** (a cost trade-off), but the user should know it exists and how to remove it (T2).

### N3. VT22 B2's "x4" is a ratio of means, not a per-pixel measurement (M, method)
- ratio4.py divides **mean(BC0.rgb) by mean(BC0.a)** and compares that with **mean(B00.rgb)** over different probe rows.
- Per pixel, BC0 = (colour x W/4, W/4) (3A34 HLSL, lines 1934-1962, read for this audit). So mean(rgb)/mean(a) is the
  **W-weighted** mean colour, Σ colour·W / Σ W. It is dominated by the out-of-focus pixels, which are mostly the bright
  far sky and fog. The unweighted B00 mean includes the dark in-focus foreground.
- So a ratio of 3-5 can occur with **no** host bug. The spread of 3.2-5.0 also argues against a single scalar
  factor: a ×4 slip would give the same 4.00 everywhere.
- The AC0/B00 "x" column (1.4-3.4) is also a ratio of means. It is harder to explain legitimately, but it is not proof
  either.
- The pictures do show out-of-focus areas too bright (211, 214, 215, 220, 221, albums 030225, 030435). That is still
  the largest open picture problem, but **its cause is open, and its size is not measured**.
- What settles it: the t23 build adds an "rgb/a" probe (commit 06b71bff). It must be per texel (mean of rgb/a over
  texels with a > 0.01) **on the same screen rows** as B00. Also log 3A34's and B0A2's `c3`/`c4` (focus distance,
  scale, power, floor, near/far caps). Their drawlog lines carry no `ps constants` (frame 5500 draws 657/660).

### N4. Near objects out of focus become fog-coloured "ghosts" with dotted edges (M picture, G cause)
- Seen in cap 211 (the character, ref 21), album 030501 (the vehicle, ref 35) and, mildly, the near rail in album
  030535.
- In 211 the near-field DOF pass 07DEB2C3 is **not** drawn (frame 5500). Only the mist (5EEAA7F5 x4, F5FFDD9F) and the
  far DOF chain run. So the ghost comes from B0A2 + the tonemap.
- What B0A2 does (HLSL, read for this audit): the sharpness is s = 1 - W(sharp depth). The output is
  `0.25·(4·blur.rgb + s·sharp)/(4·blur.a + s)`.
  - Where s is small, the tonemap shows the half-res DOF image: `lerp(dof*4, scene/32, s)`.
  - At a near pixel, that image is a W-weighted blur. Bright far fog has W ≈ 1. If the near object's own W is small
    (a small near cap `c4.x`) while s is also small, the bright far colour dominates, and the object turns into fog.
- Whether the console does the same depends on `c4`, which is not logged. If it does not, the likely host causes are:
  - the B2 brightening;
  - the mist pass reading the wrong scene depth (BBCAB170, fmt 23) for near pixels, since its quads are drawn
    without a Z test (dc 00700770) and depend on that depth to spare near objects.
- The **dotted, stair-stepped outline** is the edge of the 640x360 DOF image. It is held at 480x270 on the host (3/4
  scale; "-> 44823AC0 480x270 host") and stretched 2.67x to the screen. The console's 2x is cleaner. The 320x180
  buffers (BC0, B80) are **not** scaled (320x180 host). This mixed scaling is harmless for the maths but explains the
  coarse edges.

### N5. Test 23 keeps VT22 A3 (the 1000 answers for empty queries) (M, config)
- ESTADO_LP3 04:30: test 23 has `occlusion_min = 0` and `empty_zero = false`, because shadow queries go through
  BeginIndexedVertices and are not seen.
- VT22 sec. 1.4 measured 5 addresses answered 1000 in every frame of 208-210 (the cave head-lamp scene), and 2-3 in 212,
  213, 220, 221, 224 and 225-228.
- So the head-lamp glow of refs 14-19 and part of the fire/explosion glow may persist in test 23, even if A1/A2 are fixed.
- If they do persist, the next step is VT22 sec. 5 A/B 1 (`lp3_renut_query_samples = 1`). It changes only the fallback
  answers.

### N6. Shadow maps at 3/4 resolution (M)
- See N1.1. Besides the possible banding, shadows are blockier and shimmer more than the reference.
- This comes from the handheld render scale. It applies to any depth target that is "made again" at the scale.

### N7. No anti-aliasing (D)
- `banjo_renut_smaa = false` (toml), with 960x540 upscaled. That gives the stair-stepped silhouettes in 225, 228 and
  album 030806 (the rock spikes).
- The PC reference is anti-aliased. The 360 used 2x MSAA in the scene (whiteout-t21 sec. 1.1).
- SMAA exists (`banjo_renut_smaa_after_ps = C77695D3`). Turning it on is a cost decision.

### N8. Flare elements not named before
- The CC1F6CE6 element is the rainbow **ring** in 216.
- The A582464A full-screen element is also attached to the **vehicle tail lights** (222, albums 030513 and 030535), not
  only to fires and explosions. That explains the red haze along the bottom of the screen.
- Both get their strength from the same answers as A2/A3.

## 3. What looks right now (progress since t21)
- The outdoor white-out is gone. 214 against ref 22 and album 030439 against ref 34 are close in tone, sky colour and
  composition. In t21 they were white.
- The caves: 222 / album 030513 against ref 36, album 030602 against ref 41 (character, floor reflections, walls), and
  223/227 against ref 46 match well in brightness, colour and detail.
- The fire scene 207 has the right shadows and geometry. Only the tint differs.
- The HUD, radar, subtitles and suit LEDs match.
- Bloom is no longer a screen-wide spreader (B80 0.0002-0.03).
- No missing geometry or wrong textures were seen in any matched pair.

## 4. Ranked open issues (impact on the picture × confidence)

| # | Issue | Refs | Impact | Confidence in cause | Fixed by t23? | Next step |
|---|---|---|---|---|---|---|
| 1 | Out-of-focus areas too bright and hazy (cutscenes, outdoors, fires turning white) | 11, 21-26, 32-34, 40-42 | very high | low: cause open, and the x4 figure is a statistic (N3) | no | Per-texel rgb/a probe on the same rows + log `c3`/`c4` of 3A34/B0A2 (N3) |
| 2 | Lamps and head lamp seen through bodies; lamps never fade | 16-19, 25-31, 33/34, 40-43 | very high | 70-90 % (VT22 A1/A2) | mostly yes | Check in t23; capture refs 27-31 |
| 3 | Near out-of-focus objects become fog ghosts with dotted edges | 21, 35 | high (cutscenes) | 40 % | no | Same probe as #1 on a near-object cutscene (the 03:05:01 vehicle line); A/B the mist: `lp3_renut_diag_skip_ps = "F5FFDD9F3503C40F"` |
| 4 | Full-screen flare elements tinting the frame (fire pink, tail-light red, explosions) | 12, 13, 36-39, 44 | medium-high | 60 % | partly (A2 yes, A3 no) | t23 check; then VT22 A/B 1 |
| 5 | Head-lamp glow in caves that never fades (A3) | 14-19 | medium | 60 % | **no** (N5) | `lp3_renut_query_samples = 1` A/B in the 208-210 cave |
| 6 | Horizontal bands on rock ("mesh") | 33-39, album 030806 | medium | 45 % shadow banding | no | T1, T2 below |
| 7 | Fixed 4-pixel lattice from the upscale | all, worst in fog | low-medium | 90 % (M) | no | T2 below |
| 8 | Global lift from 14 additive screen-sized veils | 26, 43 | medium | 50 % | yes where the lamp is covered | VT22 A/B 2 (skip 2798) |
| 9 | Explosion light on the surroundings | 44-46 | medium | **unknown**: in 212/213 it is the effect sprites, not flares or bloom | no | Captures 0.25 s apart after a kill, to compare duration with the video |
| 10 | Aliasing, blocky shadows | all | low-medium | M (settings) | no | User's cost decision: SMAA on, or handheld 720 |

### Tests that settle the new items, with no build
- **T1 (rock bands, N1):** at the album 030806 spot, `lp3_renut_diag_skip_ps = "7785813256160F7E"` (the shadow projection).
  If the bands vanish with the shadows, it is shadow banding (N1.1). If they stay, it is the material (N1.2/N1.3).
- **T2 (lattice and bands at scale 1):** play the same spots **docked**. Docked renders 720 and displays 720, so there is
  no upscale and the shadow map is not scaled. Alternatively set `banjo_renut_render_height_handheld = 720` for one short
  run.
  - If the 4-pixel lattice disappears, N2 is confirmed.
  - If the bands also disappear, they come from the 3/4 shadow map.
- **T3 (B2/N3):** in t23's probe lines, read the per-texel rgb/a column. If BC0's per-texel rgb/a equals B00 on the
  same rows, 3A34 is exact, and the haze comes from the game's own DOF settings plus the composite.
- **Capture list for t23:** the Gale cutscene (refs 9/10), the cave where the head lamp turns on (refs 14-19), the rig
  leaving / "Return to the Pod" (refs 27-31), the vehicle "Amigão..." line (ref 35), and the rig seen from the cave
  (refs 40-43). Use L3+R3 with `lp3_renut_diag_drawlog_on_capture = 4` (already in the toml).

## 5. Things the earlier reports got wrong or missed
- VT22 **B1** (the mesh = the 2798 veil) does not fit the rock bands the user pointed at. They are geometry-bound (N1).
  There is also a separate screen-fixed lattice from the upscale (N2).
- VT22 **B2**'s "3.2-5.0x" is a ratio of means of different rows and W-weighted (N3). It should not be quoted as a measured
  host factor.
- VT22 **C1** does not explain the orange light in 212/213: no flares, no DOF and no bloom there (sec. 1, refs 44/45).
- Test 23's config leaves VT22 **A3** in place (N5).
- Shadow maps run at 600x516, not 800x688 (N6). No report mentioned it.
