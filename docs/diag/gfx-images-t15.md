# LP3: why Scaleform images and shapes never reach the screen (menu background/logo, button icons)

Read-only investigation, nothing built or run. Follows docs/diag/menu-bg-icons-t14b.md.
M = measured (guest code, hook source, logs, captures), G = inferred.
Paths: `gen/` = app/generated, `hooks/` = app/src/renut_engine/gpu/d3d/hooks, `diag/` = trabalho/diagnostico.
Scratch tools (xref/call-graph database of the guest image): diag/gfx-check/ (build_db.py, q.py, reach.py, fn.sh).

## Root cause (confidence ~90 %)

**Renut does not hook `D3DDevice_DrawIndexedVerticesUP` in this game (guest `sub_823E2A98`), and Scaleform draws every
filled shape through it.** Solid fills, gradients and bitmap fills (images, logo, backdrops, the button icons embedded
in text) all go: `FGFxRenderer::DrawIndexedTriList` -> `RHIDrawIndexedPrimitiveUP` -> `D3DDevice_DrawIndexedVerticesUP`
-> `D3DDevice_BeginIndexedVertices`. The last two run as the game's original D3D code, which writes the draw packet and
the vertex/index data into the ring buffer. Under Renut the ring is a sink nobody parses, so the draw vanishes with no
counter and no log line. Text (`DrawBitmaps` -> `BeginVertices`) and line strips (`DrawLineStrip` -> `DrawVerticesUP`)
use the two hooked immediate paths, which is exactly the set of GFx draws the draw logs show.

The image path itself does not die: image loading, texture creation and the fill-style setup all succeed (see E5).

## Evidence chain

E1. Guest call chain (M):
- `sub_82BDA688` (gen/renut_recomp.81.cpp:17176) = FGFxRenderer::DrawIndexedTriList, render-thread side. It is in the
  GFxUI module (neighbours reference L"GFxUI"; `sub_82BB9C88`, renut_recomp.269.cpp:16733, binds ColorScale / ColorBias /
  InverseGamma). It applies the fill (`sub_82BCBB38`), then calls `sub_82C0F1B0` at :17426 with r3 = 0 (triangle list),
  index stride 2 or 4 chosen from the vertex format.
- `sub_82C0F1B0` (gen/renut_recomp.223.cpp:17173) = RHIDrawIndexedPrimitiveUP: maps the primitive type, loads the
  device from 0x8376E740, stores the vertex stride at 84(r1) and calls `__imp__sub_823E2A98` at **:17268** (a direct
  call, so no hook could take it even if one were registered).
- `sub_823E2A98` (gen/renut_recomp.100.cpp:379) = D3DDevice_DrawIndexedVerticesUP: calls BeginIndexedVertices
  `sub_823E2548` (:432), then two memcpys (vertices, indices), then `m_pRing = [device + 13844]`.
- `sub_823E2548` (gen/renut_recomp.96.cpp:632) = D3DDevice_BeginIndexedVertices: flushes the dirty state words into
  ring packets (:722-1032), takes two blocks from AllocateInlineData (:1059, :1069) and writes the draw packet
  (:1080-1384). Under Renut AllocateInlineData is `RingData` (hooks/device.cpp:598) and the ring is never executed.
- Siblings that do work: `sub_82BDA868` DrawLineStrip -> `sub_82C0F0D8` -> `sub_823E2500` (hooked, renut_recomp.180.cpp:16684);
  `sub_82BDA9C8` DrawBitmaps -> `sub_82C14A28` -> `sub_823E2040` (hooked, renut_recomp.7.cpp:18024).

E2. Hook side (M): hooks/draw.cpp:621 is `BANJO_RENUT_UNHOOKED_HOOK(sub_8263F2B8, D3DDevice_DrawIndexedVerticesUP_hook)`
(registers nothing). tools/renut_hook_map_lp3.txt:124: `8263F2B8 - D3DDevice_DrawIndexedVerticesUP: 823E2A98 is a
candidate ... stack arguments not checked`. app/config/renut_gpu_funcs.toml:314-316 lists BeginVertices, DrawVerticesUP
and EndIndexedVertices but not 0x823E2A98 / 0x823E2548. The handler exists and is complete (hooks/draw.cpp:189-212),
and the renderer consumes immediate indices (backend/queued.cpp:1131-1134, render/draw.cpp:5529).

E3. Logs (M): the 10-second line `"kind" was: ... immediate vertices N, immediate indices 0` reads **0 in all 63 windows**
of tests 8, 13, 14 and 14b (title, menus, gameplay). Title screen window of 14b (lp3_001.log L142/L153): 253 frames,
251 draws, all "immediate vertices" = one text batch a frame. No `DRAWS NOT DRAWN` line in any menu window: nothing is
dropped inside Renut, the draws never arrive.

E4. Same guest code, emulated GPU (M): out/pc_runs/boot5/captura_004_0060s.png (RENUT=OFF) shows the title with
backdrop, LOST PLANET 3 logo, frame ornaments and the icon next to START. The Switch title
(diag/logs-teste14-2026-11-25/quadros_png/captura_104.png) has only START and the copyright text.

E5. Shaders (M): GFx's fill pixel shaders are in the shader cache but were never drawn on the console.
`ps_3E55D8BE9A7F820A` (out = COLOR0 * c4 + c5, pow by c3.x: Gouraud + cxform) was captured at creation in test 3
and has a DKSH, yet has 0 lines in diag/sd-cache-teste14b/deko3d_variants.txt (2690 variants, every pipeline ever drawn).
Same for 8 more of the 13 shaders of that family (1658CA58, 519201D9, 6827F2DA, 7385330C, 788A2152, 7AB15FE4, F5ABA125,
FA748389); the text shader 315CBA12 has 7. Two textured ones were **created during test 14b gameplay**:
lp3_001.log L3656 (21:28:08, `7385330C5EAD1B0D`, samples TEXCOORD0 then cxform) and L4062 (21:28:42, `FA748389B0B46B7A`).
So GFx reached the bitmap fill style (image and texture present), bound the shader, and the draw after it was lost.

E6. Other unhooked entries, checked for the coordinator's question (M): of the D3D-library functions the GFxUI module
reaches through the RHI layer (reach.py), the unhooked ones are 823D2AD8 (D3DResource_IsSet, reads only), 823D86E8
(lock of the mip tail, calls the hooked 823D7340/823D8020), 823D6430/6AA0/6AE0/823E5080 (SetRenderTarget family),
823D6CB8 (blend state word), 823DA968 and 823DBFA8. All are shared with paths that visibly work (3D scene, text, glyph
cache upload). Texture creation/lock/SetTexture/shader creation from GFx all land on hooked functions (823D88C8,
823D8898/87B0, 823D8C68, 823DC1B0/C598). `sub_823E2A98` is the only draw-submitting entry GFx uses that is unhooked.

## The two symptoms
- Tutorial prompt icons (B): image substitution is drawn as a bitmap-filled shape, i.e. DrawIndexedTriList. Explained. (G, ~85 %)
- Main menu background (A): the title-screen loss is proven (E4). For the menu after START, GFx chrome/backdrop will
  appear with the fix; whether the black 3D panel scene (20 x PS E2A0810A in front of the picture quad and the snow) is
  also wrong cannot be decided before it. If the menu still has no backdrop/snow behind correct GFx elements, that is
  a separate 3D problem (t14b report, A.2/A.3). (G, ~70 % that the fix alone restores the menu.)

## Side effects to expect (M for the callers, G for the effect)
`sub_82C0F1B0` has 123 callers; all are lost today and all start drawing with the fix:
- 113 sibling virtuals 0x825E50C8-0x826208A0 (vtables near 0x82061638; 4 vertices, 2 triangles, stride 32, sampler
  setup; the module holds the post-process parameter names: SampleOffsets, BlurKernelRadius, VerticalStreak, ...):
  very likely blur/bloom/DOF filter passes that are missing in gameplay now. Image and GPU cost may change.
- `sub_829D5790` (batched elements: canvas tiles/lines), 829FAE30, 829FC2C0, 829FC570, 82A213F0, 82A571A0, 82A5B7B0,
  82CD6D40, 82CD7038.
- GFx fill shaders first created in that run are captured, not drawn: expect some `no host shader` drops once, and a
  shader round after the test. GFx vertex formats (16-bit integer positions) and stencil masks get their first use.
Still unhooked after the fix: `sub_823E2548` BeginIndexedVertices called directly by `sub_82C14D88`
(RHIBeginDrawIndexedPrimitiveUP; one caller, `sub_82A42058`, scene renderer). No handler exists for it; not used by GFx.

## Fix recipe (minimal; cvar `lp3_renut_indexed_up`, default on)
The handler's signature matches this XDK (M): r3 device, r4 primitive, r5 MinVertexIndex, r6 NumVertices, r7 IndexCount,
r8 pIndexData, r9 format (1 = INDEX16, 6 = INDEX32; the guest tests bit 4 as the handler does), r10 pVertexData, stride on
the stack at caller r1+84 = 0x54, where the marshaller reads argument 9 (sdk/include/rex/ppc/function.h:164).

1. hooks/draw.cpp, add `#include <rex/cvar.h>` with the includes, and before `using namespace renut::gpu;`:
```cpp
REXCVAR_DEFINE_BOOL(lp3_renut_indexed_up, true, "Banjo/Renut",
                    "lp3-nx: D3DDevice_DrawIndexedVerticesUP (guest 823E2A98) is drawn by Renut. Scaleform draws every "
                    "filled shape and image through it (menu backdrop, logo, button icons); unhooked, the game's own "
                    "code wrote those draws into the unread ring. Off: the game's code, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
```
2. hooks/draw.cpp:621, old:
```cpp
BANJO_RENUT_UNHOOKED_HOOK(sub_8263F2B8, D3DDevice_DrawIndexedVerticesUP_hook);  // D3DDevice_DrawIndexedVerticesUP ...
```
new:
```cpp
// lp3-nx (docs/diag/gfx-images-t15.md): XDK 2.0.21250's DrawIndexedVerticesUP, called by RHIDrawIndexedPrimitiveUP sub_82C0F1B0.
BANJO_RENUT_HOOK_RAW(sub_823E2A98) {  // D3DDevice_DrawIndexedVerticesUP
  static const bool on = REXCVAR_GET(lp3_renut_indexed_up);
  if (!on) {
    __imp__sub_823E2A98(ctx, base);
    return;
  }
  static std::atomic<uint32_t> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 4)
    RGPU_INFO("[LP3 gfx] DrawIndexedVerticesUP drawn by Renut: primitive {} vertices {}+{} indices {} format {} stride {}",
              ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r9.u32, LoadU32(ctx.r1.u32 + 0x54));
  ::rex::ppc::HostToGuestFunction<D3DDevice_DrawIndexedVerticesUP_hook>(ctx, base);
}
```
3. app/config/renut_gpu_funcs.toml, after line 316 (`"0x823E2A88"`): `"0x823E2A98" = {}  # D3DDevice_DrawIndexedVerticesUP`
   (or regenerate with tools/renut_gpu_funcs_lp3.py), and tools/renut_hook_map_lp3.txt:124: `8263F2B8  823E2A98  ...`.
4. The one call site, gen/renut_recomp.223.cpp:17268, old `__imp__sub_823E2A98(ctx, base); REX_R1_ASSUMED();`
   new `sub_823E2A98(ctx, base); REX_R1_ASSUMED();` (by hand as for 823E73D0 / 823DD178, or
   `python tools/direct_calls.py --redo --gen app/generated`, which rewrites only files that change). Do not touch
   codegen.build.stamp. No other copy of the call exists (not in gen/hot).

## What confirms or refutes it in the next console run
- Confirms: the `[LP3 gfx] DrawIndexedVerticesUP drawn by Renut` line, and `immediate indices` > 0 in the first
  10-second "kind" line (title screen; 0 in every window so far), with the logo/backdrop on the title capture.
- Partly: the line appears but shapes are missing -> read `DRAWS NOT DRAWN ... no host shader` in the same window and
  the new files in shader_capture (GFx fill variants created for the first time), then rebuild the shader package.
- Refutes: `immediate indices` stays 0 with the hook line absent -> the call site was not rewritten (step 4); with the
  line present and the title unchanged and no drops -> look at the draw log of a title frame for the new draws'
  texture slots and blend (dropped draws are listed since a9e1bfdb).
The Scaleform log-sink hook proposed in the t14b report is not needed.
