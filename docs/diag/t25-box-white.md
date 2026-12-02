# LP3 test 25: why the query box never formed, the white "reflective sheet", facing-robot fps, DOF ×4 (read-only, 2026-11-27)

Nothing was built, edited or committed. Code lines refer to HEAD 8da63fe4 (test 25 = 8da63fe4 + the SD `shaders_all.pak`).
`occlusion.cpp` = app/src/renut_engine/gpu/render/occlusion.cpp, `queued.cpp` = app/src/renut_engine/gpu/backend/queued.cpp.
- L25 = `trabalho\diagnostico\logs-teste25`. The session ran 09:26:28-09:35:35. It has 28 L3+R3 captures (272-299), each one a
  drawlog burst, and 24 album shots (09:27:54-09:35:37). The captures and album shots are matched by time.
- Scripts and outputs are in `trabalho\diagnostico\t25-box-white\` (README.txt there).
- Labels: **M** = measured, **E** = estimate from measured numbers, **G** = inferred.

## 0. Verdict

| # | Finding | Confidence |
|---|---|---|
| **B1** | **GuestBox reads the wrong data.** VS 75B5565F is UE3's *batched* box shader. All four of its inputs are fetched by an index other than the vertex index (`kVertexInputBoundFetch`); fetch index 95 is only the microcode's placeholder. Its literal c254 = (0.25, 1/36) gives box b = vertex / 36. **POSITION1[b]** (origin) and **POSITION2[b]** (scale), both FLOAT3, come from the bound declaration's streams. The 36 corners come through a UBYTE4 index table (POSITION3) into an 8-corner FLOAT3 table (POSITION0). GuestBox instead reads 36 consecutive "positions" of stream 0 from element `first_vertex`. | 99 % (M: shader table, GLSL, variant spec constants) |
| B1a | The check that fails is the stride or range check at occlusion.cpp:426/430, before MakeBox. 100 % of the 545 974 query draws made no box. If stream 0 held per-box data, batches with ≥ 36 boxes would have made boxes. So stream 0 is a static table: the 4-byte index table fails `stride < 12` at :426, and the 96-byte corner table fails `end > size` at :430. Had it passed, every query would have got the same unit-cube box, one shared key for all of them. | 85 % (G from M) |
| **W1** | **The white "reflective sheet" is the DOF composite, and lens-flare light makes it worse.** Wherever DOF is on, B0A2's output is **1.4-3.25× brighter than the sharp image** (it should be about 1). DOF-free frames measure exactly 1.00. Capture 272 (ratio 3.25) is blown out white. Captures 297-299 (ratio 1.00-1.09) look normal. Album 23 (character white, 2.2) against album 24 (character normal, 1.09). | 90 % (M) |
| W2 | The lens flares (2798DBD4, E5C7, CC1F, A582; additive ONE/ONE, no depth test) are drawn into the scene colour **before** the DOF chain (draws 798-839, then 846 8737CA74 → 848 3A34 in frame 9400). Their veil is in B00, so the ×4 blur multiplies it in every out-of-focus area. That fits "white while a light is in view, the closer the more". | 80 % (M order; G effect) |
| **P1** | **Facing the rig/robot: the lens flares are ~70 % of the difference.** At 09:34:41-51 the GPU takes 37.8-41.2 ms (24.4 fps) and flares take 6.0-8.5 ms: 2798DBD4 5.5-7.7 ms at 8.7-11.6 draws a frame of ~400 kpx. Facing away at 09:35:01, the GPU takes 29.0 ms (29.1 fps) with 0.0 ms of flares. The remaining 2-4 ms are the rig's dynamic lights (+1.2-2.5 ms) and the base pass (+0.6-1.8 ms). | 85 % (M) |
| P2 | Flares can't drop while the occlusion fix is inert. Late answers lifted to 1 number 183 941 in t25 (54.8 % of late answers), against 206 314 (56 %) in t24, so t25 is unchanged. In the robot bursts (09:32:20-09:33:33), 42-157 answers out of 147-335 are a floored 1 and only 0-1 are fresh real answers. | 90 % (M) |
| **D1** | **DOF ×4 is inside draw 459's own GPU output.** The new after-draw readback of BBCAB5F0, taken before any resolve, gives rgb/a = 4.00 × B00 in 20 frames (3.94-4.03). Three suspects are refuted: the resolve (the readback equals BC0), the shared words (v[0].x exp 0, v[24].x 0, v[83].w FLT_MAX, the same in the pushed copy), and a pak/GLSL mismatch (the pak's 3A34 GLSL has the same SHA-1 as glsl_opt). Alpha is right and rgb alone is ×4. | ×4 location: 95 % (M); root cause: open |

### Exact fixes, ranked
1. **Whitening (no build): `lp3_renut_diag_dof_blur_scale = 0.25`** in lp3.toml. This key exists since 8da63fe4 (draw.cpp:173, applied at :18196-18198 and :18324-18326). It multiplies BC0's colour (rgb, not alpha) by 0.25 at the resolve right after 3A34, so rgb/a = mean(B00) and the composite ratio goes back to about 1. Check it on the console in captures like 272/289/296 (DOF scenes).
2. **Occlusion box (build): rewrite `GuestBox`, occlusion.cpp:408-456, to read POSITION1/POSITION2 at element `start_vertex / 36` through the declaration (§1.4).** This makes `box_zero_frames` act for the first time, and is the real fix for the light through bodies and the flare cost (t24 §2.3 #1: about −1 ms mean, −4 ms at the peaks). It also adds the why-none counters to the 10 s line (occlusion.cpp:1301).
3. Perf, after 2: cap or half-resolution the 2798DBD4 veil (t24 §2.3 #3, new key). At ~0.7 ms a draw, 14 draws are 9.8 ms (09:32:28).

## 1. The query box (B1)

### 1.1 What VS 75B5565F reads (M)
- **Shader table** (out/lp3_pc_cache/renut_gpu/shader_cache.cpp:10055 and the pak record, which are identical):
  - vertexInputOffset 4141 and 4 inputs, `{usage, index, fetch, format, flags, stride, offset}`: `{0,1,95,0,4,0,0}`, `{0,2,95,0,4,0,0}`, `{0,3,95,0,4,0,0}`, `{0,0,95,0,4,0,0}`;
  - floatConstants c0-c3 (the view-projection);
  - literal **c254 = (0x3E800000 0.25, 0x3CE38E39 1/36, 0, 0)**.
- **Flag 4** is `kVertexInputBoundFetch`. The xenosrecomp patch's vfetchBound comment says D3D patches the element's format, swizzle and stride into the fetch at bind time, so the microcode carries none. Per draw, draw.cpp:7683-7715 `DescribeBoundFetches` puts the declaration element's stream fetch index, offset/4, stride/4 and type in `SharedConstants::bound_fetch[i]` (UBO v[66+i]).
- **GLSL** (glsl_opt vs_75B5565FBC0392F8, the same as the pak):
  - `_291 = c254.y * vid` (vid = gl_VertexID + v[65].w, the guest index); `_304 = floor(_291)` = **box b**;
  - fetch 0 (v[66], POSITION1) and fetch 1 (v[67], POSITION2) at index b;
  - fetch 2 (v[68], POSITION3) at `floor(0.25 * (vid - 36b))`, one of 4 components picked by `(vid mod 36) mod 4`;
  - fetch 3 (v[69], POSITION0) at that picked value;
  - `pos.xyz = POSITION0 * POSITION2 + POSITION1` (GLSL lines 2298-2300), then × c0-c3.
- **Formats** (deko3d_variants.txt, spec constants 920-923 = type + 1):
  - 920 = 921 = 923 = 2761658 → 0x2A23B9 **FLOAT3** (format 57, 8in32) for POSITION1, POSITION2 and POSITION0;
  - 922 = 1712775 → 0x1A2286 = UBYTE4 integer (format 6) for POSITION3, the index table.
- **Draws**: `prim 4 count 36 -> vertices 36`, non-indexed, one per query (drawlog). So each query's box is element `start_vertex / 36` of the origin and scale streams.

### 1.2 Why "none" every time (M + G)
- The census `10 s boxes` line has "from the stream-0 vertex buffer" = 0 in every window, and "none" ≈ queries issued (276/276, 600/600, 734/738 …). Every query's first draw went through `GuestBox` and failed.
- `GuestBox` (occlusion.cpp:415-456) takes VertexFetch[17] (stream 0), the stride byte of stream 0, and **36 elements from `first_vertex`**, the first three words of each read as a position.
  - That is never this shader's data. The origin/scale are one element per box at index `start_vertex / 36`, possibly in another stream, and the corners are behind an index table.
  - The format checks (float, endian, 512 MB, GuestBytesReadable) are not the problem: the types are FLOAT3 and the fetch constant's endian is the one the GPU uses.
- **The failing check.**
  - If stream 0 held the per-box FLOAT3 data, a batch with ≥ 36 boxes would have passed the range check for b = 0 (bursts show 44-99 boxes a frame) and made a box from 36 origins. None did in 545 974 draws.
  - So stream 0 is one of the static tables. As the UBYTE4 index table (stride 4), it fails `stride < 12` at :426. As the 8-corner FLOAT3 table (96 bytes), it fails `end = 36b·12 + 432 > size` at :430.
  - The logs cannot tell which: there is no why-counter.
  - If the check had passed, every query would have got the unit cube's box, one key for all: worse than none.

### 1.3 Ruled out
`capture->vertices` (06b71bff) and stream 0 (8da63fe4) are both in "Já tentado". The new reason here is that the source is the declaration's POSITION1/2 at element `start_vertex / 36`, which neither of them read.

### 1.4 The fix (occlusion.cpp; queued.cpp:741-751 needs no change: it already passes `start_vertex` and `count`)
- Add the includes `renut_engine/gpu/guest/guest_records.h` (FindRecord), `renut_engine/gpu/guest/resources.h` (ShaderRecord, VertexDeclarationRecord) and `renut_engine/gpu/render/vertex_format.h` (BoundDeclType).
- Next to `g_boxes_*` (occlusion.cpp:289), add the reasons:
  `enum : u32 { kBoxNotUe3, kBoxNoDecl, kBoxNoElement, kBoxNotFloat3, kBoxRange, kBoxUnreadable, kBoxNotFinite, kBoxWhyCount }; std::atomic<uint64_t> g_box_why[kBoxWhyCount];`
- Replace occlusion.cpp:408-456 with the code below.
- Append the seven `g_box_why` counts, exchanged to 0, to the `10 s boxes` line at :1301, and rename "from the stream-0 vertex buffer" to "from the declaration (UE3 box VS)".

```cpp
// lp3-nx (2026-11-27, docs/diag/t25-box-white.md 1.4): VS 75B5565F (UE3's batched occlusion boxes; its literal c254.y =
// 1/36) draws box b = vertex / 36 at POSITION0 (a unit-cube corner, through POSITION3's index table) * POSITION2[b] +
// POSITION1[b]; every input is a bound fetch (the declaration's stream, offset and type). The box is origin +- |scale|.
constexpr uint64_t kUe3BoxVs = 0x75B5565FBC0392F8ull;
constexpr u32 kUe3BoxVertices = 36;

// FLOAT3 element 'e' of element index 'index' of its stream, as three big-endian words (MakeBox's form).
bool ReadFloat3(const u8 *device, const GuestVertexElement &e, u32 index, u8 out[12], u32 &why) {
  const u32 stream = u32(e.Stream);
  if (stream >= d3d::kMaxStreams) { why = kBoxNoElement; return false; }
  const u32 fetch = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexFetch)) +
                    u32(sizeof(d3d::VertexFetchConstant)) * d3d::StreamFetchIndex(stream);
  const u32 w0 = Be32(device + fetch), w1 = Be32(device + fetch + 4);
  const u32 stride = u32(device[d3d::kDeviceOffsetStreamStrides + stream]) * 4u;  // as DescribeBoundFetches' source
  const u32 base = w0 & ~3u, size = w1 & 0x3FFFFFCu, endian = w1 & 3u;
  const uint64_t begin = uint64_t(index) * stride + u32(e.Offset);
  if (!base || !stride || begin + 12 > size || uint64_t(base & 0x1FFFFFFFu) + begin + 12 > 0x20000000ull) {
    why = kBoxRange; return false;
  }
  const u8 *src = GuestPhysicalPtr<const u8>(base) + begin;
  if (!GuestBytesReadable(src, 12)) { why = kBoxUnreadable; return false; }
  for (u32 c = 0; c < 3; ++c) {
    u32 raw;
    std::memcpy(&raw, src + 4 * c, 4);
    const u32 v = endian == 2 ? __builtin_bswap32(raw) : endian == 1 ? ((raw & 0x00FF00FFu) << 8) | ((raw >> 8) & 0x00FF00FFu)
                : endian == 3 ? (raw << 16) | (raw >> 16) : raw;
    const float f = std::bit_cast<float>(v);
    if (!std::isfinite(f) || std::fabs(f) >= 1e7f) { why = kBoxNotFinite; return false; }
    out[4 * c] = u8(v >> 24); out[4 * c + 1] = u8(v >> 16); out[4 * c + 2] = u8(v >> 8); out[4 * c + 3] = u8(v);
  }
  return true;
}

Box GuestBox(u32 device_va, u32 first_vertex, u32 vertex_count) {
  u32 why = kBoxNotUe3;
  const u8 *device = GuestPtr<const u8>(device_va);
  const auto *vs = device ? FindRecord<ShaderRecord>(Be32(device + d3d::kDeviceOffsetVertexShader),
                                                     RecordKind::VertexShader) : nullptr;
  const VertexDeclarationRecord *decl = nullptr;
  const GuestVertexElement *origin = nullptr, *scale = nullptr;
  if (vs && vs->hash == kUe3BoxVs) {
    why = kBoxNoDecl;
    decl = FindRecord<VertexDeclarationRecord>(Be32(device + d3d::kDeviceOffsetVertexDeclaration),
                                               RecordKind::VertexDeclaration);
  }
  if (decl) {
    why = kBoxNoElement;
    for (const GuestVertexElement &e : decl->elements)
      if (e.Usage == 0 && e.UsageIndex == 1) origin = &e;
      else if (e.Usage == 0 && e.UsageIndex == 2) scale = &e;
  }
  auto float3 = [](const GuestVertexElement *e) {
    const u32 f = BoundDeclType(u32(e->Type)) & 0x3Fu;
    return f == 57 || f == 38;  // 32_32_32_FLOAT, 32_32_32_32_FLOAT
  };
  if (origin && scale && !(float3(origin) && float3(scale))) { why = kBoxNotFloat3; origin = nullptr; }
  if (!origin || !scale) { g_box_why[why].fetch_add(1, std::memory_order_relaxed); return {}; }
  const u32 b0 = first_vertex / kUe3BoxVertices;
  const u32 b1 = std::min(b0 + 7, (first_vertex + std::max<u32>(vertex_count, 1) - 1) / kUe3BoxVertices);
  u8 words[8 * 3 * 12];
  size_t n = 0;
  for (u32 b = b0; b <= b1; ++b) {
    u8 o[12], s[12];
    if (!ReadFloat3(device, *origin, b, o, why) || !ReadFloat3(device, *scale, b, s, why)) {
      g_box_why[why].fetch_add(1, std::memory_order_relaxed);
      return {};
    }
    for (int k = 0; k < 3; ++k) {  // origin - |scale|, origin + |scale|, origin (MakeBox takes 3 vertices at least)
      for (u32 c = 0; c < 3; ++c) {
        const float ov = std::bit_cast<float>(Be32(o + 4 * c)), sv = std::fabs(std::bit_cast<float>(Be32(s + 4 * c)));
        const u32 w = std::bit_cast<u32>(k == 0 ? ov - sv : k == 1 ? ov + sv : ov);
        u8 *d = words + 12 * n + 4 * c;
        d[0] = u8(w >> 24); d[1] = u8(w >> 16); d[2] = u8(w >> 8); d[3] = u8(w);
      }
      ++n;
    }
  }
  Box box = MakeBox(words, n * 12, 12);
  box.guest = box.on;
  return box;
}
```

- **Notes.**
  - `FindRecord` is a lookup that the game-thread hooks already use (D3DVertexShader_Bind_hook, shader.cpp:926). The records are made on the game thread, `ShaderRecord::hash` included (shader.cpp:754), and the declaration is bound at the draw, so it is alive.
  - A draw with no declaration set (`bound_declaration`, render-thread-owned) is counted `kBoxNoDecl`, not guessed.
  - MakeBox's key is then the box's centre and the hash of its extents, the same for the same primitive frame to frame. That is what the 06b71bff/8da63fe4 answer path expects, so `Answer` and `HarvestLocked` need no change.
  - Cost: two 12-byte reads a query, under 0.01 ms a frame.
- **Expected in the next log:**
  - "boxes made from the declaration" ≈ queries issued;
  - box hits and "answered their own box's count unfloored" > 0;
  - `lifted` falling from ~55 % of late answers;
  - flare ms falling toward t23 (1.3 mean).
  - If boxes are still 0, the new counters name the reason.

## 2. The white "reflective sheet" (W1, W2; probes25.txt, capsheet25_*.jpg, sheet25_*.jpg)

### 2.1 How much brighter the DOF composite is (M)
B0A2 writes 0.25 × B00 where BC0 is empty (exactly 1.00 in the DOF-free frames 7162, 13603, 13847 and 14200). A correct blur keeps the mean, so B0A2 mean ÷ (0.25 × B00 mean) should be about 1.

| capture / time | frame | composite ratio (r g b) | what the frame shows |
|---|---|---|---|
| 272 09:27:53 | 1824 | **3.25 3.23 3.16** | cutscene, character and background blown white (album 0) |
| 289 09:33:17 | 10674 | 3.19 3.21 3.21 | robot cutscene, washed |
| 291 09:33:34 | 11069 | 2.98 | robot with lamps (album 19) |
| 292 09:33:39 | 11206 | 2.78-2.84 | robot glare (album 20, the white robot) |
| 281/282 09:30:31-45 | 6079/6474 | 2.75-2.80 | snow field / cave fire |
| 286/287 09:32:20-29 | 9181/9400 | 2.36-2.48 | robot lamps in the fog (album 14-15) |
| 296 09:34:31 | 12584 | 2.16-2.24 | **character white** (album 23) |
| 297 09:34:42 | 12845 | **1.08** (296 of 5120 texels blurred) | **character normal** (album 24) |
| 298/299 09:35:20/35 | 13847/14200 | 1.00 (no DOF) | normal colours (album 26-27) |

- The DOF parameters are UE3's: c3 = (focus distance, 1/focus radius, exponent, min blur) and c4 = (max near blur, max far blur).
- They change by area and cutscene: focus 0-1200, near blur up to 1.0, far up to 0.85. So the sheet turns on and off as the camera enters DOF volumes or cutscene focus changes. It whitens out-of-focus parts: the near character and far objects.

### 2.2 Why lights make it worse (M order, G effect)
- In frame 9400 the flare elements draw into the scene colour BBCAB2F0 (draws 798-839, VS 073F81F1, blend 01000101 = ONE/ONE, dc 00700770). Then 5EEAA7F5 (bloom), then 8737CA74 downsamples to B00 (846), and then 3A34 (848) and B0A2 (850) run.
- The flare veil (2798DBD4, ~400 kpx a draw = ~78 % of the 960×540 target) is part of B00, so the ×4 blur multiplies it wherever DOF blurs.
- Hence "a light in view → objects and the character go white, the closer the more". With the light out of view the veil is gone, and only the plain ×4 blur of the scene is left.
- A582464A (full screen) is rare in t25: 0.1 ms in 2 windows.

### 2.3 Fix
1. `lp3_renut_diag_dof_blur_scale = 0.25` (lp3.toml, init-only; implemented in 8da63fe4, draw.cpp:170-177, 642-652, 18194-18198, 18324-18335). It multiplies BC0's rgb by 0.25 at the resolve right after 3A34. In frame 1824's chain the 7B54A951 blur then reads the scaled BC0, and the next resolve is not scaled again because `lp3_dof_writes != writes`.
   - E: the composite ratio goes from 1.4-3.25 back to about 1, and the flare veil in blurred areas drops ×4.
   - The log line "[LP3] DOF blur target … with its colour times 0.25" confirms it acts.
2. Occlusion fix §1.4, so covered sources stop adding veil.

## 3. Facing the robot: 20 vs 30 fps (cls25.txt, win25.txt, top25.txt; M)

| window | fps (10 s) | GPU ms | flares | of which 2798DBD4 | lights | base | shadow proj/save | what is in view |
|---|---|---|---|---|---|---|---|---|
| 09:32:18 | 29.7 | 24.2 | 0.6 | 0.48 (0.7 d/f) | 0.3 | 6.7 | 0.5 / 2.3 | before the robot |
| **09:32:28** | 28.3 → 25.8 | **36.1** | **12.0** | **9.76 (14.0 d/f, 422 kpx/d)** | 0.8 | 7.6 | 0.7 / 2.3 | robot lamps in the fog (album 14-15) |
| 09:32:38 | 28.0 | 35.0 | 6.3 | 4.69 (6.8 d/f) | 1.1 | 9.3 | 0.8 / 2.3 | |
| 09:33:29 | **21.8** | **43.0** | 4.5 | 3.86 (6.0 d/f) | 5.1 | 8.4 | 1.7 / 4.5 | robot cutscene (album 17-19); RT 16.2 ms, prepass 311 d/f |
| 09:33:39 | 23.3 | 38.2 | 5.1 | 3.56 | 5.6 | 5.1 | 1.6 / 4.1 | robot glare (album 20) |
| **09:34:41-51** | **24.4-25.7** | **37.8-41.2** | **6.0-8.5** | **5.46-7.72 (8.7-11.6 d/f, 383-405 kpx/d)** | 4.1-5.4 | 6.7-7.9 | 2.9-3.3 / 3.2-3.3 | the rig's lamps in the cave (album 24-25) |
| **09:35:01** | **29.1** | **29.0** | **0.0** | 0 | 2.9 | 6.1 | 2.7 / 3.2 | facing away |

- **Facing the rig against facing away** (09:34:41-51 against 09:35:01): GPU +8.8-12.2 ms. Lens flares account for **+6.0-8.5 ms (~70 %)**, the rig's own dynamic lights for +1.2-2.5 ms and the base pass for +0.6-1.8 ms.
  - 2798DBD4 costs ~0.65 ms a draw, because each draw shades a near-full screen whatever its intensity. A source floored to 1 costs as much as a visible one.
- **The robot cutscene (09:33:24-44) is a different profile.** The GPU takes 41-43 ms for many reasons together: base 8.4, post 5.8, lights 5.1, shadowed-light save 4.5, flares 4.5 and prepass 3.0 (311 draws a frame).
  - The game thread waits 2.4 s every 10 s on occlusion answers, and the fence wait (149 ms/10 s) is new in t25.
- **The opening (09:27:53-09:28:03, 18.3 fps)** is shadowed lights, not flares: lights 11-13 ms, shadow projection 6.4 ms, save/restore 5.3-7.5 ms, flares 0-0.7 ms.
- **Session** (cmp24_25.txt, gameplay windows with GPU > 20 ms):

  | | windows | fps mean | fps min | under 22 fps | GPU ms | flares mean (max) |
  |---|---|---|---|---|---|---|
  | t23 | 57 | 27.9 | 22.0 | 1 | 31.8 | 1.3 (9.2) |
  | t24 | 44 | 26.5 | 19.6 | 3 | 34.3 | 2.3 (13.1) |
  | t25 | 43 | 26.7 | 18.2 | 3 | 33.6 | 1.9 (12.0) |

  The routes differ, so treat the deltas as indicative. The occlusion change in t25 did nothing (§1).
- **Fixes:**
  - §1.4 (flares back toward t23: E −1 ms mean, −4 ms at the peaks);
  - then a cap or half resolution for 2798DBD4 (t24 §2.3 #3; up to 5-9 ms in these windows, A/B the look);
  - shadowed-light save/restore (2.3-6.2 ms, constant) is the next big item, unchanged since t21.

## 4. DOF ×4 (D1; probes25.txt)

### 4.1 Measured
- **The after-draw readback of 3A34's target** (BBCAB5F0, edram format 5, bias 5 held for the resolve, host 320×180 RGBA16F, before any resolve) gives rgb/a ÷ B00 = **4.00** in 20 frames with full coverage (3.94-4.03). Frames with partial coverage (2220, 2433, 4135-4907) give 3.0-6.4: there the per-texel ratio is averaged over fewer texels.
- The resolve to BC0 (#5) equals the readback exactly (max b clamps at 1), so the resolve adds nothing.
- **Shared words, this draw's and the pushed copy:**
  - v[0].x 100001A7 (exp 0, scale code 4); v[24].x 01A00000 (no gamma or bias); v[83].w 7F7FFFFF; v[34].z 1, v[34].w 7;
  - key 924 0, 925 0; blend skip 0; output trim FFF0 (nothing trimmed);
  - B0A2's slot 1 uses the same descriptor 100001A7 and sampler.
- **Pak against text:** the pak's 3A34F86A69F1CAB5 record has 0 inputs, 0 literals and floatConstants 0x18 (c3, c4), and its GLSL SHA-1 06fb2723… is the same as out/deko3d_shaders(_all)/glsl_opt/ps_3A34F86A69F1CAB5.glsl (pakget25.py).
- **The constants are UE3's DOF**, for example c3 = (148, 0.004, 1, 0) and c4 = (0.6, 0.85).
  - Alpha = W/4 with max 0.2124 = 0.85/4, and the minimum alpha is 0.0087 (frame 1824).
  - That small W needs taps with w ≈ 0.30-0.33 at 1×. Taps at 4× would saturate every texel, since 4 × B00's minimum w of 0.235 is beyond focus.
  - **So the taps are 1× and only rgb is 4×:** the executed shader gives rgb = mean·W where the GLSL says mean·W/4.

### 4.2 What is left (G)
The GLSL text that was shipped gives rgb/a = mean (`_952 = Σ·0.25`, `_987 = (_952.rgb·W, W)·0.25`), yet the GPU output has one ×0.25 missing on rgb. Everything between the text and the image is ruled out except the compiled binary of the variant actually used:
- spec 901 = 65520, 929 = 0, 904 = 1, 909 = 1, 913 = 1;
- or the 926/950/903/977 variants in deko3d_variants.txt;
- the 925 = 5 / 927 = 1 variants would put alpha at 1/32, which was not seen.

One diagnostic settles it, needing a PC tool run, not a console test: compile ps_3A34F86A69F1CAB5 with uam for that variant (the spec constants as #defines) and disassemble it. Check whether both 0.25 multiplies of rgb survive.
- If one is missing: a uam/NAK folding bug. The fix is to break the fold in the GLSL post-pass for this shader, for example by writing `_987` from a `precise` temporary, or to keep the 0.25 key.
- If both are present: the cause is outside the shader, and the next readback is B00's host image right before draw 459.

Until then, **`lp3_renut_diag_dof_blur_scale = 0.25` is the fix** (§2.3). It is exact for the measured factor: rgb only, after the draw, before the in-place blur.
