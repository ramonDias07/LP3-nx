# LP3 test 14: false colours with the 540p internal resolution

Logs: diagnostico/logs-teste14-2026-11-25/logs/lp3_001.log (bad, NUL-stripped copy read), logs-teste14b (good, same
LUT path at 1x). Read-only investigation; nothing built.

## How the internal resolution decides what is scaled
- Per frame, LatchResolutionScaleLocked (render/surfaces.cpp:556-780) sets g_resolution_scale = the mode's code
  (handheld 540 -> code 4 = 3/4, "Internal heights: handheld 960x540", log line 82) only while the final composite
  (banjo_renut_smaa_after_ps) was seen in the last kMenuFrames frames (surfaces.cpp:741-745); otherwise the display
  scale (1x). That is why 540 set from the port menu WITHOUT smaa_after_ps changed nothing ("0 composites scaled up").
- Every render target (colour and depth) gets its scale in GetHostSurfaceSlow (surfaces.cpp:1624):
  `SurfaceRenderScale(*desc, g_resolution_scale)` (render/graphics_options.cpp:201-219). Exemptions:
  multisampled -> scene's; IsShadowMap (square 512/768/1024 only: N&B's, never LP3's 800x688 / 400x344);
  IsPostProcessBuffer (graphics_options.cpp:151-154: width*4 <= 1280 **AND** height*4 <= 720) -> 1x; small depth
  (same AND rule) -> 1x. Everything else follows the 3D scale.
- Viewports/scissors/clears are scaled by the bound target's own scale; a resolve destination takes the SOURCE
  surface's scale: draw.cpp:17106 `GetResolveTextureLocked(dest, surface->format, surface->scale, ...)`, rect scaled
  by surface->scale (draw.cpp:17169-17179); ResolveTarget remakes the destination when the scale changes
  (textures.cpp:1312-1319, "another scale").

## Root cause
The grading LUT target BBCAB570 is 16x512: 16*4 <= 1280 but 512*4 = 2048 > 720, so IsPostProcessBuffer is false and
it is scaled with the 3D: host 12x384. Its resolve destination 44823D40 is therefore made at code 4 (alloc 12x384).
CopyStackedFromResolveLocked (textures.cpp:1039-1063) copies with GUEST units into the 16x16x16 stacked texture
44823D00 (made at 1x, textures.cpp:2189 `scale = RenderScale{}`):
`box = (0, z*32) .. (min(16,16), z*32 + 16)` from src.width/src.height/slice_rows = 16/512/32. On a 12x384 host image:
columns 12-15 are outside the image, layers z >= 12 start at row >= 384 (entirely outside), and the in-bounds part is
misplaced (the host slice pitch is 24 rows, not 32). dkCmdBufCopyImage (plume_deko3d_commands.cpp:1675+) does not
clamp: the LUT is filled with neighbouring/garbage texels. Even with a correct host box, a 12-texel-wide LUT cannot
hold the 16 entries: the LUT must not be scaled at all. StackedResolveSource (textures.cpp:1021-1037) has no scale
check (the doc draft's `r->scale.code != 0` test was dropped), so nothing catches it.

Evidence from the bad log (t14):
- 302 `Render resolution 960x540 (0.75x)` 10:10:25.786 -> 330 `resolve destination 44823D40 made again` 10:10:25.879;
  again 3057 (0.75x, 10:11:31.712) <- 3054 `44823D40 made again` 10:11:31.711. The 10 s "resolve destinations made"
  lines count these under "another scale" (7, 2, 14, 2, 15). Good run t14b: no remake of 44813D40, ever.
- The stacked-copy line still prints "16x512, 32 rows a slice" (299-382): the guest sizes, the copy proceeds.
- Drawlog frame 891: draw 56 (PS 21F2435A) target 16x512 -> resolve BBCAB570 -> 44823D40; draw 64 = tonemap
  4D44F6C8 samples 44823D00 in slot 2 ("fmt 6 16x16"); C77695D3 (draw 65) only samples 44823DC0 = the already graded
  image. So the composite pass itself is not the problem; the LUT feeding 4D44F6C8 is.
- Captures 106 (green menu, 10:11:07) and 107/108 (10:11:36, 10:11:52) all fall in 0.75x windows; 107 shows intact
  geometry and HUD with posterised false colour = a broken 3D LUT, not a resolution/geometry fault.
Other targets scaled today: 640x360 bloom (fine, resolve-scaled consistently), 256x256 BBCAAFF0 -> BBCAAF70 (scene
downsample, never sampled by a draw in the drawlog; not in the colour path), shadow depth 800x688 / 400x344 (scaled,
colour-neutral; the cvar doc says shadow maps keep the console's size, LP3's are just not recognised). Not needed for
this fix.

## Patch recipe (minimal)
1) app/src/renut_engine/gpu/render/graphics_options.cpp, includes (after line 14):
```cpp
#include "renut_engine/gpu/log.h"
```
2) same file, after line 117 (before `namespace renut::gpu {`):
```cpp
// lp3-nx (2026-11-25, test 14): Lost Planet 3's colour-grading LUT target is a 16x512 strip.
REXCVAR_DEFINE_BOOL(lp3_renut_scale_skips_strips, true, "Banjo/Renut",
                    "lp3-nx (2026-11-25): with the internal resolution below the display's, a single-sampled target "
                    "a quarter of the screen wide or less, or a quarter of its height or less, stays at the console's "
                    "size like the post-processing buffers. Lost Planet 3's 16x512 grading LUT (resolved and read as a "
                    "16x16x16 stacked texture) scaled to 12x384 no longer matched the stacked copy's 32-row slices: "
                    "false colours. Off: such targets follow the internal resolution")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
```
3) same file, SurfaceRenderScale, after lines 210-211 (`if (IsPostProcessBuffer(...)) return {};`) insert:
```cpp
  // lp3-nx (2026-11-25, test 14): a strip (one side a quarter of the screen's or less) is not a screen image: the
  // console's size (lp3_renut_scale_skips_strips). Depth and colour alike, so a pair keeps one scale.
  static const bool skip_strips = REXCVAR_GET(lp3_renut_scale_skips_strips);
  if (skip_strips && IsDeko3D() && (width * 4 <= GuestScreenWidth() || height * 4 <= kGuestScreenHeight)) {
    static uint32_t logged = 0;
    if (resolution.code != 0 && logged < 4) {
      ++logged;
      RGPU_INFO("[renut] {} target {}x{} kept at the console's size while the 3D is at {:.3g}x "
                "(lp3_renut_scale_skips_strips)", d3d::IsDepthFormat(desc.Format) ? "depth" : "colour", width,
                height, resolution.Factor());
    }
    return {};
  }
```
(The strip test is a superset of IsPostProcessBuffer and of the small-depth rule at 215-217; it catches 16x512 and
leaves 1280x720, 640x360, 800x688, 400x344 and 256x256 as they are. The 320x180/128x128 buffers were already 1x.)

4) OPTIONAL safety net, textures.cpp StackedResolveSource, after line 1032 (`return nullptr;` of the desc test):
```cpp
  if (r->alloc_width != r->width || r->alloc_height != r->height) {  // a scaled destination: guest-unit slices miss
    static uint32_t logged = 0;
    if (logged++ < 2)
      RGPU_WARN("[renut] stacked texture over {:08X}: the destination is scaled ({}x{} host for {}x{}): not copied "
                "(lp3_renut_stacked_resolve_alias)", r->guest_va, r->alloc_width, r->alloc_height, r->width, r->height);
    return nullptr;
  }
```
(Falls back to guest memory = black grade instead of garbage; only fires if some other path scales the LUT again.)

Not needed: the docked keys (run was handheld), smaa off, view format/7e3/red-blue (the swap flags read "true and
true" in both runs).

## Confidence and confirmation
High (~85-90 %): the mechanism is in the code, the bad log shows 44823D40 remade exactly at each 0.75x latch and
never in the good run, and every bad capture is in a 0.75x window. Residual risk: another non-LUT path in the 0.75x
frame also wrong (then the tint would remain but be different; check a capture).
Next test (same five toml keys, new NRO): expect once per scale switch at most 4 lines
`[renut] colour target 16x512 kept at the console's size while the 3D is at 0.75x (lp3_renut_scale_skips_strips)`,
NO `resolve destination 44823D40 made again` after `Render resolution 960x540 (0.75x)`, the "another scale" count in
"resolve destinations made" lower, and the menu background black / gameplay graded normally. A/B: set
lp3_renut_scale_skips_strips = false -> the false colours return.
