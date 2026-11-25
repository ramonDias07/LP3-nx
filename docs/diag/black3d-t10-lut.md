# LP3 test 10 diagnosis (in progress)

## Lead (strong): the colour-grading LUT is read from guest memory the resolve never wrote
- test 10 log line 317 (03:37:33.092): "[flash] frame 399: texture 44823D00 (format 6) made from guest memory over resolve
  destination 44823D40 (16x512 format 6; desc 0F2D0086 003FE00F 00000200 vs 0F2D0486 3C01E00F 00000200)"
  (warning at render/textures.cpp:2158).
- Decoded: same base 0x0F2D0000, both k_8_8_8_8. The resolve dest is 2D 16x512 (dword2 003FE00F). The sampling header sets
  dword1 bit 10 (stacked) and dword2 3C01E00F = 16x16x16 as Size2DStack (13/13/6 bits). That is a 16^3 LUT whose 16 slices
  are 32 rows apart in a tiled 16x512 image: the game renders its grading LUT to a 16x512 target, resolves it, and the tonemap
  samples it as a stacked volume.
- Every gameplay frame resolves BBCAB570 (16x512 8888) -> 44823D40 ([trace] line 1473), so the LUT is GPU-only.
- 44823D00 is created from guest memory (zeros); the content check hashes that memory, which never changes, so it stays
  zero for good. A zero LUT turns the graded scene black; the UI drawn after the composite is untouched. This fits
  "scene texture 44823E40 has the lit, textured picture, presented frame black except text".
- Test 9 shows the same line at 02:41:22.002 (frame 397), the menu's first 3D frame, right before capture 034 (menu, text only);
  it is also the run's only fmt-6 "first texture" (16x16 = the stacked LUT). So menu background and gameplay go black from the
  frame the LUT texture is made.
- Why renut misses it: ResolvedAlias (render/textures.cpp:1012-1066) accepts SameData (dword1, dword2, dimension equal, 991-994),
  the EXPAND/FLOAT twins and earlier destinations only. A stacked read differs in dword1 bit 10 and dword2, so BindTextureLocked
  falls to "made from guest memory" (2146-2160) and then hashes guest memory each frame (2203-2213): it never changes.
- Other frame facts (03:39:17 traced gameplay frame): scene drawn into BBCAB2F0 (7e3, host RGBA16F), resolved through BBCAB370
  (0x36 view, host R10G10B10A2) to 44823E40; luminance chain 640x360/320x180 RGBA16F resolved with flags EC000000 (bias -5,
  applied: "resolve of 320x180 with exponent bias -5 (times 0.03125)"); BBCAB570 16x512 RGBA8 -> 44823D40 every frame; final
  BBCA0270 (RGBA8 1280x720) resolved to the front buffer BBCA0370. 06-over-36 NOT carried: 21 per 10 s, not every frame.

## Fix (not built)
render/textures.cpp: a stacked read of a 2D resolve destination takes the destination's rows, slice by slice.
1) cvar near the other texture keys:
REXCVAR_DEFINE_BOOL(lp3_renut_stacked_resolve_alias, true, "Banjo/Renut",
                    "lp3-nx (2026-11-25): a stacked texture over a 2D resolve destination (the same memory, format and "
                    "endianness; the destination as wide, its height the depth times the slice rows) takes layer z from "
                    "the destination's rows z * slice rows on. Lost Planet 3's 16x16x16 grading LUT is resolved as 16x512 "
                    "and sampled stacked: made from guest memory it was zero, the graded frame black. Off: guest memory")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
2) helpers after ResolvedAlias:
HostTexture *StackedResolveSource(const TextureFetch &fetch, const u32 desc[6], u32 &slice_rows) {
  static const bool on = REXCVAR_GET(lp3_renut_stacked_resolve_alias);
  if (!on || !fetch.Stacked())
    return nullptr;
  auto it = g_resolve_targets.find(fetch.BasePage());
  if (it == g_resolve_targets.end() || !it->second || !it->second->texture)
    return nullptr;
  HostTexture *r = it->second;
  if (r->stacked || r->dimension != TextureDimension::Tex2D || r->words || r->scale.code != 0 ||
      ((r->desc[1] ^ desc[1]) & ~0x400u) != 0)  // base, format, endianness, request size; bit 10 = stacked
    return nullptr;
  u32 w, h, d;
  fetch.Size(w, h, d);
  if (d < 2 || r->width != w || r->height % d != 0 || r->height / d < h)
    return nullptr;
  slice_rows = r->height / d;
  return r;
}
void CopyStackedFromResolveLocked(HostTexture &t, HostTexture &src, u32 slice_rows) {
  if (src.handed_from || src.held_current)
    MaterialiseLocked(src, false);  // colour hand-over: the content into the destination's own image first
  plume::RenderCommandList *cmd = State().command_list;
  TransitionTextureLocked(&src, plume::RenderTextureLayout::COPY_SOURCE);
  TransitionTextureLocked(&t, plume::RenderTextureLayout::COPY_DEST);
  for (u32 z = 0; z < t.depth; ++z) {
    const plume::RenderBox box(0, int32_t(z * slice_rows), int32_t(t.width), int32_t(z * slice_rows + t.height));
    cmd->copyTextureRegion(plume::RenderTextureCopyLocation::Subresource(t.texture.get(), 0, z),
                           plume::RenderTextureCopyLocation::Subresource(src.texture.get(), 0, 0), 0, 0, 0, &box);
  }
  TransitionTextureLocked(&t, plume::RenderTextureLayout::SHADER_READ);
  static uint32_t logged = 0;
  if (logged++ < 8)
    RGPU_INFO("[renut] stacked texture {:08X} ({}x{}x{}) copied from resolve destination {:08X} ({}x{}, {} rows a slice, "
              "red/blue swapped {}) (lp3_renut_stacked_resolve_alias)", t.guest_va, t.width, t.height, t.depth,
              src.guest_va, src.width, src.height, slice_rows, src.view_swap_red_blue);
}
3) BindTextureLocked: before `if (!slot) {` (~2146) compute
  u32 stack_rows = 0;
  HostTexture *const stack_src = !depth_source ? StackedResolveSource(fetch, desc, stack_rows) : nullptr;
   and skip the "[flash] made from guest memory" warning when stack_src. Then in the chain at ~2172/2203 insert, between the
   depth_source branch and `} else if (!t.gpu_written && t.checked_frame != g_frame) {`:
  } else if (stack_src) {
    if (t.checked_frame != g_frame) {  // once a frame: 16 copies of 16x16 texels here
      t.checked_frame = g_frame;
      CopyStackedFromResolveLocked(t, *stack_src, stack_rows);
      t.uploaded = true;
      stack_src->used_frame = g_frame;
    }
  }
Notes: check names when building (TransitionTextureLocked(HostTexture*), MaterialiseLocked is in draw.cpp: declare it if
textures.cpp cannot see it; HostTexture::depth/view_swap_red_blue exist per textures.h). If the log says red/blue swapped 1,
the copy must also set t.view_swap_red_blue so SlotForSwizzle swaps back. Layer z = rows 32z..32z+15 matches Xenos tiling
(a 16-wide tiled 2D pads to 32x32 tiles, 4 KB each = one 16x16 stacked slice padded).
- Verified names: TextureFetch::Stacked() (texture_layout.h:119), Size(w,h,d) (145), HostTexture::depth (textures.h:47),
  view_swap_red_blue (85), TransitionTextureLocked(HostTexture*, layout) (textures.h:331). MaterialiseLocked (draw.cpp:15861)
  has no header declaration: add `bool MaterialiseLocked(HostTexture &d, bool words);` in textures.cpp in its namespace.

## Test 11
- Build with the fix; toml: remove banjo_renut_diag_show_texture (it replaces the frame). Expect the line
  "[renut] stacked texture 44823D00 (16x16x16) copied from resolve destination 44823D40 (16x512, 32 rows a slice, ...)"
  and no "[flash] ... 44823D00 ... made from guest memory".
- Optional toml-only check of the LUT's GPU content before building: banjo_renut_diag_show_texture = "44823D40"
  (2D 16x512, so DiagTextureImageLocked accepts it; 44823D00 cannot be shown: stacked, present.cpp:578-580).
- If still black: draw log in gameplay. First draw ~3 s after session start (first trace 03:37:17.246), gameplay ~03:38:38:
  banjo_renut_diag_draw_log_s = 100
  plus banjo_renut_diag_resolve_trace = true. Next stages to show: 44823DC0 (RGBA8 1280x720, from BBCAB470), then 44823B00 /
  44823AC0 (640x360 bloom), 44823BC0 / 44823B80 (320x180 luminance, fp16).
