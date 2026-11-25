# LP3 test 11: washed-out gameplay (progressive notes)

## Log facts (logs-teste11 lp3_001.log, NULs stripped -> scratchpad main.log)
- DRAWS NOT DRAWN appears ONCE, at 05:24:33.858 (50 draws, all "no host shader"), right after the 14 "not in the shader
  cache" captures at 05:24:32-33 (after capture 083, around capture 084). No dropped draws in the menu (05:22:16-05:22:47)
  nor in gameplay captures 073-083. So missing shaders explain neither the haze, the menu background nor the icons in test 11.
- "[renut] exponent adjust: 18 binds (18 positive)" only in the 05:23:03-05:23:13 window; never again (the line prints
  whenever the counter is nonzero, banjo_renut_tuning.cpp:1671). The [flash] 44823E40 dword3 lines are frames 2505-2519
  (05:23:06.6-05:23:08.1), logged max 16 times (textures.cpp:2107-2108).
- dword3 00000D10 vs 00004D10: bit 0 num_format 0, bits 1-12 swizzle 0x688 = XYZW identity, bits 13-18 exp_adjust:
  0x4D10 -> +2 (x4), 0x0D10 -> 0. Renut applies the device constant (DeviceSwizzleOn -> fetch = device_fetch,
  textures.cpp:2113-2116) and sasrt_renut_texture_exp_adjust (default true, ultimate.cpp:178) puts it in texture_indices bits
  20-25 (draw.cpp:4545-4558). The "[renut] exponent adjust ... which Renut does not apply" text is stale (written before the
  sasrt key). Transient, load-time only: not the cause of a persistent, direction-dependent haze.

## Test 10 show_texture (44823E40 = the 7e3 scene resolved raw through the 0x36 view)
- logs-teste10 quadros_png: the scene texture itself already has the defect: some frames are a uniform grey with ghost
  (lighter, translucent) characters and rocks, e.g. captura_048: grey sky, translucent bluish character, rocks grey;
  others are fully drawn. So the haze is upstream of the composite/tonemap/LUT (44823E40 is read by the post chain).
- Measured (scratchpad px.py): the flat grey of test 10 captures 047/048/050/051/054 is 96/255 on every channel
  (54-79 % of the pixels). show_texture shows the 0x36 host image raw (present.cpp:571-587, gamma 1), and
  view_fp10_encode_ps.hlsl encodes 1.0 as 7e3 bits 384 -> 384/1023 = 0.3754 -> 95.7/255. So in the bad frames the 7e3 scene
  view holds EXACTLY 1.0 wherever nothing was drawn on top: a white clear.

## Mechanism (ranked #1): the light-attenuation clear reaches the 7e3 view; the scene restore does not
Test 10 [trace] gameplay frame 03:39:17 (tool-results byshahcwa.txt, lines 176-262), read with BindTargets printing
"targets" lazily (draw.cpp:2585-2593; ClearTargets prints "[trace] clear" and then binds, draw.cpp:15526 / 15572):
 1. clear Z+S, 272 draws into BBCA0270(8888)+depth (prepass); 322 draws into BBCAB2F0 (7e3, host RGBA16F) = base pass.
 2. resolve depth BBCAB1F0 -> BBCAB170; resolve colour BBCAB370 (0x36 raw view, host fmt 77) -> 44823E40 (scene saved).
 3. "clear F rect (0,0)-(1280,720)": a colour clear of BBCA0270 (the 8888 view over the scene's EDRAM: light attenuation);
    the two "targets: 0 draws before; now BBCAB2F0 ... depth 0" and "now BBCAB370 ... depth 0" lines right after are
    ClearTargets' alias clears (draw.cpp:15668-15686: every host target of the same view key, ColorAliasesLocked
    surfaces.cpp:1105-1145): the 7e3 host image is set to the clear colour (1,1,1,1).
 4. shadow depth 800x688 -> 448238C0; 1 draw into BBCA0270 (shadow projection); resolve BBCAB470 -> 44823DC0.
 5. "sample resolved 44823E40" + 1 draw into BBCAB370 = the game's RESTORE of the scene through the raw 0x36 view
    (Mass Effect post-chain.md pattern). On the console that rewrites the EDRAM the 7e3 view reads; in renut it only
    writes BBCAB370's own host image. No path carries 0x36 -> 7e3: blur_renut_edram_inherit (off) only takes same-EDRAM-
    format sources (surfaces.cpp:1326-1333: format 2 vs 3 -> "skipped"), banjo_renut_edram_carry is same-format/across
    frames, SyncColorViewLocked (draw.cpp:16427-16535) only encodes 7e3 -> 0x36 at a resolve.
 6. "sample resolved 44823DC0" + draws into BBCAB2F0 (7e3): the shadowed light's additive pass lands on WHITE 1.0.
 7. Later resolves through BBCAB370 -> 44823E40: SyncColorViewLocked encodes the 7e3 view (1.0 + lights) -> grey with
    ghost shapes (test 10 captura_048), which the post chain tonemaps to the beige/white haze of test 11.
Direction dependence: steps 3-6 exist only while a shadow-casting light is on screen (UE3 skips the light-attenuation
buffer otherwise); looking back (077/078) there is no clear/restore and the 7e3 view keeps the scene. Rectangles in
test 10 (part grey, part scene) = a light's scissor rect (the trace also has a partial scene resolve (736,192)-(1280,720)).
Ruled out: missing shaders (no drops before 05:24:33), exponent adjust (transient, applied), stale depth (depth hand-over
"0 lost", depth words "read stale 0" in every window), DOF/fog reading depth (the defect is already in 44823E40).

## Fix
No existing key does it (grep of every *edram*/*alias*/*clear*/*7e3* cvar in app/src).
B (minimal, LP3): in ClearTargets' alias loop (draw.cpp:15668) skip aliases whose format_word & 0x3F == 0x3F
  (a 7e3 view) when the clear came through another format; gated by a new key lp3_renut_clear_spares_7e3_alias
  (default true). The 7e3 image then keeps the pre-clear scene = exactly what the restore writes back.
A (exact, general): a decode carry 0x36 -> 0x3F (view_fp10_decode_ps.hlsl, mirror of the encode) run before a draw binds
  a 7e3 target whose 0x36 alias has write_seq newer than it, next to the two InheritEdramBeforeDrawLocked calls
  (draw.cpp:12295 and 14423); shader registered like view_fp10_encode_ps (gpu.cmake:294, video.cpp:62/83/105/351,
  video.h:203-204).

## Secondary
- "resolve of 1280x720 after a clear through another layout over its EDRAM: it reads that clear" from 05:23:28 (with the
  first 16_16_16_16_FLOAT 640x360 4x view, sample-grid resolves): vivapinata wipe (draw.cpp:16928-16956) applied while
  blur_renut_wipe_overwritten=false (default). blur-nx's documented fix: blur_renut_wipe_overwritten = true (exists,
  banjo_renut_tuning.cpp:775). Separate A/B, not the haze (the haze predates 05:23:28 and appears in test 10).

## Menu / icons
- Menu (05:22:12-05:22:42): 41-60 fps, full 3D chain (7e3 encodes 367-810 / 10 s, LUT, luminance), NO dropped draws, no
  shader captured. Mass Effect's missing GFx textured-cxform PS is not LP3's case in test 11. Test 10 menu trace (03:37:47):
  25 scene draws into 7e3, no colour clear of the 8888 view, 44823E40 encoded from the 7e3 view ("7e3 preferred" 810/810),
  so the background loss is after/around the composite; needs a menu drawlog.
- Icons: no dropped draws either; next is a drawlog of a prompt frame (Mass Effect's other cause: a UI texture at an old
  resolve destination's address read as that resolve).

## Console test (toml only; the drawlog prints clear colours: draw.cpp:16586-16594, and is honoured by the fast path)
  banjo_renut_diag_draw_log_s = 100
  banjo_renut_diag_draw_log_until_s = 170
  banjo_renut_diag_draw_log_every = 40
  banjo_renut_diag_resolve_trace = true
Washed frame, expected: "[drawlog] frame N resolve ... at BBCAB370 ... -> texture 44823E40", then
"[drawlog] frame N clear flags F (colour 1.000 1.000 1.000 1.000 ...) ...: colour at BBCA0270 1280x720", draws at
BBCABA70 (shadow), one draw "target 1280x720 fmt 77 ... colour at BBCAB370" (the restore), then blended draws
"fmt 10 ... colour at BBCAB2F0". Look-back frame: no clear F of BBCA0270 between the scene resolve and the 7e3 draws.
Confirmed if the clear colour is 1.0 (or whatever value C, with the grey matching encode(C)).
