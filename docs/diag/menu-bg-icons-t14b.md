# LP3 test 14b: main menu without background, button icons missing in prompts

Read-only investigation. Logs: diagnostico/logs-teste14b-2026-11-25/logs/lp3_001.log (NUL-stripped copy read; line
numbers below are of that file and match the original), t14 and t13 logs for comparison. Nothing built.
M = measured (log, GPU counters, shader text, microcode), G = guessed/inferred.

## A. Main menu: only text over black

### What the menu frame really draws (frame 892, L933-1052; frame 692, L618-~775 has the same scene plus a 256x256 pass)
1. clear flags 30 of BBCA0270/BBCAB1F0 (L933). Flags: 0xF = colour, 0x30 = depth+stencil (ClearTargets,
   render/draw.cpp:15586-15599). So this is a depth/stencil clear only. Same for the "flags 30" before the scene resolve
   (L1009): it does not touch any colour view, the ClearTargets colour-alias loop / lp3_renut_clear_spares_7e3_alias is
   not involved. Gameplay frames (t13 L1553) have the same clear 30 right before the same resolve and show a picture. (M)
2. draws 0-25: depth prepass, 26 quads, VS B2D63EF2, no PS, dc 00700766. (M)
3. draws 26-51, into the 7e3 target BBCAB2F0, same depth, dc 00700766, opaque blend 00010001:
   5 x PS 8438D9B4 (128x128 DXT1, hash 82BD7806), 1 x PS 218643B3 (1024x1024 DXT1 448554C0, hash 15A32935),
   20 x PS E2A0810A (no texture). The base-pass quad counts match the prepass set one to one (26 = 5+1+20). (M)
4. depth resolve, depth downsample (070E755B), 4 "skipped inert draw" (vs 4491C400, ps 0, dc 00700762, colour mask 0 =
   occlusion boxes; queries are answered "1000 passed" by the GetData hook, L234-237), 2 additive draws PS 40F80A8F
   (14700 + 12 indices: snow particles; slots 128x128 DXT1 + 1024x720 BBCAB070 x2). (M)
5. scene resolve BBCAB370 -> 44813E40, post chain, tonemap 4D44F6C8, copy C77695D3, then GFx: line strips PS 70727E6D
   (no texture) and text batches PS 315CBA12 (glyph cache 44813700, fmt 2 1024x1024, CPU-written, re-hashed). (M)

Depth control 00700766: bit1 Z enable, bit2 Z write, ZFUNC (bits 4-6) = 6 = GEQUAL, stencil off. Reversed Z with a
0.0 clear: correct, nothing is rejected by the func itself. 00700762 = same without Z write (particles, lights);
00700770 = Z off (GFx). (M)

### The decisive measurement: GPU pixel counters (renut_gpu_profile_counters, menu window, L1979-2006, 21:26:42, 31 frames)
| PS | draws/frame | pixels shaded/frame |
|---|---|---|
| E2A0810A (black, see below) | 40 (20 main + 20 in the 256x256 pass) | 0.987 M (= 0.922 M main, i.e. all of 1280x720, + 0.066 M) |
| 218643B3 (1024x1024 picture) | 1 | 0.000 M (zcull 1240 9624: rasterised, all rejected) |
| 8438D9B4 (128x128 sprites) | 5 | 0.000 M (zcull 0: never rasterised, off-screen) |
| 40F80A8F (snow, additive) | 3 | 0.000 M (zcull 31281: all rejected) |
| 315CBA12 (GFx text) | 9 | 0.031 M |
Same picture in every profile window of the menu (L1091.., L1378.., L1978..). (M)

So in the 3D scene the game submits, 20 opaque panels cover 100 % of the screen and are the nearest surface
everywhere; the picture quad and the snow are entirely behind them.

### Is the depth test wrong? Probably not (M for the code, G for the conclusion)
- Prepass VS B2D63EF2 and the panels' VS 3CF1761A build clip z with the same expression tree; the picture's VS
  6665E268 computes gl_Position from the same tree too (`_252/_261` = B2D63EF2's `_113/_143`), all with
  `invariant gl_Position` and the same epilogue (g_sasrtVsEpi, v[94]). So prepass and base pass agree per quad.
- Base-pass opaque draws with this dc work in every gameplay frame (t13 frame 1591: ~45 prepass + ~40 base draws).
- The 7e3 carry is fine (test 13: "7e3 preferred" in the menu windows) and the composite is fine: in test 14 (broken LUT)
  the menu came out uniformly green (captura_104), i.e. the scene texture is uniform = the black panel wall.

### The panels are black by construction (M: shader text and Xenos microcode)
ps_E2A0810AED3DB770.glsl: out = (0, 0, 0, a) with a = (TEXCOORD5.w > c3.x) * (c3.y != 0). Decoded the microcode
(out/renut_shader_dump/ps_e2a0810aed3db770.bin, ALLOC + EXEC_END of 4 ALU ops): oC0.yz = SETGT(-|r0.x|, c255.x) (the
compiler's literal 0), oC0.w = SETNE(r0.x), oC0.x never written. The translation is faithful: an unlit base pass
(no light map, no emissive) of a lit material. On the console these panels can only get colour from additive light
passes, and the menu frames have none (gameplay frames have ~20 additive dc 00700762 mesh passes, t13 frame 1591).
218643B3 = tex.rgb^2 * c0.x and 8438D9B4 = tex.rgb * c0.x (emissive, unlit); 40F80A8F samples 3 textures. No output
multiplied by a zero alpha in these shaders.

### Other checks asked for
- 1024x720 BBCAB070 (fmt 6, "resolve"): read by 40F80A8F and by 8737CA74 only; no resolve writes it in any logged frame
  (grep: only slot lines, plus "[trace] sample resolved BBCAB070" in t13). Not the background. (M)
- Bink: only startup/AutoSave/Loading movies opened (the cyan spinner of captura_111 is AutoSave_PTB.bik). (M)
- Textures.tfc / not uploaded: no "not uploaded" slot in any menu frame; all menu textures have guest hashes; the only
  hash 0 is the stacked LUT 44813D00 (copied from the resolve, test 11 fix). No "unsupported" line. (M)
- The 256x256 pass (frames 692/792/1192+): the 20 panels + 1 particle into BBCAB2F0, resolve 44813E40 (0,0)-(256,256),
  F214EC8A -> BBCAAF70. BBCAAF70 is never sampled by any draw (all 14 frames, and test 13). (M)

### Root cause (ranked; G)
1. (~55 %) The visible menu background on the console is not the 3D scene but GFx image content (backdrop/logo/a
   render-to-texture shown inside the movie), and **no GFx image is ever drawn** (same failure as B). Evidence: in all
   14 sampled menu frames (and the 6 gameplay frames of t13) GFx issues only text batches (315CBA12, glyph cache) and
   solid line strips (70727E6D); not one bitmap/image draw. The image strings are in the executable:
   `UGFxMoviePlayerexecSetExternalTexture` (guest 0x82138AD8, UE3 render target -> movie image),
   `UTextureRenderTarget2DexecCreate`; the 256x256 render-to-texture BBCAAF70 is produced every few frames and
   consumed by nothing, exactly what a SetExternalTexture image that GFx refuses would look like. The title screen also
   lacks the LP3 logo (captura_104 only has START and the copyright text). LPFRONTEND_CONTENT_SF.xxx (the Scaleform
   content package) is 6.3 MB compressed: image-heavy.
2. (~25 %) The panels are meant to be lit by dynamic lights that the game does not submit in the menu (a game-side
   visibility decision; the occlusion boxes are skipped as inert but answered by the GetData hook, so this is less
   likely to be the emulator).
3. (~20 %) Wrong panel transforms/constants (the panels should not cover the camera). Not supported by anything
   measured; the constant paths are shared with gameplay.

## B. Tutorial prompts: gap where the button icon should be

- LP3 builds prompts with GFx image substitution: `USPGFxMoviePlayerexecSetImageSubstitutions` (guest 0x821CD2CC),
  the AS2 `setImageSubstitutions` errors, `img://` (0x822A0844) and
  `Could not load user image "%s" - GFxImageLoader failed or not specified` (0x8229A540) are in the image. A
  substituted image keeps its reserved width in the line even when its texture is not created: the gap. (M strings, G
  mechanism)
- Test 13 prompt frames 1791/1991/2191/2391 (menu-input-t13.md): after the copy C77695D3 the only UI draw is one
  768-vertex text batch; no second draw, no dropped draw at captura_091. Test 14b: no "[flash] made from guest memory",
  no "not uploaded", no "unsupported" line; "first texture" formats in all three runs are only 2, 6 (LUT 16x16), 18, 20
  (L117, 272, 298, 1056). (M)
- Root cause (same as A.1, ~65 %): GFx's image path (UE3 texture -> Scaleform texture, used by image substitution,
  img:// and SetExternalTexture) fails on the CPU side, so Scaleform never submits the image batch. Candidate emulator
  sides (G): the D3D getters Scaleform's texture wrapper calls on a UE3 texture (Get2DSurfaceDesc/HeaderFormat,
  GetLevelCount, GetSurfaceLevel, LockRect: d3d/hooks/resource.cpp:1717-1748, mapped by signature from Katamari)
  returning a format/size Scaleform's format table rejects; or the image never resolved by the UE3 loader. Not
  settled by any log line we have: Scaleform's own log (the 0x8229A540 message) is not routed to our log.
- Lower (~20 %): the icon is a glyph of an icon font drawn inside the text batch with an empty cell (test 13's (i)).
  The texture-slot drawlog of a prompt frame separates the two at once.

## Next test (toml only, same NRO). Cvar names verified; defaults in brackets.
```
banjo_renut_diag_draw_log_s = 92          # [0]  render/draw.cpp:105
banjo_renut_diag_draw_log_until_s = 125   # [0]  render/draw.cpp:109
banjo_renut_diag_draw_log_every = 60      # [6]  render/draw.cpp:112
renut_gpu_profile = 10.0                  # keep (gpu_profile.cpp:26)
renut_gpu_profile_counters = true         # keep [false] (gpu_profile.cpp:31): the pixel counters above
```
The window counts from the first draw (DrawLogFrameLocked, draw.cpp:10242): in 14b the first draw was ~21:25:55.1,
captura_113 at +103.8 s and captura_114 at +118.1 s, so 92-125 s covers the first prompts at ~1 logged frame / 2 s
(~15 gameplay frames, ~1500 lines each). Take an L3+R3 capture while the prompt shows.
Read: in a prompt frame, everything after `PS C77695D3` (copy). Expected if A.1/B holds: only 315CBA12 batches with
`tex slot 0: <glyph cache> fmt 2 1024x1024 guest hash ...` and 70727E6D lines, no draw with an fmt 6/18/20 image.
If instead a second UI draw appears with an image texture ("not uploaded", a hash, or a resolve), the image IS
submitted and the problem is its texture content (then show it with banjo_renut_diag_show_texture; note that header
VAs move between runs: 448554C0 in 14b was 448854C0 in 14, the base page 12CFE000 is stable).
Optional separate A/B for A.2 (one run each, menu only): `sasrt_gpu_skip_inert_draws = false` [true]
(sasrt_gpu_round.cpp:11): if the menu gets lit panels or new additive mesh passes appear in the profile, the inert skip
of the 4 occlusion boxes was the cause.

## Patch
None proposed: not confident of a fix. The useful next build step is diagnostic: route Scaleform's log to ours. Find
the function(s) referencing the format string at guest 0x8229A540 (lis 0x822A / addi -0x5AC0) and their common log
sink (GFx Log::LogMessageVarg), and hook that sink with a limited `[LP3 gfx]` line (first 32 messages, behind a key
`lp3_renut_gfx_log`, default on). A "Could not load user image" or setImageSubstitutions failure line during the menu
or a prompt names the image and confirms A.1/B; then the GFx texture-creation path (and the D3D getters it calls) is
the place to fix.
