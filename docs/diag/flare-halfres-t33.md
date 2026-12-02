# Lens flares at reduced resolution (t33): design and recipe for `lp3_renut_flare_half`

R = `G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx`. This is a read-only
design pass. Nothing was built or run. M = read from code, E = estimate, G = guess. All line numbers are for
`app/src/renut_engine/gpu/render/draw.cpp` unless another file is named. They are as of 2026-11-28, after the t32 cull.

## 0. Answer

- **The plan is safe and small: about 300 lines.** It needs no new .cpp, no shader change and no DKSH change.
  - The renderer already has everything needed: the off-ledger target pattern (`MakeUiTarget`), the bilinear blit
    `smaa_vs` + `ui_upscale_ps`, and the "own pass, then reset `g_bound`" pattern (`CarryEdramBeforeDrawLocked`).
  - The new code has five parts:
    1. one surface maker in `surfaces.cpp`;
    2. one block of about 200 lines in `draw.cpp`;
    3. five hook lines;
    4. the bench whitelist entry;
    5. one toml test.
- **How it works:**
  - A flare draw that qualifies gets its target replaced by an accumulation surface. The surface has the scene's format,
    guest size and `scale`, but its texture is 1/2 (mode 1) or 1/4 (mode 2) of the scene's host size on each axis.
  - The draw's host viewport and scissor are scaled by the same ratio just before `SetViewport`.
  - The run ends at the first other draw, clear, resolve or readback, or at frame end. The surface is then added once
    into the scene by a fullscreen triangle with ONE+ONE blending.
- **Expected gain (E):**
  - mode 1: GPU −6.5…−8.5 ms a frame, ≈ +3.5…+4.5 fps. The 25 fps scene lands at ~29 fps.
  - mode 2: GPU −8.5…−10 ms, ≈ +4.5…+5.5 fps.
  - The ceiling is the full skip: −11.75 ms, +6 fps.
- **The default is 0 (off).** It switches live. Bench test **9**, because id 8 is already "BOX LAG SIZE" in
  `tools/lp3_bench.toml:74`.

## 1. Mechanisms (evidence)

| what | where | what it means for the design |
|---|---|---|
| Targets gathered | `GatherTargets` / `GatherTargetsWords` 2537-2588 | `t.width/height` are guest pixels and `t.scale` comes from colour 0 (2564-2566). |
| Target reuse for the next chain draw | 14399-14444 (`g_targets_reuse.targets = targets` at 14442) | Redirect **after** 14444, so the reuse cache keeps the real scene. |
| Depth "used" predicate | `DropSmallerDepth` 2599-2600 | Reused for the "depth off" check: `(dc&1) \|\| ((dc&2) && (((dc>>4)&7)!=7 \|\| (dc&4)))`. |
| Key: depth off without a depth target | `MakeKey` 8490, 8499-8502 | With `t.depth == nullptr` and `depth_dropped == false`, `depth_control` is 0 and the depth format is UNKNOWN. |
| Key: blend words, colour mask | 8494-8498; encoding `pipeline.cpp:159-195` | ONE+ONE ADD for colour is `(b & 0x1FFF) == 0x0101`. Alpha is `(b >> 16) & 0x1FFF`: 0x0101 adds, 0x0100 keeps. |
| 7e3 on the host | 8332-8347 (comment at 8336: "The host target is 16-bit float") | The scene is RGBA16F. The 7e3 clamp is a spec bit taken from `color_info_word`, per draw, in the shader. A surface that copies `format` and `color_info_word` gets the same pipelines and the same clamp. |
| Viewport and scissor in host pixels | `ComputeViewportSlow` 3440-3449; memo 3255-3325; chain reuse 14744-14781 | Both are computed at the scene's scale and stored in two memos. Scale **only a local copy** at the `SetViewport` call (15283). |
| `SetViewport` caching | 1086-1115 | It caches `g_bound.viewport/scissor`, so a scaled rect is set and tracked correctly. |
| `BindTargets` | 2787-2884 | Handles hand-over, transitions, framebuffer and `bound_serial`. The composite binds the scene through it. |
| Own pass template | `CarryEdramBeforeDrawLocked` 3074-3184 | Lazy `smaa_vs` + `ui_upscale_ps` (3113-3114), pipeline desc (3123-3134), bind and draw (3149-3165), write counters (3166-3168), `g_bound` reset (3179-3182). |
| Production bilinear upscale | `ui_scale.cpp:230-307`; `shaders/host/ui_upscale_ps.hlsl` | One `SampleLevel` at uv 0..1 over the destination, with `push.scale = 1/src`, `push.translate = src` (280-285). Adding blending makes it the composite. |
| Off-ledger surface maker | `surfaces.cpp:1582-1635 MakeUiTarget` | A `HostSurface` that is no view of EDRAM: `createTexture(ColorTarget(w, h, fmt, ms))`, `RetireTarget` on remake, a new generation, `++g_surface_epoch`. |
| Sampling a surface | `surfaces.cpp:1867-1883 SurfaceSampleSlotLocked` | Works for any `HostSurface` that has a texture. |
| Live scene at composite time | `surfaces.cpp:1827-1835 SurfaceByGenerationLocked` | Looking the scene up by generation avoids a dangling pointer if it is rebuilt mid-run. |
| deko3d clear clobbers scissor 0 | `thirdparty/plume/plume_deko3d_commands.cpp:1551-1567` | After the run-start clear, set `g_bound.viewport_set = false`. |
| Fast path reroute | 12058-12060 | Add `Lp3FlareHalfOn(device_ps->hash)`. Redirected draws must never be drawn or stored by the fast path. |
| Fast state store | `StoreFastStateLocked` 13116-13118; call 15528-15532 | Pass `usable = false` for a redirected draw, so the next draw goes down the full path. |
| EDRAM carry / inherit before a draw | 15259-15264 | Skip both for a redirected draw. The composite runs them for the scene instead (§2.4). |
| Write counters | 15444-15455 | The half surface gets them during the run. The composite bumps the scene's (`writes`, `write_seq`) before any resolve can check them. |
| Where draws, clears, resolves and readbacks enter | `DrawStateLocked` 14098 (callers `backend/queued.cpp:775,777`, `guest/command_buffers.cpp:3378,3692`); `ClearTargetsLocked` 17949; `ResolveTargetsLocked` 18266; `ReadRenderTargetLocked` 18850 | One hook at each entry ends the run. The composite C77695D3… and SMAA are draws (15502-15519), so the draw hook covers them. |
| Frame end | `AdvanceStreamCacheFrameLocked` 16564, called at `d3d/hooks/device.cpp:986-988 / 1006-1008` before `LatchResolutionScaleLocked` | A defensive end-of-run plus the 10 s line go here, before any target sweep or resolution change. |
| Flare PS screen independence | t32 §1.1; `glsl_opt/ps_{2798DBD4…,E5C7F46D…,CC1F6CE6…,FA748389…,A582464A…}.glsl`: 0 matches for `gl_FragCoord`, `PixelOrigin`, `ViewportSize`, `pixel_origin`, `viewport_size`, `resolution_scale` (M) | A uniformly scaled viewport gives the same image at lower resolution. |

Rejected route: a new `RenderScale` code for the half target. `render_scale.h:27-48` has 8 codes, all assigned (codes 4
and 6 are set live by `SetRatio`), and the shaders hold the same table (`shader_common.h`, pass `scalecodes`). Keeping
the scene's scale on the surface and scaling only the host viewport and scissor touches none of that.

## 2. Design

### 2.1 Which draws qualify (checked in `DrawStateLocked`, right after 14451)

Every condition must hold. Otherwise the draw takes the normal path, a fallback reason is counted, and any open run is
ended first.

1. `lp3_renut_flare_half != 0` and the PS is 2798DBD4B60CF4EE or E5C7F46D1B7FBDDF.
   - CC1F6CE6 / FA748389 / A582464A also pass the shader-text check above. Add them only after a drawlog shows they go
     through VS 073F81F192F18BFA with ONE+ONE blending. The runtime checks below make adding them safe anyway.
2. `!occlusion::g_drawing`, so the draw is not inside an occlusion query.
3. `targets.color_count == 1`, a colour target that is not depth, with a texture.
4. Depth is not used (the predicate from 2599-2600 on `DepthControl`).
5. `BlendControl0 & 0x1FFF == 0x0101` (colour ONE+ONE ADD).
6. `(ColorMask & 7) == 7`. Alpha:
   - mask bit 3 clear, or alpha blend 0x0100: "keep" (the composite writes RGB only);
   - alpha blend 0x0101: "add" (the composite adds alpha too);
   - anything else: fallback.

### 2.2 State machine

```
IDLE --qualifying flare draw--> ACTIVE(scene generation, mode, alpha mode, half surface, sx, sy, cleared=false)
ACTIVE --qualifying flare draw, same scene generation / mode / alpha mode--> ACTIVE (draw redirected)
ACTIVE --qualifying flare draw, different scene, mode or alpha--> composite (end "retarget"), then a new ACTIVE
ACTIVE --any other draw (top of DrawStateLocked) / non-qualifying flare / clear / resolve / readback / frame end--> composite, IDLE
```

- Run start sets the run fields. The clear happens at the first redirected draw, right before its `BindTargets`
  (§2.3), where the carry and the inherit run too, after the draw's texture barriers.
- The run end (composite) is a self-contained pass, like the carry. It runs at the top of `DrawStateLocked` (before
  the fast path), at the top of the clear, resolve and readback entries, or at frame end.
- Additive draws with no depth test commute, so one composite per run is exact apart from filtering.

### 2.3 Lifetime of the accumulation target

- One static `HostSurface`, made in `surfaces.cpp` like `MakeUiTarget`:
  - format, `width/height` (guest), `scale`, `format_word`, `color_info_word`, `guest_va` and the size/info words all
    copied from the scene;
  - **samples 1**;
  - the texture is `ceil(scene_host / d)` on each axis, d = 2 or 4.
- It is kept while scene format, host size and d stay the same. Otherwise it is retired (`RetireTarget`, deferred) and
  made again.
- No lookup can return it, because it is not in `g_targets`.
- Memory: 960x540 → 480x270 RGBA16F ≈ 1.0 MB (quarter: 0.26 MB). Docked at 1600x900 it is 2.9 MB.
- Clear: once per run, `clearColor(0, {0,0,0,0}, whole)` after `TransitionSurfaceLocked(COLOR_WRITE)` and
  `setFramebuffer`, then `g_bound.viewport_set = false` (deko3d's clear goes through scissor 0).
- `sx = half_w / scene_host_w` and `sy = half_h / scene_host_h`, exact ratios.
  - Viewport: `x, width *= sx` and `y, height *= sy`.
  - Scissor: `floor` for left/top, `ceil` for right/bottom, clamped to the half size.
  - Because the ratios are the texture's own, uv 0..1 in the composite maps exactly. The half-pixel centre offset
    scales with the rest, so the image is the same in normalised screen space.

### 2.4 The composite (run end)

1. `scene = SurfaceByGenerationLocked(run.scene_generation)`. If it is gone, count "lost" and drop the run. The scene
   was rebuilt, so its old content is gone too.
2. Do for the scene what the flares' own draws would have done before binding it:
   - `CarryEdramBeforeDrawLocked` (only if `EdramCarryOn()`);
   - `InheritEdramBeforeDrawLocked(scene, 0xF, blend 0x01010101)`.
3. `BindTargets({scene}, false)`. It handles the hand-over, the COLOR_WRITE transition, the framebuffer and
   `bound_serial`.
4. `TransitionSurfaceLocked(half, SHADER_READ)`.
5. Viewport and scissor cover the whole scene in host pixels, using the `utility_layout` and the texture and sampler sets.
6. The pipeline is cached by `format | samples << 32 | alpha_add << 40`:
   - `smaa_vs` + `ui_upscale_ps`;
   - blend colour ONE/ONE/ADD;
   - alpha: ONE/ONE/ADD with mask 0xF ("add"), or ZERO/ONE with mask 0x7 ("keep");
   - `multisampling` = the scene's samples; no depth.
7. Push `texture_index = SurfaceSampleSlotLocked(half)`, `kLinearClampSamplerSlot`, `scale = 1/half`,
   `translate = half`, then `drawInstanced(3, 1, 0, 0)`.
8. Scene `++writes`, `write_seq = ++g_surface_write_seq`, `blur_draw_seq`, and `g_blur_color_write_last`.
9. Reset `g_bound.{framebuffer, pipeline, layout, viewport_set}`.
10. gpu_profile label: "lp3 flare half composite".

### 2.5 Interplay

- `lp3_renut_skip_flare_veil` drops first (14148).
- `lp3_renut_flare_cull` drops next (14203). The draws it keeps are then redirected.
- `lp3_renut_flare_half` is live: a change applies from the next run, and a run that has started keeps its mode.

## 3. Code recipe (for the coder)

Follow these steps in order. Names in `snake_case` are existing locals of `DrawStateLocked`.

### 3.1 `surfaces.h`: declare, after `UiDepthSurfaceLocked` (line 206)

```cpp
// lp3-nx (2026-11-28, docs/diag/flare-halfres-t33.md): the lens flares' accumulation target for 'scene': colour only,
// single-sample, the scene's format, guest size, scale and header words, its image 'host_width' x 'host_height' (smaller
// than the scene's); no view of EDRAM (no lookup answers it). Kept while it fits, made again otherwise; nullptr if not.
HostSurface *Lp3FlareHalfSurfaceLocked(HostSurface *scene, uint32_t host_width, uint32_t host_height);
```

### 3.2 `surfaces.cpp`: define, after `UiDepthSurfaceLocked` (line 1645)

```cpp
// lp3-nx (2026-11-28, docs/diag/flare-halfres-t33.md): see surfaces.h. MakeUiTarget's pattern.
HostSurface *Lp3FlareHalfSurfaceLocked(HostSurface *scene, uint32_t host_width, uint32_t host_height) {
  static std::unique_ptr<HostSurface> g_half;
  if (!scene || scene->depth || !scene->texture || !host_width || !host_height)
    return nullptr;
  HostSurface *h = g_half.get();
  if (h && h->texture && h->format == scene->format && h->lp3_half_w == host_width && h->lp3_half_h == host_height) {
    h->width = scene->width;
    h->height = scene->height;
    h->scale = scene->scale;
    h->guest_va = scene->guest_va;
    h->size_word = scene->size_word;
    h->info_word = scene->info_word;
    h->format_word = scene->format_word;
    h->color_info_word = scene->color_info_word;
    return h;
  }
  if (!h) {
    g_half = std::make_unique<HostSurface>();
    h = g_half.get();
  } else if (h->texture) {
    RetireTarget(*h);
  }
  h->guest_va = scene->guest_va;
  h->size_word = scene->size_word;
  h->info_word = scene->info_word;
  h->format_word = scene->format_word;
  h->color_info_word = scene->color_info_word;  // the same 7e3 clamp spec bit (draw.cpp SasrtSpecWordsOf)
  h->width = scene->width;
  h->height = scene->height;
  h->scale = scene->scale;  // guest-to-host as the scene's: draw.cpp scales the host viewport and scissor itself
  h->depth = false;
  h->format = scene->format;
  h->samples = plume::RenderSampleCount::COUNT_1;
  h->writes = 0;
  h->lp3_half_w = host_width;
  h->lp3_half_h = host_height;
  std::fill(std::begin(h->profile_labels), std::end(h->profile_labels), UINT32_MAX);
  plume::RenderDevice *device = Video::Device();
  h->texture = device->createTexture(plume::RenderTextureDesc::ColorTarget(
      host_width, host_height, h->format, plume::RenderMultisampling(plume::RenderSampleCount::COUNT_1)));
  h->layout = plume::RenderTextureLayout::UNKNOWN;
  h->generation = g_next_generation++;
  ++g_surface_epoch;
  if (!TextureCreated(h->texture.get())) {
    h->texture.reset();
    if (!ReportDeviceLost(device))
      RGPU_ERROR("[LP3 flare half] accumulation target {}x{} creation failed", host_width, host_height);
    return nullptr;
  }
  h->texture->setName("lp3 flare half");
  RGPU_INFO("[LP3 flare half] accumulation target {}x{} (scene {}x{}, format {})", host_width, host_height,
            scene->scale.Size(scene->width), scene->scale.Size(scene->height), int(h->format));
  return h;
}
```

In `surfaces.h`, add two fields to `HostSurface`, after `lp3_dof_writes` (line 94):

```cpp
  uint32_t lp3_half_w = 0, lp3_half_h = 0;  // lp3-nx (2026-11-28, flare-halfres-t33): Lp3FlareHalfSurfaceLocked's image size
```

Check that `RetireTarget` resets `sample_slot` and `sample_view`, as it must for `MakeUiTarget`. Check also that it is
visible at line 1645: it is used at 1598, inside the anonymous namespace that closes at 1637. If it is file-static
there, it is still visible.

### 3.3 `draw.cpp`: the cvar and mirror, after line 198

```cpp
// lp3-nx (2026-11-28, docs/diag/flare-halfres-t33.md): the lens-flare draws (2798DBD4B60CF4EE veil, E5C7F46D1B7FBDDF)
// drawn into an accumulation target 1/2 (1) or 1/4 (2) the scene's host size on each axis, which is added into the
// scene once at the end of their run (bilinear). 0: off. Live (a run already started keeps its mode).
REXCVAR_DEFINE_INT32(lp3_renut_flare_half, 0, "Banjo/Renut",
                     "lp3-nx: lens-flare draws at 1/2 (1) or 1/4 (2) of the scene's resolution on each axis, added "
                     "into the scene once per run. 0: off. Live")
    .range(0, 2);
std::atomic<int32_t> g_lp3_flare_half{0};
static const bool g_lp3_flare_half_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_flare_half", [](std::string_view, std::string_view v) {
    g_lp3_flare_half.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 2), std::memory_order_relaxed);
  });
  return true;
}();
```

### 3.4 `draw.cpp`: the block, right after `CarryEdramBeforeDrawLocked` ends (line 3184, before `struct ViewportState`)

```cpp
// lp3-nx (2026-11-28, docs/diag/flare-halfres-t33.md, lp3_renut_flare_half): the lens-flare run at a lower resolution.
inline bool Lp3FlareHalfPs(uint64_t h) { return h == 0x2798DBD4B60CF4EEull || h == 0xE5C7F46D1B7FBDDFull; }
inline bool Lp3FlareHalfOn(uint64_t h) { return g_lp3_flare_half.load(std::memory_order_relaxed) != 0 && Lp3FlareHalfPs(h); }

enum Lp3FlareEnd : u32 { kFlareEndDraw, kFlareEndClear, kFlareEndResolve, kFlareEndRead, kFlareEndFrame,
                         kFlareEndRetarget, kFlareEndCount };
enum Lp3FlareFb : u32 { kFlareFbDepth, kFlareFbBlend, kFlareFbTargets, kFlareFbOcclusion, kFlareFbSurface,
                        kFlareFbLost, kFlareFbCount };
struct Lp3FlareRun {
  bool active = false, cleared = false, alpha_add = false;
  int mode = 0;
  uint64_t scene_generation = 0;
  HostSurface *half = nullptr;
  float sx = 1.0f, sy = 1.0f;  // the half target's host size over the scene's, per axis
};
Lp3FlareRun g_lp3_flare_run;
struct Lp3FlareStats {
  uint64_t runs = 0, draws[2] = {}, composites = 0, frames = 0, ends[kFlareEndCount] = {}, fb[kFlareFbCount] = {};
};
Lp3FlareStats g_lp3_flare_stats;

// The run's flares added into its scene target (bilinear, ONE+ONE); the run ends. Records its own pass (as the carry).
void Lp3FlareHalfEndRunLocked(Lp3FlareEnd why) {
  Lp3FlareRun &r = g_lp3_flare_run;
  if (!r.active)
    return;
  r.active = false;
  ++g_lp3_flare_stats.ends[why];
  auto &s = State();
  HostSurface *scene = SurfaceByGenerationLocked(r.scene_generation);
  HostSurface *half = r.half;
  if (!r.cleared || !scene || scene->depth || !half || !half->texture || !Video::EnsureCommandListLocked()) {
    ++g_lp3_flare_stats.fb[kFlareFbLost];
    return;
  }
  static std::unique_ptr<plume::RenderShader> vs, ps;
  static bool tried = false;
  if (!tried) {
    tried = true;
    vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
    ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_upscale_ps), "ui_upscale_ps");
  }
  if (!vs || !ps) {
    ++g_lp3_flare_stats.fb[kFlareFbLost];
    return;
  }
  static std::unordered_map<uint64_t, std::unique_ptr<plume::RenderPipeline>> pipelines;
  auto &pipeline = pipelines[uint64_t(scene->format) | uint64_t(u32(scene->samples)) << 32 |
                             uint64_t(r.alpha_add) << 40];
  if (!pipeline) {
    plume::RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = s.utility_layout.get();
    desc.vertexShader = vs.get();
    desc.pixelShader = ps.get();
    desc.multisampling = plume::RenderMultisampling(plume::RenderSampleCounts(scene->samples));
    desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    desc.cullMode = plume::RenderCullMode::NONE;
    desc.renderTargetCount = 1;
    desc.renderTargetFormat[0] = scene->format;
    plume::RenderBlendDesc b;
    b.blendEnabled = true;
    b.srcBlend = plume::RenderBlend::ONE;
    b.dstBlend = plume::RenderBlend::ONE;
    b.blendOp = plume::RenderBlendOperation::ADD;
    b.srcBlendAlpha = r.alpha_add ? plume::RenderBlend::ONE : plume::RenderBlend::ZERO;
    b.dstBlendAlpha = plume::RenderBlend::ONE;
    b.blendOpAlpha = plume::RenderBlendOperation::ADD;
    b.renderTargetWriteMask = r.alpha_add ? 0xF : 0x7;
    desc.renderTargetBlend[0] = b;
    desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
    pipeline = s.device->createGraphicsPipeline(desc);
    if (!pipeline) {
      ++g_lp3_flare_stats.fb[kFlareFbLost];
      return;
    }
    pipeline->setName("lp3 flare half composite");
  }
  const uint32_t slot = SurfaceSampleSlotLocked(half);
  if (slot == kInvalidDescriptor) {
    ++g_lp3_flare_stats.fb[kFlareFbLost];
    return;
  }
  // What the flares' own draws did before they bound the scene (the draw path's order, 15259-15264).
  Targets st;
  st.colors[st.color_count++] = scene;
  st.width = scene->width;
  st.height = scene->height;
  st.scale = scene->scale;
  st.guest_width = d3d::SurfaceWidth(scene->size_word);
  st.guest_height = d3d::SurfaceHeight(scene->size_word);
  if (EdramCarryOn())
    CarryEdramBeforeDrawLocked(st);
  const u32 add_blend[1] = {0x01010101u};
  InheritEdramBeforeDrawLocked(st, 0xFu, add_blend);
  if (!BindTargets(st, false)) {  // hand-over, COLOR_WRITE, framebuffer, bound_serial
    ++g_lp3_flare_stats.fb[kFlareFbLost];
    return;
  }
  static const uint32_t kLabel = gpu_profile::Label("lp3 flare half composite");
  gpu_profile::Mark(s, kLabel);
  TransitionSurfaceLocked(half, plume::RenderTextureLayout::SHADER_READ);
  plume::RenderCommandList *cmd = s.command_list;
  const uint32_t w = scene->scale.Size(scene->width), h = scene->scale.Size(scene->height);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(w), float(h)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(w), int32_t(h)));
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setPipeline(pipeline.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  UtilityPush push{};
  push.scale[0] = 1.0f / float(half->lp3_half_w);
  push.scale[1] = 1.0f / float(half->lp3_half_h);
  push.translate[0] = float(half->lp3_half_w);
  push.translate[1] = float(half->lp3_half_h);
  push.texture_index = slot;
  push.sampler_index = kLinearClampSamplerSlot;
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
  ++scene->writes;  // banjo_renut_resolve_skip: it holds other pixels now (before any resolve looks)
  scene->write_seq = ++g_surface_write_seq;
  scene->blur_draw_seq = g_surface_write_seq;
  g_blur_color_write_last = scene->write_seq;
  ++g_lp3_flare_stats.composites;
  g_bound.framebuffer = nullptr;  // the draw path binds its own layout, pipeline, targets and viewport again
  g_bound.pipeline = nullptr;
  g_bound.layout = false;
  g_bound.viewport_set = false;
}

// DrawStateLocked, after the targets (14444/14451): redirects a lens-flare draw's targets to the run's half target.
bool Lp3FlareHalfRedirectLocked(const GuestDevice &device, const ShaderRecord *ps, Targets &t) {
  if (!ps || !Lp3FlareHalfOn(ps->hash))
    return false;
  const d3d::Device &dev = device.dev();
  const u32 dc = u32(dev.m_ControlPacket.DepthControl);
  const u32 b = dev.m_ControlPacket.BlendControl0;
  const u32 mask = u32(dev.m_ValuesPacket.ColorMask) & 0xF;
  const u32 ab = (b >> 16) & 0x1FFF;
  int why = -1;
  if (occlusion::g_drawing)
    why = kFlareFbOcclusion;
  else if (t.color_count != 1 || !t.colors[0] || t.colors[0]->depth || !t.colors[0]->texture)
    why = kFlareFbTargets;
  else if ((dc & 1) || ((dc & 2) && (((dc >> 4) & 7) != 7 || (dc & 4))))
    why = kFlareFbDepth;
  else if ((b & 0x1FFF) != 0x0101 || (mask & 7) != 7 || ((mask & 8) && ab != 0x0101 && ab != 0x0100))
    why = kFlareFbBlend;
  Lp3FlareRun &r = g_lp3_flare_run;
  if (why >= 0) {
    ++g_lp3_flare_stats.fb[why];
    Lp3FlareHalfEndRunLocked(kFlareEndDraw);  // this flare draws into the scene itself
    return false;
  }
  HostSurface *scene = t.colors[0];
  const int mode = g_lp3_flare_half.load(std::memory_order_relaxed);
  const bool alpha_add = (mask & 8) && ab == 0x0101;
  if (r.active && (r.scene_generation != scene->generation || r.mode != mode || r.alpha_add != alpha_add))
    Lp3FlareHalfEndRunLocked(kFlareEndRetarget);
  if (!r.active) {
    const uint32_t d = mode == 2 ? 4u : 2u;
    const uint32_t sw = scene->scale.Size(scene->width), sh = scene->scale.Size(scene->height);
    HostSurface *half = Lp3FlareHalfSurfaceLocked(scene, (sw + d - 1) / d, (sh + d - 1) / d);
    if (!half) {
      ++g_lp3_flare_stats.fb[kFlareFbSurface];
      return false;
    }
    r = {};
    r.active = true;
    r.alpha_add = alpha_add;
    r.mode = mode;
    r.scene_generation = scene->generation;
    r.half = half;
    r.sx = float(half->lp3_half_w) / float(sw);
    r.sy = float(half->lp3_half_h) / float(sh);
    ++g_lp3_flare_stats.runs;
  }
  t.colors[0] = r.half;
  t.depth = nullptr;
  t.depth_dropped = false;
  ++g_lp3_flare_stats.draws[ps->hash == 0x2798DBD4B60CF4EEull ? 0 : 1];
  return true;
}

// Right before the redirected draw's BindTargets: the run's target cleared at its first draw.
void Lp3FlareHalfBeforeBindLocked() {
  Lp3FlareRun &r = g_lp3_flare_run;
  if (!r.active || r.cleared || !r.half)
    return;
  HostSurface *const colors[] = {r.half};
  plume::RenderFramebuffer *fb = GetFramebufferLocked(colors, 1, nullptr);
  if (!fb)
    return;  // BindTargets then fails too: the draw is dropped (kDropPipeline), the run ends as "lost"
  TransitionSurfaceLocked(r.half, plume::RenderTextureLayout::COLOR_WRITE);
  plume::RenderCommandList *cmd = State().command_list;
  cmd->setFramebuffer(fb);
  g_bound.framebuffer = fb;
  const plume::RenderRect all(0, 0, int32_t(r.half->lp3_half_w), int32_t(r.half->lp3_half_h));
  cmd->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 0.0f), &all, 1);
  g_bound.viewport_set = false;  // deko3d's clear set scissor 0 (plume_deko3d_commands.cpp:1551)
  r.cleared = true;
}

inline plume::RenderViewport Lp3FlareHalfViewport(plume::RenderViewport v) {
  const Lp3FlareRun &r = g_lp3_flare_run;
  v.x *= r.sx;
  v.width *= r.sx;
  v.y *= r.sy;
  v.height *= r.sy;
  return v;
}
inline plume::RenderRect Lp3FlareHalfScissor(const plume::RenderRect &s) {
  const Lp3FlareRun &r = g_lp3_flare_run;
  const int32_t w = int32_t(r.half->lp3_half_w), h = int32_t(r.half->lp3_half_h);
  const int32_t l = std::clamp(int32_t(std::floor(float(s.left) * r.sx)), 0, w);
  const int32_t t = std::clamp(int32_t(std::floor(float(s.top) * r.sy)), 0, h);
  return plume::RenderRect(l, t, std::clamp(int32_t(std::ceil(float(s.right) * r.sx)), l, w),
                           std::clamp(int32_t(std::ceil(float(s.bottom) * r.sy)), t, h));
}

// Top of DrawStateLocked while a run is open: any draw but a lens flare ends it first.
void Lp3FlareHalfCheckDrawLocked(const u8 *device_state) {
  const GuestDevice d(device_state);
  const ShaderRecord *p = d.valid() ? FindShaderLocked(d.U32(d3d::kDeviceOffsetPixelShader), RecordKind::PixelShader)
                                    : nullptr;
  if (!p || !Lp3FlareHalfOn(p->hash))
    Lp3FlareHalfEndRunLocked(kFlareEndDraw);
}

// Frame end (AdvanceStreamCacheFrameLocked): a run still open is added now; the 10 s line.
void Lp3FlareHalfFrameLocked() {
  Lp3FlareHalfEndRunLocked(kFlareEndFrame);
  Lp3FlareStats &c = g_lp3_flare_stats;
  ++c.frames;
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::seconds(10))
    return;
  last = now;
  const int mode = g_lp3_flare_half.load(std::memory_order_relaxed);
  if (mode || c.runs || c.draws[0] || c.draws[1]) {
    const HostSurface *h = g_lp3_flare_run.half;
    RGPU_INFO("[LP3 flare half] 10 s: mode {} (target {}x{}); {} frames, {} runs, {} draws redirected (veil {}, E5C7 {}), "
              "{} composites ({:.2f}/frame); ends: draw {}, clear {}, resolve {}, readback {}, frame {}, retarget {}; "
              "fallbacks: depth {}, blend {}, targets {}, occlusion {}, no surface {}, lost {}",
              mode, h ? h->lp3_half_w : 0u, h ? h->lp3_half_h : 0u, c.frames, c.runs, c.draws[0] + c.draws[1],
              c.draws[0], c.draws[1], c.composites, c.frames ? double(c.composites) / double(c.frames) : 0.0,
              c.ends[kFlareEndDraw], c.ends[kFlareEndClear], c.ends[kFlareEndResolve], c.ends[kFlareEndRead],
              c.ends[kFlareEndFrame], c.ends[kFlareEndRetarget], c.fb[kFlareFbDepth], c.fb[kFlareFbBlend],
              c.fb[kFlareFbTargets], c.fb[kFlareFbOcclusion], c.fb[kFlareFbSurface], c.fb[kFlareFbLost]);
  }
  c = {};
}
```

Notes for the coder:

- Check that these are declared above line 3184:
  - `occlusion::g_drawing` (header `occlusion.h:78`);
  - `FindShaderLocked` / `RecordKind` (`guest/resources.h:131`);
  - `SurfaceByGenerationLocked`;
  - `d3d::SurfaceWidth`.
  If one is not, move only `Lp3FlareHalfCheckDrawLocked`, or add the include or declaration.
- `BindTargets` (2787) and `InheritEdramBeforeDrawLocked` (2895) are above the block.
- `Targets::guest_width/height` are assigned as `GatherTargetsWords` does (2581-2582). If `Targets` has no
  `depth_dropped` member default, it is set explicitly above.
- `RenderBlendDesc` fields: `thirdparty/plume/plume_render_interface_types.h:1251-1259`.

### 3.5 `draw.cpp`: the hooks

1. **Top of `DrawStateLocked`**, after the inert-draw block (14122), before `split_chunks` (14123):
   ```cpp
   if (g_lp3_flare_run.active) [[unlikely]]  // lp3-nx (2026-11-28, flare-halfres-t33): any other draw ends the run first
     Lp3FlareHalfCheckDrawLocked(device_state);
   ```
2. **After `DropSmallerDepth`** (14450-14451). The pointer `ps` is the device's PS here:
   ```cpp
   const bool lp3_flare_redirect = Lp3FlareHalfRedirectLocked(device, ps, targets);  // lp3-nx (flare-halfres-t33)
   ```
3. **At 15259-15265**, carry and inherit are skipped, and the clear comes before `BindTargets`:
   ```cpp
   if (pipeline && EdramCarryOn() && !lp3_flare_redirect) [[unlikely]]
     CarryEdramBeforeDrawLocked(targets);
   if (pipeline && !lp3_flare_redirect)
     InheritEdramBeforeDrawLocked(targets, key.color_mask, key.blend_control);
   if (pipeline && lp3_flare_redirect)
     Lp3FlareHalfBeforeBindLocked();  // lp3-nx (flare-halfres-t33)
   ```
4. **At 15283**, the `SetViewport` call:
   ```cpp
   SetViewport(cmd, lp3_flare_redirect ? Lp3FlareHalfViewport(viewport.viewport) : viewport.viewport,
               export_only_draw ? plume::RenderRect(0, 0, 0, 0)
                                : lp3_flare_redirect ? Lp3FlareHalfScissor(viewport.scissor) : viewport.scissor,
               targets.color_count);
   ```
5. **At 15528**: `const bool fast_usable = !lp3_flare_redirect && (pushed || point_ring) && ...` (the rest unchanged).
6. **Fast path, 12058**: add `|| Lp3FlareHalfOn(device_ps->hash)` inside the condition.
7. **Entries.** Put the first line of each function body (no early return before it):
   - `ClearTargetsLocked` (17951): `Lp3FlareHalfEndRunLocked(kFlareEndClear);`
   - `ResolveTargetsLocked` (18274, before `gpu_profile::Mark`): `Lp3FlareHalfEndRunLocked(kFlareEndResolve);`
   - `ReadRenderTargetLocked` (18852): `Lp3FlareHalfEndRunLocked(kFlareEndRead);`
   - `AdvanceStreamCacheFrameLocked` (16565, first line): `Lp3FlareHalfFrameLocked();`

   If the three entries sit in another namespace (`detail`) the names still resolve, because the block is in the
   enclosing one.

### 3.6 Bench: `app/src/lp3_bench_impl.h:106-109`

Add `name == "lp3_renut_flare_half" ||` to the int whitelist.

### 3.7 `tools/lp3_bench.toml`: append

Then copy the file by hand to `/switch/lp3-nx/lp3_bench.toml`.

```toml
[[test]]
id = 9
name = "FLARE HALF 0 / 1 / 2"
help = "LENS FLARES AT FULL, HALF AND QUARTER RESOLUTION. FACE THE RIG'S LAMPS. TAKE A SCREENSHOT IN EACH STEP."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_flare_half = 0 }, { lp3_renut_flare_half = 1 }, { lp3_renut_flare_half = 2 }]
```

That is 9 windows, about 3.5 min. Run test 1 (skip) in the same spot as the ceiling.

## 4. Expected ms (E)

The base figures are from t32 and perf-t21: about 14 veil quads a frame at 290-470 k px each, ≈ 5.3 M px a frame,
ALU-bound at 1.65 ns/px.

| part | mode 0 | mode 1 (1/4 px) | mode 2 (1/16 px) |
|---|---|---|---|
| veil 2798 | ~8.8-9.8 | ~2.2-2.5 | ~0.6 |
| E5C7 | ~1.6 | ~0.4 | ~0.1 |
| clear of the target (1 / run) | 0 | ~0.03 | ~0.01 |
| composite (518 k px, FP16 read, blend and write, 1 / run) | 0 | ~0.3-0.5 | ~0.3-0.5 |
| **net change a frame** | | **−6.5…−8.5** | **−8.5…−10** |

- With 1 run a frame, mode 1 gives about +3.5…+4.5 fps from 25. Skip, at −11.75 ms, gave +6.
- Each extra run adds one composite of ~0.4 ms. The 10 s line's `composites/frame` and its `ends:` reasons show
  whether something interleaves with the flares, for example the flare occlusion queries.
  - If it is over ~3 a frame, restrict the clear and composite to the union of the run's scaled scissors. That is
    about 15 more lines, and the flares are near screen-sized anyway.
- Render-thread CPU: about 45 flare draws a frame go down the full path, as with the cull (E < 0.5 ms). Each draw after
  a run pays one `FindShaderLocked`.

## 5. Risks

- **Visuals (accepted):**
  - Flares come out softer: bilinear from 1/2. The dirt texture, sampled at screen UV, loses its finest detail at
    mode 1 and visibly at mode 2.
  - At mode 2, small ghost sprites (E5C7) may look blocky.
  - At the run's scissor edge the result bleeds by about 1 scene pixel. Outside the scissor the target holds 0, so
    nothing else changes.
  - Precision: the run sums in its own RGBA16F target and then adds that once. That is the same format as the scene
    and arguably more precise. The per-draw 7e3 clamp is the same spec bit, because `color_info_word` is copied.
- **MSAA:** handled. The target is single-sample. The composite pipeline takes the scene's sample count, and the flare
  PSs never ran per sample. The redirected draw gets a new pipeline key (samples 1, no depth): a one-time variant build
  at the first use, which may stall a frame once.
- **Depth:** a flare draw that tests or writes depth or stencil is never redirected ("fallbacks: depth"). If that
  counter is large, the flares test depth in this game and the lever needs a depth target at the same reduced size.
  That would be a bigger change, about 100 more lines: a reduced-size depth copy.
- **Ordering:** all four entry points (draw, clear, resolve, readback) end the run first, and so does frame end. The
  run's scene is looked up by generation at the composite, so it cannot be a stale pointer.
  - A compute or copy path that writes or reads the scene without passing through those entries would see it without
    the flares. None was found: the present reads the resolved front buffer (`device.cpp:983`).
- **Chain memos:** the target, viewport, key and texture reuse caches store the real targets and viewport before the
  redirect (14442, 14779). The redirected draw stores no fast state. The composite resets `g_bound` as the carry does.
- **Live switch:** a change of mode starts a new run with a remade target (retired, deferred). Switching to 0 lets the
  current run finish at its next end.
- **Unverified (G):**
  - That the flare draws are contiguous in one run a frame. The log will say.
  - That LP3 does not turn on `banjo_renut_edram_carry` / `blur_renut_edram_inherit` for the scene. Either way, the
    composite runs them for the scene as the flares would have.

## 6. What the logs should show

- `[LP3 flare half] accumulation target 480x270 (scene 960x540, format …)` once per mode: 240x135 at mode 2.
- Every 10 s, for example:
  `[LP3 flare half] 10 s: mode 1 (target 480x270); 250 frames, 250 runs, ~11000 draws redirected (veil ~3500, E5C7 ~7000), 250 composites (1.00/frame); ends: draw 250, …; fallbacks: depth 0, blend 0, …, lost 0`.
  - `fallbacks` other than 0: name the reason. Depth or blend means the eligibility needs a second look.
  - `lost` other than 0 is a bug.
- Bench test 9: the paired lines `lp3_renut_flare_half=1 - neighbouring 0` and `=2`. Expect GPU ms −6.5…−8.5 and
  −8.5…−10. Judge the screenshots for the halo shape and the dirt.
