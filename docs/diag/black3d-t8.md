# LP3 renut: black 3D gameplay / missing menu background (diagnosis, 2026-11-25)

Repo `trabalho/lp3-nx` (renut-wip, eaa42f7e+changes). Paths are relative to `app/src/renut_engine/gpu/` unless noted.
Nothing was built, committed or sent to the Switch. Scratch scripts here: `cvars.py`/`cvar_diff.txt`, `defs.py`, `scan_tiling.py`;
progress notes: `diag_black3d_progress_notes.md`.

## 0. What the evidence establishes

- The presented image is the texture the game passes to Swap: `D3DDevice_Swap_hook` (d3d/hooks/device.cpp:914-1027) ->
  `FrontBufferImageLocked` (render/draw.cpp:17464). Bink/WMV and Scaleform text appear, so the front-buffer resolve, the
  1280x720 8888 target and the present all work. What is missing is the **3D scene composite**; LP3's menu background is that
  same live 3D scene (test 8 captures 028/029, test 7 019/020: text only), so (a) and (b) are most likely one fault.
- Scene targets (test 8 log): 1280x720 fmt 63 (7e3, EDRAM 3, host 10 = RGBA16F); 1280x720 fmt 54
  (2_10_10_10_AS_16_16_16_16, EDRAM 2, host 77 = R10G10B10A2); 320x180 fmt 21 (16_16_16_16_EDRAM, host 10). Resolve
  destinations: fmt 54 1280x720 (texture **44823E80**), fmt 29 640x360, fmt 26 320x180 (exp bias -5).
- 44823E80 is made with host format 77, so its whole-frame resolves come **from the fmt-54 (0x36) view**, not from the 7e3
  target (a whole resolve makes its destination in the source's host format: render/textures.cpp:1186-1191, 1231-1268). It is
  the scene texture later passes sample (the `[flash] ... 44823E80 sampled through the device's fetch constant` lines, fetch exp
  adjust +2 in dword3: 0x4D10 vs 0x0D10).
- That is Halo 3's pattern: draw a 7e3 view, resolve the same EDRAM through a 2_10_10_10 view, decode the raw 7e3 bits in a
  shader. Renut keeps one host target per format over a view, so it must carry the pixels across: `SyncColorViewLocked`
  (render/draw.cpp:16407-16486), called for every colour resolve (render/draw.cpp:17002).

## 1. Ranked causes

### #1 (most likely): the 0x36 resolve view is never filled -> 44823E80 black -> black composite

`SyncColorViewLocked` takes the alias bound most recently over the same EDRAM view (`bound_serial`, draw.cpp:16410-16415;
alias = same base + pitch + guest MSAA, render/surfaces.cpp:150-156 and 1105-1146). It carries exactly one pair:
latest = 0x3F (7e3) into surface = 0x36. Every other pair only logs, with a cap of 8 (draw.cpp:16418-16426):
`Resolve through a view of format XX of EDRAM last drawn as YY: its pixels are not carried over`, and the resolve then reads
the 0x36 host target, which nothing drew (zeros = black). That black is handed over or copied into 44823E80, which the
composite samples; the UI is drawn afterwards into the 8888 target, so text remains.

Evidence:
- Test 8: first fmt-54 resolve destination at 38.884, immediately (38.892) `Resolve through a view of format 36 of EDRAM last
  drawn as 06`, then 7 more within 0.1 s (38.966-38.988: several per frame), then the cap hides everything after. Tests 5, 6, 7
  and 8 all hit the cap of 8 (test 4, frozen at the first 3D frame, logged 2). No other pair was ever logged, and the 7e3->0x36
  carry path logs nothing, so there is no sign it ever ran.
- With 0x06 (8888) as latest, the 1280x720 7e3 scene at the same base/pitch is not carried even if it covers the rest of the
  EDRAM: the "latest wins whole" rule ignores coverage.
- The colour hand-over passes on whatever the 0x36 target holds (draw.cpp:17037-17045): consistent with "1049 resolves not drawn
  ... 0 lost".
Not proven: that 36/06 persists every gameplay frame (the cap hides it). Section 3 decides it.

### #2 (secondary, wrong values, not black): 7e3 partial resolves converted as unorm instead of raw 7e3 bits

`resolve of 4096 pixels (format 10) into 44823E80 (1280x720 format 77) keeps it and converts (blur_renut_resolve_keep_dest)`
(8 lines from 01:44:21; render/textures.cpp:1186-1201, drawn by DrawResolveCopy convert=true, draw.cpp:16382-16400). On the
console a 7e3 EDRAM resolve into a 2_10_10_10 destination copies the raw 7e3 code; here the FP16 value is stored as unorm
(clamped 0..1), so the game's 7e3 decode reads garbage in those 64x64 rects. Fix: in DrawResolveCopy, when
`(surface->format_word & 0x3F) == 0x3F` and the destination's guest format is 54 (or 7), draw with `view_fp10_encode_ps`
(param0 1 under blur_renut_target_bias_rgb) instead of resolve_copy_ps.

### #3 (low): HDR exposure chain (320x180 / 640x360, resolve exp bias -5)

NaN/0 luminance would make the tonemapper output black. It has its own targets (16_16_16_16 as FP16 with
sasrt_renut_fixed16_float, resolve bias -5) and the log shows no fault there; ranked below #1, which already produces black with
logged evidence. `banjo_renut_diag_show_texture` (section 3) separates them.

### Ruled out (with evidence)

- **Shader definition-table patches** (Deadpool's `ApplyDeadpoolShaderConstants`). LP3's SetPixelShader 823DC1B0
  (disassembled: 823DC254-823DC360) applies the shader's float mask, loop words and bool mask/bits at device+0x480, and Renut's
  hooks skip that (d3d/d3d_native_state.cpp:1009-1020). But all 384 LP3 shader containers (out/renut_shader_dump plus the test 8
  captures; `defs.py`) have 0 bool patches and loop/int definitions in only 2 pixel shaders (baked by XenosRecomp).
- **Predicated tiling / BeginTiling-EndTiling / SetPredication unhooked**: no function in the D3D library (0x823D0000-0x823F3A88)
  stores to TilingSurfaces (+0x3330) or TileCount (+0x3344), only loads (`scan_tiling.py`), so BeginTiling is not linked and
  tiling is not used. Renut's tile predication only acts after its own BeginTiling hook fills g_tiles (draw.cpp:2941-2959).
- **Textures made from unwritten guest memory over a resolve destination**: the `[flash] ... made from guest memory` warning
  (cap 64, render/textures.cpp:2142) fired once (frame 397, a 16x512 table).
- **SMAA**: `SMAA (banjo_renut_smaa ...): 0 frames` in every window; it never ran.
- **16-bit native textures** (Deadpool's "black textures" switch-off): LP3 uses no 16-bit format (`first texture of guest
  format` lines: only 2, 6, 18, 20).
- Missing shaders (816 of 36813) and the fetch exp adjust were ruled out before this.
- Remaining Deadpool-vs-LP3 default differences, Deadpool off and LP3 on: `blur_renut_texture_pool`,
  `banjo_renut_keep_unused_targets`, `banjo_renut_dynamic_texture_rows`, `banjo_renut_stream_redeem`, `banjo_async_present`;
  `sasrt_renut_depth_restore` is the other way (Deadpool on, LP3 off). Deadpool's README credits its UE3 fix to the same
  7e3/fp10-encode mechanism (view_fp10_encode_ps) as #1. None of these flags explains a black composite on its own.

## 2. Fix for #1 (apply once the trace confirms the pair)

The console reads the same 32-bit EDRAM words through either view. When the latest alias is a 32-bit format other than 7e3,
rebuild its pixels as the console's 32-bit word and read them back in the 2_10_10_10 layout (the 06 -> 36 pair seen in the log),
next to the existing 7e3 branch.

1. New host shader `shaders/host/view_word_reinterpret_ps.hlsl` (registered like view_fp10_encode_ps in backend/video.cpp /
   video.h: `s.view_word_reinterpret_ps`, with its own pipeline map by format):

```hlsl
// lp3-nx (2026-11-25): an EDRAM view read through another 32-bit view (draw.cpp, SyncColorViewLocked): the source pixel as
// the console stores it (8_8_8_8: R bits 0-7, G 8-15, B 16-23, A 24-31) read back as 2_10_10_10 (R 0-9, G 10-19, B 20-29,
// A 30-31).
#include "utility.hlsli"
float4 main(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy) + int2(g_Push.translate);
    const float4 c = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(texel, 0));
    const uint4 b = uint4(round(saturate(c) * 255.0));
    const uint w = b.r | (b.g << 8) | (b.b << 16) | (b.a << 24);
    return float4(float(w & 1023u) / 1023.0, float((w >> 10) & 1023u) / 1023.0,
                  float((w >> 20) & 1023u) / 1023.0, float(w >> 30) / 3.0);
}
```

2. In `SyncColorViewLocked` (draw.cpp:16416-16427), choose by pair instead of returning:

```cpp
  constexpr u32 kFormat8_8_8_8 = 0x06;
  const u32 latest_fmt = latest->format_word & 0x3F, view_fmt = surface->format_word & 0x3F;
  const bool fp10 = latest_fmt == kFormat2_10_10_10_Float_Edram && view_fmt == kFormat2_10_10_10_As_16 && s.view_fp10_encode_ps;
  const bool words = latest_fmt == kFormat8_8_8_8 && view_fmt == kFormat2_10_10_10_As_16 && s.view_word_reinterpret_ps;
  if ((!fp10 && !words) || latest->samples != plume::RenderSampleCount::COUNT_1 ||
      surface->samples != plume::RenderSampleCount::COUNT_1) {
    /* the existing warning + return */
  }
  // build the pipeline from fp10 ? s.view_fp10_encode_ps : s.view_word_reinterpret_ps (separate maps); param0 as today
```

Caveats to check against the trace first:
- The 8888 host target's channel order: Load through `SurfaceSampleSlotLocked` must give logical RGBA (check view_swap_red_blue
  for a B8G8R8A8 host target).
- If the trace shows the 7e3 scene was drawn and the 8888 pass after it is small or partial (another height, a sub-rect), the
  real fault is the "latest wins whole" rule. The better fix is then: carry the 7e3 alias first (fp10 encode), then only the
  later 8888 alias's written rect. Even step one alone, preferring the 7e3 alias whenever one exists over the view, brings the
  scene back.

## 3. Next console test that decides it

**Toml only (no build)**, one run in `lp3.toml`:

```toml
banjo_renut_diag_resolve_trace = true       # one frame every 30 s: [trace] targets / resolve / clear lines (banjo_renut_tuning.cpp:874)
banjo_renut_diag_show_texture = "44823E80"  # the scene texture itself on screen instead of the frame (backend/present.cpp:49)
```

- 44823E80 black in gameplay: the fault is before the composite (#1 or #3). The `[trace] resolve colour ... -> texture
  44823E80` line names the source surface, and the `[trace] targets` lines before it show whether the target last bound over it
  was the 7e3 or an 8888.
- 44823E80 shows the scene: #1 is refuted; the fault is in the composite/tonemap. Run a draw log there:
  `banjo_renut_diag_draw_log_s = <seconds into gameplay>`.
Also run once without show_texture, so the trace frame is a normal one.

**Small build: a census, so the cap stops hiding it** (draw.cpp, beside SyncColorViewLocked):

```cpp
// lp3-nx (2026-11-25, the black 3D): every resolve through a view, by what was drawn last over its EDRAM.
std::atomic<uint64_t> g_view_sync[4];  // 0 no other format drawn since, 1 already in sync, 2 7e3 encoded, 3 NOT carried
std::atomic<uint32_t> g_view_sync_pair{0};
void LogViewSyncCensus() {  // from the 10 s report, next to the colour hand-over line (banjo_renut_tuning.cpp:1736)
  const uint32_t pair = g_view_sync_pair.load(std::memory_order_relaxed);
  RGPU_INFO("[renut] resolve views (SyncColorViewLocked), 10 s: {} with no other format drawn since, {} already in sync, "
            "{} 7e3 encoded, {} NOT carried (last pair: view {:02X} over EDRAM last drawn as {:02X})",
            g_view_sync[0].exchange(0), g_view_sync[1].exchange(0), g_view_sync[2].exchange(0),
            g_view_sync[3].exchange(0), pair >> 8, pair & 0xFF);
}
```
Count `[0]` when `!latest`, `[1]` on the synced early return, `[2]` after the encode draw, and in the warning branch `[3]` plus
`g_view_sync_pair = (view_fmt << 8) | latest_fmt`. Declare `void LogViewSyncCensus();` in render/draw.h.

Add the EDRAM placement to the existing trace lines:
- `[trace] targets` (draw.cpp:2580-2589): append `base {:03X} pitch {} msaa {} guest fmt {:02X}` from
  `t.colors[0]->color_info_word & 0xFFF`, `t.colors[0]->info_word & 0x3FFF`, `(t.colors[0]->info_word >> 16) & 3`,
  `t.colors[0]->format_word & 0x3F`.
- `[trace] resolve` (draw.cpp:16906-16913): the same four fields for `surface`.
- the "not carried" warning (draw.cpp:16424): add both surfaces' WxH and base/pitch.

Decision rule: `NOT carried` > 0 with pair 36/06 in gameplay windows confirms #1 (apply section 2). `NOT carried` = 0 with `7e3
encoded` > 0 in every window refutes #1 (go to #3 and the composite draw log).

## 4. Menu button icons (the black "A")

Not settled from the logs. No draw is dropped in the menu, so the glyph is drawn but samples black or zero alpha. In a menu trace
frame, the draw log (`banjo_renut_diag_draw_log_s` set to a second in the menu) gives the icon draw's pixel shader and texture.
Show that texture with `banjo_renut_diag_show_texture`. If it is a resolve destination (Scaleform renders cached images to a
target), it shares cause #1.
