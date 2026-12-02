# LP3 test 20: lights, glow, haze and trails (read-only investigation, 2026-11-26)

Nothing was built, run or edited in the source. Code lines refer to HEAD c64403de (the test 20 build).
`render/` = app/src/renut_engine/gpu/render. LOG = diagnostico/logs-teste20/t20_all_concat.log (line numbers from `grep -a -n`).
Scratch: diagnostico/luzes-t20/ (summ.py, the per-frame summaries fNNNN.txt, README.txt).
M = measured (log, code, picture). G = inferred.

## 0. Verdict in short

| Symptom | Best supported cause (confidence) | Proven? |
|---|---|---|
| Trails, and H3's "stale view" variant | The "NOT carried (view 3F over 06)" resolves are a **false alarm**. A depth/stencil-only clear binds the 8888 colour view, the resolve then copies the right 7e3 image. **H3's stale-view variant is refuted (~90 %).** | Yes (M, sec. 2) |
| Trails (what is left) | The heat-haze/refraction pass samples 44813E00, which holds a partial 7e3 resolve converted to UNORM plus older raw-7e3 content outside the rectangle (~40 %) | No. Needs I2/I6 |
| White, oversized glows on robot lights, full-white frames (173/174/175/182/184) | (A1) Query-driven flare/corona sprites at full strength when their occlusion query falls back to 1000 (~35 %). (A2) Over-range values in the fixed16/biased bloom-DOF chain (~30 %). (A3) The scene is already too bright before the post chain (~20 %) | No. A/B and probes below |
| "Light fills the object" (179 icicles, 184 rocks, 180 mech) | Shadowed-light path (attenuation buffer and per-light shading): every bad frame has 4-9 projected-shadow lights, the only clean capture (183) has none (~35 %). Light-shader numerics (~30 %). Texture conversion (~20 %) | No. Probes I2/I5 |
| Whole-screen haze/blur in cutscenes (173/174/176) | The game's DOF + mist passes (by design or with wrong depth-in-alpha range). Cannot be decided without numbers | No |
| Red haze (181/182) | The game's damage overlay, PS 2523B0EF (~75 % by design) | M (pass identified) |
| fps link | Occlusion waits: the test-20 toml sets `lp3_renut_occlusion_wait_us = 50000` and `budget_ms = 1000`, and the game thread waited 3.2-7.3 s per 10 s while queries were pending | M |

No structural defect was found in the drawn frames: clears, blend modes, the per-light sequence and the post chain are
the ones UE3 issues, and no draw was dropped (sec. 1). What is left is **numeric** (values), and the draw log has no
values. The main deliverable is therefore the test-21 instrumentation (sec. 5), the A/B plan (sec. 6) and one proven
fix to the diagnostics (sec. 4, Fix 1).

## 1. What the bursts show (M)

Capture -> burst frame (first logged frame) -> picture, from `lp3_renut_diag_drawlog_on_capture: L3+R3 at frame N`:
173->2112 (cutscene, rig with 2 white headlights, whole picture soft), 174->2273 (cutscene, haze), 175->2454 (cutscene,
**half the screen white** from the rig's lights), 176->2719 (cutscene, blue haze over everything, hard-edged near blocks),
177->2976, 178->3225 (cave, vehicle), 179->3432 (**icicles lit flat and bright**), 180->3836 (mech outside the cave
opening **blown white**), 181->5479 / 182->5816 (red splatter at the edges, 182 robot spotlights), 183->6595 (cave,
**looks normal**), 184->7835 (**rocks on the right flat cyan**). Stale bursts: frames 4327, 6162, 8155 (3F over 06), 9298 (06 over 36; log ends).

Per frame (awk over the bursts; diagnostico/luzes-t20):

| frame (capture) | shadow projections 77858132 | light draws with attenuation 44813D80 | light draws with 1x1 dummy BBCA3CF0 | flare/corona sprites E5C7F46D/2798DBD4/CC1F6CE6 | fog volume 03FE0A68 | damage overlay 2523B0EF |
|---|---|---|---|---|---|---|
| 2113 (173) | 7 | 55 | 9 | 19 | 0 | 0 |
| 2455 (175 white) | 5 | 9 | 16 | 19 | 0 | 0 |
| 2720 (176 haze) | 9 | 50 | 6 | 3 | 1 | 0 |
| 3433 (179 icicles) | 4 | 78 | 8 | 0 | 2 | 0 |
| 3837 (180) | 6 | 24 | 57 | 47 | 1 | 0 |
| 5817 (182) | 4 | 11 | 49 | 47 | 2 | 1 |
| **6596 (183 normal)** | **0** | **0** | 9 | **0** | 1 | 1 |
| 7836 (184 rocks) | 5 | 49 | 63 | 56 | 4 | 0 |

Anatomy of a frame (f2455.txt, f3433.txt), the same in every burst:
1. Depth prepass into BBCAB470/BBCAB1F0, base pass into the 7e3 scene BBCAB2F0 (host fmt 10 = RGBA16F), unshadowed
   lights (blend 01000101 = ONE+ONE, dc 00700762 = z GEQUAL, no z write, no stencil), slot 0 = the 1x1 dummy BBCA3CF0.
2. For each shadowed light (LOG:68523, frame 2455 draws 272-297; LOG:163993, frame 3433 draws 438-546):
   `resolve BBCAB370 (0x36 view) -> 44813E00` (scene saved as raw 7e3 bits), `clear F (1,1,1,1)` of the 8888 view
   BBCAB470 (attenuation), shadow depth 800x688 (BBCABA70, D24S8, host 76) -> resolve 44813880, stencil mark
   (ps 0, dc 1C7187E3), shadow projection PS 77858132 (blend 01000008 = dst*src, dc 00700571 = stencil test),
   `resolve BBCAB470 -> 44813D80`, restore PS BC4654D7 (44813E00 drawn into the 0x36 view, host fmt 77), then the
   light's additive draws into the 7e3 view with slot 0 = 44813D80.
   This is UE3's Xbox 360 EDRAM-sharing order. On the host the 7e3 image is separate from the 8888 one, so it is never
   overwritten and the restore is not needed (`lp3_renut_clear_spares_7e3_alias` keeps it intact, logged 3 times).
3. Translucency (01000706), fog volumes (8EE9EA10 accumulates a 6-bit-per-channel packed integral into 640x360 8888
   targets with ONE+ONE, then 03FE0A68 applies it; LOG:84911), flares (E5C7F46D etc., ONE+ONE, quads of 4 indices).
4. Post: `resolve BBCA02F0 (640x360 4x) -> 44813A40` bias -4; 70339EEE/F1A6B771 (depth + half scene -> 320x180),
   A04ED5E6, 07DEB2C3 (blend 00010601 = src + dst*srcA, mask RGB: a DOF/mist composite onto the scene); cutscenes add
   5EEAA7F5 x3 (additive mist into 640x360) + F5FFDD9F (composite, 01000601); then the bloom/DOF chain 8737CA74 (decodes
   the raw 7e3 bits itself and stores **linear depth in alpha**) -> 44813AC0 (read as 16_16_16_16_EXPAND = half float,
   handled by `blur_renut_expand_alias`, textures.cpp:1096-1112) -> 3A34F86A -> 320x180 (bias -5, fmt 26) -> blurs ->
   B0A2CA1F (uses `abs(alpha)*468.75` as depth: DOF weights) -> 640x360 (bias -5) -> 2A2CA189 -> blurs -> tonemap
   4D44F6C8 (scene bits + 44813B40 + LUT + 44813A80) -> C77695D3 -> UI.

Negative checks (M):
- Blend codes over all 358k logged lines: only ONE/ZERO, SRC_ALPHA/INV_SRC_ALPHA, DST_COLOR (modulate). **No
  destination-alpha factor anywhere**, so the 2-bit alpha of 7e3 cannot matter.
- No "dropped draw (no host shader)" and no "skipped inert draw" inside any burst (0 of 358,527 lines).
- The scene depth is D32_FLOAT_S8_UINT (host 33) and the shadow depths D24_UNORM_S8_UINT (76), so stencil exists
  where the shadow projection tests it.

## 2. The "NOT carried (view 3F over 06)" resolves are a false alarm (M, ~90 %)

- All 24 resolves through the 7e3 view in the stale bursts (frames 4327-4334, 6162-6169, 8155-8162) are
  `resolve colour at BBCAB2F0 (1280x720) -> texture 44813E00, flags EC000000` (bias -5). **Each one comes right after
  `clear flags 30 (depth+stencil only) ... colour at BBCAB470`** (24/24; e.g. LOG:209699-209700). No 8888 draw comes
  between the last 7e3 draw (07DEB2C3) and that resolve.
- Why it is counted: `ClearTargets` binds every colour of the clear's targets even when `flags & 0xF` is 0
  (render/draw.cpp:15700, `if (!BindTargets(t))`), and BindTargets stamps `bound_serial` on each bound colour when the
  framebuffer changes (draw.cpp:2612-2617). SyncColorViewLocked picks the latest alias **by bound_serial**
  (draw.cpp:16575-16583), so the 8888 view "wins". It is not a 7e3->0x36 pair, so it goes to the NOT-carried branch
  (draw.cpp:16618-16648) and returns without touching anything.
- Then the resolve copies `surface` (the 7e3 view, last drawn by 07DEB2C3), which is the right content
  (draw.cpp:17226-17229 continues with the same surface).
- So the census line and `lp3_renut_diag_drawlog_on_stale` fire on scenes that use the **refraction/heat-haze effect**,
  not on stale content. In those frames the 3F resolve is immediately followed by PS 7680CFCC / 888FE288 (VS 26BDAB60,
  quads of 4-16 indices, blend 01000706) sampling 44813E00 (f4327.txt lines 305-318). That also explains H3's
  coincidence: its trail captures were fire (t18 153) and lava (t19 171), which are heat-haze scenes.

## 3. Other measured facts

- **Partial 7e3 resolves into the scene texture.** LOG `resolve of 898560 / 491520 / 450560 pixels (format 10) into
  44813E00 (1280x720 format 77) keeps it and converts (blur_renut_resolve_keep_dest)` (16:17:14-16:17:45, which is the
  stale-burst scenes). That is the 3F resolve with bias -5 over the bounding rectangle of the refraction sprites
  (textures.cpp:1276). Inside the rectangle 44813E00 holds scene/32 as UNORM10. Outside it, it holds the last 0x36
  resolve: raw 7e3 bits of the scene from earlier in the frame, or from the previous frame when no shadowed light ran.
  The device fetch for this read has exp_adjust +2: `[flash] ... texture 44813E00 ... dword3 00000D10/00004D10
  (header/device)` (LOG:208055). H2 called this "harmless, nothing samples it". **In t20 the refraction draws sample it.**
- **Red haze = damage overlay.** PS 2523B0EF runs after the tonemap (blend 00010001, mask RGB), reading the tonemapped
  image + 43EE7F40 (128x2 ramp) + 45895440 (DXT1 256x256 splatter). It is present in exactly frames 5479-6602
  (captures 181, 182, 183, auto 6162), absent elsewhere (LOG:230320). Its strength varies (183 shows almost none):
  this is the game's damage indicator.
- **Occlusion answers and waits** (10 s census `[LP3 occlusion]`): "0 = occluded" is always 0, because
  `lp3_renut_occlusion_min = 1` (occlusion.cpp:486-487) makes it so by construction. Fallback answers of 1000 samples
  ("visible") happen for "no host draw" (0-770 per 10 s) and "not ready" (0-115). They are non-zero in the windows of
  captures 173-176, 180, 182 and 184, e.g. LOG:80480 (16:14:48, capture 175): `7261 queries, 6966 real ... no host draw
  194, not ready 56; waited 6850.8 ms in 194 answers (longest 50.4 ms)`. The test-20 toml
  (diagnostico/toml/lp3-20261126-152736.toml:33-34) has `lp3_renut_occlusion_wait_us = 50000` and
  `lp3_renut_occlusion_budget_ms = 1000`. Waits of 3.2-7.3 s per 10 s follow from 16:14:17 to 16:20:09.
  **This is the measured link between "scenes with lights/flares" and fps**: more lights and flares mean more queries,
  and the game thread blocks on them. It is partly a symptom of the slow GPU (results arrive late) and is for the
  perf/stall reports to weigh.

## 4. Hypotheses, ranked per symptom (the percentages are per symptom, not exclusive across symptoms)

### Trails
- H3-stale (resolve of stale 7e3 content): **refuted ~90 %** (sec. 2).
- **T1 (~40 %)**: the refraction pass (7680CFCC/888FE288/DA7A25D0...) samples the mixed image 44813E00 (sec. 3).
  Wherever a sprite reads outside the freshly resolved rectangle, or the rectangle/conversion differs from the console,
  it shows older scene content, which looks like stamped copies of fire/lava. Against it: the rectangle is the bounding
  box of all sprites, so in-sprite reads should be fresh. The console's destination encoding (UNORM vs 7e3 codes, H2
  residue 3) is unproven.
  Confirms: I2 probe of 44813E00 (a NaN/huge count or a different mean inside vs outside the sprites), plus the I6
  resolve-rect line. A/B: `blur_renut_resolve_keep_dest = false` changes what is outside the rectangle (remade at each
  partial resolve). If the trails change, T1 holds.
- T2 (~25 %): previous-frame content from a target the post chain reads before rewriting it. In H3's E3 only one such
  read existed (40F14621). Not seen in t20's bursts. Low.

### White, oversized glow around strong lights, full-white frames
- **A1 (~35 %) query-driven sprites at full strength.** The flare/corona quads (19-56 per bad frame, 0 in the clean
  183) are faded by UE3 from occlusion counts. Any query answered by the fallback (1000 = fully visible for small
  sources) draws them at full strength. Fallbacks are non-zero in every bad capture window (sec. 3). This does not
  explain 179 (no flares).
  Refute/confirm with one toml line: `lp3_renut_query_samples = 1` (the key's own description: "every lens flare and
  query-driven glow fades out while nothing is culled"). If the white disks at the rig's lights (175, 173, 182) shrink
  clearly, A1 holds. If nothing changes, A1 is refuted.
- **A2 (~30 %) over-range values in the bloom/DOF chain** (H2 residue 2, now with a mechanism). The 640x360/320x180
  passes run in host RGBA16F (format.cpp:97-102, `sasrt_renut_fixed16_float`). Their resolves keep the source's host
  format (textures.cpp `ResolveTarget(..., format = surface->format)`), so a bias -5 resolve into a guest 16_16_16_16
  (SNORM) texture is never clamped to +-1 (+-32 after the fetch's +5). If the EDRAM format of BBCAB5F0/BBCAB7F0 is
  16_16_16_16 fixed, the console clamps every pass output to [-32, 32). The host carries larger values through
  four blur passes, and bright sources spread into big white disks. The drawlog does not print the EDRAM format (I1).
  Confirms: I2 max > 32 in 44813B80/44813B40/44813A80 in a white frame. A/B: H2's `lp3_renut_clamp_fixed16_out`
  (lights-t19-H2.md sec. 3).
- A3 (~20 %): the scene is already too bright after the lights (symptom B), and a correct bloom amplifies it.
  Confirms: I2 on the 7e3 scene at each 0x36 resolve shows the mean/max jumping at one light group.
- A4 (~15 %): LP3's own bloom (by design). Needs a console/Xenia reference of the same cutscene.

### "Light fills the object"
- **B1 (~35 %) shadowed-light path.** Every bad frame has 4-9 projected-shadow lights and 9-85 light draws reading the
  attenuation 44813D80. The one clean capture (183) has 0 (table, sec. 1). Inside this path: (a) the attenuation stays
  ~1 where the console has shadow (shadow-map compare, the 800x688 shadow map scaled to 600x516, the stencil mask),
  so the light reaches occluded parts; (b) the shadow-map depth bias differs on D24 vs the console's 24-bit depth.
  Confirms: I2 on 44813D80 (mean ~1.0 and min ~1.0 = no shadowing at all) and the scene mean before/after each
  shadowed group.
- B2 (~30 %) light-shader numerics: falloff and spot cone via log/exp (`clamp(log2(abs(x)), -MAX, MAX)` then `exp2`),
  rsq clamps, 0*inf. Confirms: I5 (the light's constants) and I2 (scene after each light).
- B3 (~20 %) texture conversion on lit materials (exp adjust, gamma signs) of lightmaps or env maps. Confirms: I1
  (per-slot exp/signs) on the icicle/rock draws (3433: PS 64811575, 941420AF, 21039700; 7836).
- B4 (~15 %) by design (LP3's lantern/spot on ice).

### Cutscene-wide haze/blur (173/174/176)
DOF (70339EEE -> A04ED5E6 -> 07DEB2C3, src + dst*srcA) and mist (5EEAA7F5 x3 -> F5FFDD9F) cover the whole screen by
construction. Their weights come from depth: 70339EEE: `clamp(1/(d*c2.z - c2.w) * c5.x, 0, 1)`; B0A2CA1F:
`abs(alpha)*468.75`, where alpha carries linear depth through BBCAB7F0. A wrong range there (a clamp at 1 or 32 that
the console does not have, or the reverse) would blur everything. Correct-by-design is also possible (~40 % each way).
I2 (alpha stats of 44813AC0/44813A80) decides it.

### Red haze
Damage overlay by design (~75 %). Only its strength could be wrong (a constant). Not a renderer path.

## 5. Fixes proposed

### Fix 1 (proven; diagnostics only, no visual change expected): do not count a bind without a write
render/draw.cpp, SyncColorViewLocked, first loop (lines 16575-16583):
```cpp
  for (HostSurface *alias : aliases) {
    if (alias->bound_serial <= surface->bound_serial)
      continue;
    // lp3-nx (2026-11-26, docs/diag/lights-t20.md sec. 2): a view bound since but not written since this one's last
    // write (a depth/stencil-only clear binds its colours too, draw.cpp:15700) holds nothing newer.
    if (alias->write_seq <= surface->write_seq)
      continue;
```
write_seq is stamped by draws (draw.cpp:12496, 14720), by colour clears only for the cleared colours
(draw.cpp:15720-15728) and by the encode (16707). Expected in test 21: "NOT carried" drops to ~0 in the heat-haze
scenes, and `lp3_renut_diag_drawlog_on_stale` stops firing there. If it still fires, the remaining cases are real and
worth their bursts. Risk: none for the 0x36 path (the 7e3 alias is written after the restore, so it is still found).

### Fix 2 (only if A1 is confirmed by the A/B): a fallback answer that is not "fully visible"
render/occlusion.cpp, Answer(), where `!real` returns the fallback (lines 520-522):
```cpp
  if (!real) {
    g_fallback[why].fetch_add(1, std::memory_order_relaxed);
    // lp3-nx (2026-11-26, lights-t20 A1): late or drawless answers repeat the query's last real count, so flares do
    // not flash at full strength (key lp3_renut_occlusion_hold_last, default off).
    static const bool hold = REXCVAR_GET(lp3_renut_occlusion_hold_last);
    if (hold) {
      std::lock_guard lock(g_last_mutex);
      if (auto it = g_last_real.find(query); it != g_last_real.end())
        return it->second;
    }
    return fallback;
  }
  {
    std::lock_guard lock(g_last_mutex);
    g_last_real[query] = answer;  // (bounded: clear it when it passes 4096 entries)
  }
```
(`static std::mutex g_last_mutex; static std::unordered_map<u32, u32> g_last_real;` at namespace scope;
REXCVAR_DEFINE_BOOL next to `lp3_renut_occlusion_min`, kInitOnly.) Risk: UE3 pools query objects, so a handle's last
count may belong to another primitive. With `occlusion_min = 1` nothing is culled by it, but a flare could stay dim
for a frame. With it on, `lp3_renut_occlusion_wait_us` can go back to 2000 and `budget_ms` to 400 (the defaults)
without flares popping, which removes the 3-7 s of waits per 10 s (sec. 3).

### Fix 3 (A2, after I2 proves it): clamp fixed16 the console way
A `clampfx16` (+-32) output pass for EDRAM formats 4/5 and a destination-range clamp in `resolve_copy_ps`/
`sample_grid_resolve_ps` for normalised destinations (fmt 26: +-1 before the fetch's exponent). This is the shape H2
gave in sec. 5. Do not write it before I1/I2 show the EDRAM format is fixed16 and the values exceed the range.

## 6. Test-21 instrumentation (all default off; active only in the first frame of each drawlog burst)

I1. Draw log, target EDRAM format and bias; per texture slot the fetch's exponent, signs and number format
(render/draw.cpp:10347 and 10369):
```cpp
// after the existing draw line:
  if (c0)
    RGPU_INFO("[drawlog]   target edram format {} bias {}", (u32(c0->color_info_word) >> 16) & 0xFu,
              int32_t(u32(c0->color_info_word) << 6) >> 26);
// in the tex slot line, append from f.dword[]:
//   " exp {} signs {:02X} num {} swz {:03X}", int32_t(f.dword[3] << 13) >> 26, (f.dword[0] >> 2) & 0xFFu,
//   f.dword[3] & 1u, (f.dword[3] >> 1) & 0xFFFu
```
This settles whether BBCAB5F0/BBCAB7F0 are 16_16_16_16 fixed (5) or float (7) (A2), and the exp/sign state of every
lightmap, env map and attenuation fetch (B3).

I2. Value probe (the decisive one): a compute pass that reads a 64x36 grid of a bindless texture and writes per-channel
max, mean, and counts of max(rgb) > 1, > 8, >= 31 and NaN/Inf. New `shaders/host/lp3_probe_stats_cs.hlsl`, in the
layout of texel_readback_cs.hlsl (set 0 textures, set 1 RWByteAddressBuffer, 32-byte push):
```hlsl
struct ProbePush { uint textureIndex; uint destOffset; uint width; uint height; uint pad0; uint pad1; uint pad2; uint pad3; };
[[vk::push_constant]] ConstantBuffer<ProbePush> g_Push;   // (b0, space2) off SPIR-V, as texel_readback_cs
Texture2D<float4> g_Textures[] : register(t0, space0);
RWByteAddressBuffer g_Words : register(u0, space1);
groupshared float4 s_max[64]; groupshared float4 s_sum[64]; groupshared uint4 s_cnt[64];
[numthreads(64, 1, 1)]
void main(uint3 t : SV_GroupThreadID) {
  float4 mx = 0, sum = 0; uint4 cnt = 0;
  const uint x = ((t.x * 2 + 1) * g_Push.width) / 128;
  for (uint j = 0; j < 36; ++j) {
    const uint y = ((j * 2 + 1) * g_Push.height) / 72;
    const float4 v = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(x, y, 0));
    if (any(isnan(v)) || any(isinf(v))) { cnt.w++; continue; }
    mx = max(mx, v); sum += v;
    const float m = max(v.r, max(v.g, v.b));
    cnt.x += m > 1.0 ? 1 : 0; cnt.y += m > 8.0 ? 1 : 0; cnt.z += m >= 31.0 ? 1 : 0;
  }
  s_max[t.x] = mx; s_sum[t.x] = sum; s_cnt[t.x] = cnt;
  GroupMemoryBarrierWithGroupSync();
  if (t.x == 0) {
    for (uint i = 1; i < 64; ++i) { mx = max(mx, s_max[i]); sum += s_sum[i]; cnt += s_cnt[i]; }
    const uint o = g_Push.destOffset;
    g_Words.Store4(o, asuint(mx)); g_Words.Store4(o + 16, asuint(sum / 2304.0)); g_Words.Store4(o + 32, cnt);
  }
}
```
Pipeline next to the texel readback one (backend/video.cpp:525-535, same `target_readback_layout`). Dispatch: in
ResolveTargetsLocked right after the colour resolve is recorded (after the `[drawlog] ... resolve` line,
draw.cpp:17142), when `Lp3ProbeFrame(TextureFrameLocked())` (the first frame of a burst, key
`lp3_renut_diag_probe`, kInitOnly), probe (a) the destination (`dest->slot`, `dest->alloc_width/alloc_height`),
(b) the source surface (`SurfaceSampleSlotLocked(surface)`), and (c) for a 0x36 resolve, the 7e3 alias SyncColorViewLocked
encoded from (stash `latest` there). Use the barrier/flush sequence of QueueResolveReadbackLocked (draw.cpp:14843-14866),
one 64-byte record per probe in its own per-frame readback buffer (up to 96 records), and reset `g_bound.pipeline` and
`g_bound.framebuffer` afterwards. Log from CompleteResolveReadbacksLocked's slot (draw.cpp:14890), one line per record:
`[probe] frame F resolve #k {src va} {w}x{h} edram {f} -> {dst va} bias {b}: src max r g b a / mean r g b a / >1 >8 >=31 nan;
dst ...`.
Also probe (d) the 7e3 scene image right before the first additive light draw and right after the last one of each
shadowed group. One call from DrawLog when the draw's blend changes to or from 01000101 on BBCAB2F0 is enough.
What it decides: A2 (max > 32 in the fmt-26 chain), A3/B1/B2 (scene mean per light group; 44813D80 mean and min),
C (alpha = depth range in 44813AC0/44813A80), T1 (44813E00 NaN/huge counts). Compare frame 2455-like (white) with a
183-like (clean) burst.

I2 as built (2026-11-26, not yet built or run): no compute shader. A new host shader needs gpu.cmake and video.cpp, which
this round did not touch. Instead `lp3_renut_diag_value_probe` (bool, default false, kInitOnly; needs one of the burst
keys) copies 16 evenly spaced whole rows of each colour resolve's destination (level 0, host texture, before the fetch's
swizzle and exponent) into a per-slot 4 MB readback buffer, by the copy path of QueueResolveReadbackLocked, only in the
first frame of each burst. The rows are decoded on the CPU in CompleteResolveReadbacksLocked. One line a resolve:
`[probe] frame F resolve #k {src} WxH view V edram format E bias B rect (..) resolve bias R -> {dst} WxH host H guest
format G: N texels of 16 rows: max r g b a / min / mean / rgb >1 >8 >=31 / nan or inf`. A 0x36-view resolve into an
R10G10B10A2 destination is read as 7e3 ("read as 7e3"). Destinations that are not probed are logged with the reason:
handed over (the content is still in the target's image), a host format not decoded, or the buffer full (64 probes or
4 MB a frame). Skipped resolves (banjo_renut_resolve_skip) are not probed. Sources and the 7e3 alias are not probed: for
the scene, use the 0x36 resolve's destination 44813E00. Cost: two full barriers a row copy, in that one frame only.

I3. Occlusion answers in burst frames: in Answer() (occlusion.cpp:519-533), while a burst is active (an atomic flag set
by Lp3StartDrawLogBurstLocked), log every answer: `query {:08X} why {} draws {} host {} -> {}`. Up to 1024 lines per
burst. Read with the flare draws of the same frame: a flare whose query was a fallback is A1's evidence.

I5. Light constants: in DrawLog, for draws with blend 01000101 into a colour whose EDRAM format is 3 (7e3), log the
first 16 pixel float registers. Pass the draw's `ps_constants` (draw.cpp:13578) into DrawLog and read
`FloatConstants::Register(r)` (draw.cpp:3216), byte-swapped as PushFloatConstants does. Only the first 64 such draws
per burst. A radius of 0, a falloff exponent of 0 or a huge colour in a light that "fills" proves B2 against the game's
own data.

I6. Resolve line (draw.cpp:17142): add the source rect, the exponent bias and the destination's guest format
(`TextureFetch::FromHeader(*dest_format).Format()` when dest_format is given). This shows the partial 3F rectangles (T1)
and what the game asks the console's resolve to store.

## 7. Test-21 run plan (each toml change needs a restart; kInitOnly)
Toml base: `lp3_renut_diag_drawlog_on_capture = 4`, `lp3_renut_diag_probe = true`, Fix 1 in the build. Places: the
opening cutscene with the rig (uptime 107-136 s: 173-175), the icicle cave (uptime ~228 s: 179), and the rocks/mech
(uptime ~253 s / ~464 s: 180, 184). Press L3+R3 at the worst moment and once at a clean one.
1. Run A (baseline): the probes alone.
2. Run B: `lp3_renut_query_samples = 1`. If the rig's white disks shrink, A1 is confirmed. Then Fix 2 goes into the next build.
3. Run C (if the A probes show max > 32 in the fixed16 chain): H2's `lp3_renut_clamp_fixed16_out = true`.
4. Run D (heat-haze scene): `blur_renut_resolve_keep_dest = false` for T1.
Also recommended: `lp3_renut_occlusion_wait_us = 2000` and `lp3_renut_occlusion_budget_ms = 400` once Fix 2 exists (fps).

## 8. What this report did not establish
No pixel values exist in the t20 logs, so no hypothesis about brightness is proven. The pictures alone cannot tell
LP3's intended bloom and DOF from an emulation error. A console or Xenia reference shot of capture 175's cutscene
moment would settle A4 and C at no cost.
