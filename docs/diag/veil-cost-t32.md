# Lens-flare veil cost (t32): which lever, and a live A/B recipe

R = `G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx`. Read-only study, no
build. M = measured or read from code/shader text, E = estimate, G = guess.

Goal: the "facing the rig's lamps" scene runs 22-25 fps (GPU 39-45 ms, handheld 960x540). `lp3_renut_skip_flare_veil`
gives +6 fps (GPU −11.75 ms) but removes the lights. We want most of that back without changing how the flares look.

## 0. Answer

- **Build now (small, exact, live): lever (a), a flare "cull" of draws whose output is provably 0.** Mode 2 adds a
  near-zero variant: drop a draw only when an upper bound of its output is below N/65536. About 150 lines in
  `render/draw.cpp` plus 2 lines in `lp3_bench_impl.h`. No shader, no new .cpp, no DKSH change.
  - It also gives the per-draw intensity census that perf-t21 I1 asked for. That census decides the next step.
- **Expected gain (E, unproven):** each veil draw costs 0.48-0.70 ms (perf-t21 §2.2: 7.62 ms / 15.8 draws to
  9.78 ms / 14). A hidden source has 2 veil elements, so it gives back ~1.0-1.4 ms; the ceiling is the skip's 11.75 ms.
  - With all lamps in view, their veils are probably not zero. Mode 1 may then gain little, and mode 2 with a
    1/1024 bound only removes the dim ones ("191 and 188: no strong glow visible", perf-t21 §2.2).
  - Evidence against big gains: in t24 F1 the mean flare cost **rose** (1.3 → 2.3 ms) once covered sources stopped
    answering 0. If UE3 drew zero-intensity quads, the cost would not depend on the answer, since the pixel cost does
    not depend on intensity. So UE3 probably skips or shrinks fully occluded elements. The census will show this in
    one run.
- **If the census shows bright veils on the lamps (the likely case), the lever that keeps the look and cuts most of
  the cost is (c), a half-resolution flare run: E −7…−9 ms.** It needs its own design pass (§3). (b), sRGB views, is
  rejected for now (§2).

## 1. Findings (with evidence)

### 1.1 What the two flare pixel shaders multiply (M, shader text)

`out/deko3d_shaders_all/glsl_opt/ps_2798DBD4B60CF4EE.glsl` (veil) computes:

- line 186: mask = slot 1 at `TEXCOORD0.xy` (binding 0 = descriptor word 388 = slot 1).
- line 217: dirt = slot 0 at the screen UV taken from `TEXCOORD5`, times `TEXCOORD1.x`.
- lines 204-211 and 235-256: the PWL de-gamma, for 1 channel of the mask and 3 of the dirt.
- line 267: `col = lum·c4.x + dirt·(1 − c4.x)`, with `lum = dot(dirt, c255.xyz)`.
- line 272: `r0.w = x·m·(1 − z²) + z²·y·m ≤ m ≤ 1` (x, y, z are saturated).
- lines 274-277: `out.rgb = r0.w · col · c3.x · c0.x · TEXCOORD1.w · TEXCOORD2.w · TEXCOORD4.w`, and `out.a = 0`.
- The shader has no step or max on intensity (as t24 L2 says). Its `main` never reads `gl_FragCoord`, `g_PixelOrigin` or
  `g_ViewportSize`: the screen UV comes from the interpolated clip position `TEXCOORD5` (HLSL
  `early_alpha_hlsl/ps_2798dbd4b60cf4ee.hlsl:1910-1916`). Relevant to (c).

`glsl_opt/ps_E5C7F46D1B7FBDDF.glsl:189-194`:

- `out.rgb = TEXCOORD1.w · TEXCOORD1.rgb · (1 − TEXCOORD2.y) · (1 − TEXCOORD2.z) · tex0.rgb · c3.x · c4.w · c5.x · c0.x · TEXCOORD4.w`.
- `tex0` is one gamma fetch at `TEXCOORD0`, with 3 PWL channels (lines 160-183).

`glsl_opt/vs_073F81F192F18BFA.glsl`:

- Inputs: POSITION0, TANGENT0 (size), BLENDWEIGHT0 (rotation), TEXCOORD0-2. This is UE3's `FLensFlareVertex`.
- Lines 247-248: TEXCOORD1 and TEXCOORD2 are **passed through unchanged** from the vertex stream. So their `.w`, `.rgb`,
  `.y` and `.z` at the 4 vertices are exactly what the pixel shader interpolates. Interpolating four zeros gives
  exactly 0.
- Line 250: TEXCOORD4.w (`_533.x`) is computed in the VS (fog/scatter, branches 138-199). The CPU cannot read it. It is
  not needed for the exact rule; the near-zero bound assumes it is ≤ 1 (G: a transmittance).

So a draw is **exactly zero** when every channel of every pixel is zero, which holds if any one of these is true:

- **2798:** c0.x = 0, or c3.x = 0, or TEXCOORD1.w = 0 at all vertices, or TEXCOORD2.w = 0 at all vertices.
- **E5C7:** any of c0.x, c3.x, c4.w, c5.x = 0, or TEXCOORD1.w = 0 at all vertices, or TEXCOORD1.rgb = 0 at all
  vertices.
- `(1 − TEXCOORD2.y/z)` is not used for the exact rule: interpolating 1.0 can give 0.99999994. It is used only in the
  bound.
- Every value read must be finite. A NaN/Inf times 0 is NaN. The 7e3 clamp (`dk_clamp7e3`, constant 990) would map it
  to 0 anyway, but we keep those draws to be safe.

Upper bound on any output channel, for mode 2. It assumes TEXCOORD4.w ≤ 1 and a sampled texel ≤ 2^max(0, exp):

- **2798:** `B = |c0.x·c3.x| · max|t1.w| · max|t2.w| · (|c4.x|·Σ|c255.xyz| + |1 − c4.x|) · R`
- **E5C7:** `B = |c0.x·c3.x·c4.w·c5.x| · max|t1.w| · max(max|t1.r|, max|t1.g|, max|t1.b|) · max|1 − t2.y| · max|1 − t2.z| · R`
- R = Π over the sampled slots of `2^max(0, ExpAdjust)`. R = ∞ (keep the draw) when a slot is an integer or float
  format, because its texels can exceed 1.

### 1.2 Where the data is available on the CPU (M, code)

- Flares are Begin*Vertices draws (perf-t21 I1, `backend/queued.cpp:1223 FlushDeferredVertices`).
  - Their stream 0 is `call.up_vertices`, a renderer-owned copy "taken when the game's data was complete"
    (`render/draw.h:58-65`).
  - Plain vertex buffers are read later, at KickOff (`draw.h:68-73`), so reading them in DrawStateLocked could race.
    The recipe reads **only** the UP copy; anything else counts as "not read" and is drawn.
- `GetStreamSource` (`draw.cpp:6137-6213`) returns the UP data, stride and endian (`kUpEndian = 2`, `draw.cpp:806`).
- The declaration is resolved in `DrawStateLocked` (`draw.cpp:13912-13931`). Its host layout
  (`VertexDeclarationRecord::layout`, `guest/resources.h:41`) holds each element's `HostVertexElement`: usage,
  usage_index, guest_offset, host_format, conversion (`vertex_format.h:73-87`).
- `ConvertVertices(elements, count, host_stride, …)` (`vertex_format.h:118`) decodes an element exactly as the GPU
  will see it. Expanded elements come out as R32G32B32A32_FLOAT (`vertex_format.cpp:611-616`); passthrough elements
  keep their host format.
- Pixel constants as the shader reads them, literal override included: the diag-ps reader, `draw.cpp:10696-10711`
  (`FloatConstants::Register`, `g_activeShaderLiterals`). `DrawFloatConstants(device_state, replay, true)` is at
  `draw.cpp:3459`.
- Texture fetch words: `DeviceTextureFetch(device.dev(), r)` (`draw.cpp:13995`). It has `Format()`, `ExpAdjust()`,
  and `dword[3] & 1` for an integer number format.
- The existing hooks:
  - cvar and mirror: `draw.cpp:161-172`;
  - `Lp3SkipFlare`: `draw.cpp:11544-11548`;
  - fast-path reroute: `draw.cpp:12025-12028`;
  - drop and count: `draw.cpp:13899-13909`;
  - the bench counter: `Lp3FlareDropped()`, `draw.cpp:11553`.

## 2. The levers compared

| lever | ms saved (E) | visual risk | size | verdict |
|---|---|---|---|---|
| (a) mode 1: exact-zero cull | 0 … 11.75; ~1.0-1.4 per hidden source; probably small with all lamps visible | none by construction | ~150 lines, draw.cpp + bench | **build now** |
| (a) mode 2: bound < N/65536 | adds the dim veils; at 8/65536 still invisible: 16 culled draws sum to < 1/512, one 7e3 step at black | none at 8; maybe a faint haze at 64 (1/1024) or more | same code | **build now, bench 8 and 64** |
| (b) host sRGB views for gamma fetches (PS list) | 2798 −40-45 % of its ALU ≈ −4 ms; E5C7 ≈ −0.5 | **visible**: see the curve below | large | reject now |
| (b') exact linearised copies (PWL per texel into RGBA16, plain fetch 926) | same as (b) | tiny (only the order of filter and de-gamma changes) | large: GPU pass, cache, binding, sampler word | later, only if (c) fails |
| (c) half-res flare run (perf-t21 F2b) | 2798 9.8 → ~2.5 + 0.3 composite; E5C7 1.6 → 0.4: **−7…−9 ms** | small (soft sprites; the dirt texture slightly softer) | medium-large | **next, after the census** |
| (c') scissor to the mask's non-zero area | unknown (needs the mask content and the rotated sprite's screen box) | none | large | no |
| (d) GLSL early-out where mask = 0 | ∝ the mask's zero area | none | shader pak and DKSH rebuild, not live | no |

(b), evidence:

- `grep SRGB` in `app/src/renut_engine/gpu/render` finds **0 matches**. The only sRGB code is a CPU helper,
  `d3d/hooks/device.cpp:1148 GammaSRGB`. So host formats, views and texture memos would all need sRGB plumbing.
- The curves differ (M, computed from `renutPWLGammaToLinear`, `ps_2798….hlsl:311-322`, against IEC sRGB):

  | gamma in | PWL | sRGB | sRGB vs PWL |
  |---|---|---|---|
  | 0.125 | 0.031 | 0.014 | −55 % |
  | 0.25 | 0.062 | 0.051 | −18 % |
  | 0.50 | 0.248 | 0.214 | −14 % |
  | 0.75 | 0.498 | 0.522 | +5 % |

  The veil's soft edges and dim regions would come out visibly darker. That fails "keep the flares looking right".
- The ALU share follows shader-cost-t14 §1: about 14 operations per PWL channel, and 4 channels in 2798. Removing the
  PWL works through the existing plain-fetch spec constant 926 (`SasrtPlainFetchMask`, `draw.cpp:8136-8159`) once the
  slot's gamma bits are clear. The variant is compiled by the run-time uam (shader-cost-t14 §2), so no DKSH rebuild is
  needed, only the first-use compile.

(c), constraints verified here:

- Neither flare PS reads the pixel position or viewport constants (§1.1), and the VS outputs clip space. So a
  half-size viewport over a half-size target gives the same image at half resolution, with no shader change.
- Additive ONE+ONE with no depth test commutes, so one composite per run is exact up to filtering (perf-t21 F2b).
- The remaining work is target and run plumbing in draw.cpp: BindTargets, the fast path's target branch, the run end
  before any resolve or other draw, and a composite through the DrawResolveCopy family.
- perf-t21 F2b's line anchors (~2612, ~16408) were **not re-verified** here. That needs a dedicated Opus pass.

## 3. Recipe: `lp3_renut_flare_cull` (mode 0 off, 1 exact zero, 2 zero or under the bound)

All in `app/src/renut_engine/gpu/render/draw.cpp` unless noted. No new file.

### 3.1 Cvars and atomic mirrors: after line 172 (`std::atomic<uint64_t> g_lp3_flare_dropped{0};`)

```cpp
// lp3-nx (2026-11-28, docs/diag/veil-cost-t32.md): the lens-flare draws (2798DBD4B60CF4EE veil, E5C7F46D1B7FBDDF) whose
// output is 0 at every pixel (a zero vertex intensity or constant factor, read on the CPU from the Begin*Vertices copy)
// are dropped (1); 2 also drops those whose output is provably under lp3_renut_flare_cull_min_q16 / 65536. Live.
REXCVAR_DEFINE_INT32(lp3_renut_flare_cull, 0, "Banjo/Renut",
                     "lp3-nx: lens-flare draws dropped when their output is provably 0 (1) or under "
                     "lp3_renut_flare_cull_min_q16 / 65536 (2). 0: off. Live")
    .range(0, 2);
std::atomic<int32_t> g_lp3_flare_cull{0};
static const bool g_lp3_flare_cull_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_flare_cull", [](std::string_view, std::string_view v) {
    g_lp3_flare_cull.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 2), std::memory_order_relaxed);
  });
  return true;
}();
REXCVAR_DEFINE_INT32(lp3_renut_flare_cull_min_q16, 8, "Banjo/Renut",
                     "lp3_renut_flare_cull 2: the bound (in 1/65536 of linear colour) under which a flare draw is "
                     "dropped. 8 = 1/8192: 16 such draws stay under one 7e3 step at black. Live")
    .range(1, 65536);
std::atomic<int32_t> g_lp3_flare_cull_min{8};
static const bool g_lp3_flare_cull_min_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_flare_cull_min_q16", [](std::string_view, std::string_view v) {
    g_lp3_flare_cull_min.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 1, 65536),
                               std::memory_order_relaxed);
  });
  return true;
}();
```

The default is 0 in this build. Flip it to 1 only after the bench and a screenshot A/B. Mode 1 is exact by
construction, but the code is new.

### 3.2 Route the two PSs off the fast path: next to `Lp3SkipFlare` (after line 11548, same anonymous namespace)

```cpp
// lp3-nx (2026-11-28, veil-cost-t32.md): the flare draws the cull looks at (DrawStateLocked; FastDrawLocked sends them).
inline bool Lp3FlareCullOn(uint64_t h) {
  return g_lp3_flare_cull.load(std::memory_order_relaxed) != 0 &&
         (h == 0x2798DBD4B60CF4EEull || h == 0xE5C7F46D1B7FBDDFull);
}
```

At line 12027, extend the condition:

```cpp
  if (device_ps && (Lp3SkipPsListed(device_ps->hash) || Lp3SkipFlare(device_ps->hash) ||
                    Lp3FlareCullOn(device_ps->hash))) [[unlikely]]
    return FastMiss(kFastSpecial);
```

Cost: about 47 draws a frame take the full path (render-thread CPU, E < 0.5 ms a frame). The scene is GPU-bound.

### 3.3 The cull: new static functions just above `bool DrawStateLocked(` (line 13852)

```cpp
// lp3-nx (2026-11-28, docs/diag/veil-cost-t32.md): the lens-flare cull. Float constant r, component c, as pixel shader
// 'ps' reads it: its literal if it defines one, else the draw's register (as the diag ps line, ~10696-10711).
static float Lp3PsConst(const ShaderRecord &ps, const FloatConstants &k, u32 r, u32 c) {
  u32 w[4];
  std::memcpy(w, k.Register(r), sizeof(w));
  for (u32 j = 0; j < 4; ++j)
    w[j] = __builtin_bswap32(w[j]);
  if (const ShaderCacheEntry *e = ps.entry) {
    for (u32 i = 0; i < e->literalCount; ++i) {
      const ShaderLiteral &l = g_activeShaderLiterals[e->literalOffset + i];
      if (l.reg == r) {
        std::memcpy(w, l.value, sizeof(w));  // host-order words
        break;
      }
    }
  }
  return std::bit_cast<float>(w[c]);
}

enum Lp3FlareRead : u32 { kFlareReadOk, kFlareReadNotUp, kFlareReadNoElement, kFlareReadFormat, kFlareReadCount };

// TEXCOORD<index> of the draw's vertices as the vertex shader receives them (missing components 0, w 1), at most 8.
// Only a Begin*Vertices / Draw*UP draw (its stream 0 is the renderer's complete copy, draw.h DrawCall::up_vertices); a
// plain vertex buffer is read at KickOff, later than this. 'why' when false.
static bool Lp3FlareTexcoord(const VertexDeclarationRecord &decl, const GuestDevice &device, const DrawCall &call,
                             const ShaderRecord &vs, const u32 *shader_strides, u8 index, float (*out)[4], u32 &why) {
  if (!call.up_vertices || call.indexed || call.tessellation || !call.count || call.count > 8) {
    why = kFlareReadNotUp;
    return false;
  }
  const HostVertexElement *el = nullptr;
  for (const HostVertexElement &e : decl.layout.streams[0].elements) {
    if (e.usage == 5 /* D3DDECLUSAGE_TEXCOORD */ && e.usage_index == index) {
      el = &e;
      break;
    }
  }
  if (!el) {
    why = kFlareReadNoElement;
    return false;
  }
  const StreamSource src = GetStreamSource(device, call, vs, shader_strides, 0);
  if (!src.data || !src.stride || el->guest_offset >= src.stride || el->host_size == 0 || el->host_size > 16 ||
      uint64_t(call.start_vertex) + call.count > src.vertex_count) {
    why = kFlareReadNotUp;
    return false;
  }
  HostVertexElement one = *el;
  one.host_offset = 0;
  alignas(16) u8 host[8 * 16] = {};
  ConvertVertices(&one, 1, one.host_size, src.data + uint64_t(call.start_vertex) * src.stride, src.stride, call.count,
                  src.endian, host);
  for (u32 v = 0; v < call.count; ++v) {
    const u8 *p = host + v * one.host_size;
    float f[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    switch (one.host_format) {
      case plume::RenderFormat::R32G32B32A32_FLOAT: std::memcpy(f, p, 16); break;
      case plume::RenderFormat::R32G32B32_FLOAT: std::memcpy(f, p, 12); break;
      case plume::RenderFormat::R32G32_FLOAT: std::memcpy(f, p, 8); break;
      case plume::RenderFormat::R32_FLOAT: std::memcpy(f, p, 4); break;
      case plume::RenderFormat::R8G8B8A8_UNORM:
        for (u32 j = 0; j < 4; ++j)
          f[j] = float(p[j]) / 255.0f;
        break;
      default:
        why = kFlareReadFormat;  // (logged once below with the format)
        return false;
    }
    std::memcpy(out[v], f, sizeof(f));
  }
  why = kFlareReadOk;
  return true;
}

// The largest value a sampled texel can have after the shader's conversion (2^max(0, exponent) for a fraction format
// that holds 0..1), or infinity (an integer number format, a float format, anything not listed).
static double Lp3FlareTextureRange(const GuestDevice &device, const ShaderRecord &ps) {
  double range = 1.0;
  for (u32 bits = ps.entry ? ps.entry->textureFetchMask : 0u; bits; bits &= bits - 1) {
    const TextureFetch f = DeviceTextureFetch(device.dev(), u32(std::countr_zero(bits)));
    if (f.dword[3] & 1u)
      return INFINITY;
    switch (u32(f.Format())) {
      case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 10: case 14: case 15:  // 8, 1555, 565, 655, 8888,
      case 18: case 19: case 20: case 49: case 50: case 51: case 52: case 53: case 54:  // 2_10_10_10, 8_A, 8_8, ...,
      case 58: case 59:                                                                  // DXT1-5, DXN, DXT3A/5A
        break;
      default:
        return INFINITY;
    }
    range *= std::exp2(double(std::max(0, int(f.ExpAdjust()))));
  }
  return range;
}

struct Lp3FlareCensus {
  uint64_t seen[2], zero[2], low[2], kept[2], hist[2][7], why[kFlareReadCount];
};
Lp3FlareCensus g_lp3_flare_census{};

// 0: draw it; 1: its output is 0 at every pixel; 2: under the bound (mode 2 only).
static int Lp3FlareCull(const ShaderRecord &ps, const ShaderRecord &vs, const VertexDeclarationRecord &decl,
                        const GuestDevice &device, const DrawCall &call, const u32 *shader_strides,
                        const u8 *device_state, const ReplayConstants *replay) {
  const int mode = g_lp3_flare_cull.load(std::memory_order_relaxed);
  const bool veil = ps.hash == 0x2798DBD4B60CF4EEull;
  const u32 k = veil ? 0u : 1u;
  Lp3FlareCensus &cs = g_lp3_flare_census;
  ++cs.seen[k];
  const FloatConstants pc = DrawFloatConstants(device_state, replay, true);
  auto C = [&](u32 r, u32 c) { return Lp3PsConst(ps, pc, r, c); };
  bool finite = true, zero = false;
  double bound = 1.0;
  auto factor = [&](double v) {
    if (!std::isfinite(v))
      finite = false;
    if (v == 0.0)
      zero = true;
    bound *= std::fabs(v);
  };
  factor(C(0, 0));
  factor(C(3, 0));
  if (!veil) {
    factor(C(4, 3));
    factor(C(5, 0));
  }
  float t1[8][4], t2[8][4];
  u32 why1 = 0, why2 = 0;
  const bool have1 = Lp3FlareTexcoord(decl, device, call, vs, shader_strides, 1, t1, why1);
  const bool have2 = Lp3FlareTexcoord(decl, device, call, vs, shader_strides, 2, t2, why2);
  ++cs.why[have1 ? why2 : why1];
  // max over the vertices of |t[v][c] - sub|
  auto vmax = [&](const float (*t)[4], u32 c, float sub) {
    double m = 0.0;
    for (u32 v = 0; v < call.count; ++v) {
      const double x = double(t[v][c]) - double(sub);
      if (!std::isfinite(x))
        finite = false;
      m = std::max(m, std::fabs(x));
    }
    return m;
  };
  if (have1) {
    factor(vmax(t1, 3, 0.0f));  // TEXCOORD1.w, both shaders
    if (!veil)
      factor(std::max({vmax(t1, 0, 0.0f), vmax(t1, 1, 0.0f), vmax(t1, 2, 0.0f)}));  // E5C7: TEXCOORD1.rgb
  } else {
    bound = INFINITY;
  }
  if (have2) {
    if (veil) {
      factor(vmax(t2, 3, 0.0f));  // TEXCOORD2.w
      const double c4 = C(4, 0), s255 = std::fabs(C(255, 0)) + std::fabs(C(255, 1)) + std::fabs(C(255, 2));
      bound *= std::fabs(c4) * s255 + std::fabs(1.0 - c4);
    } else {
      bound *= vmax(t2, 1, 1.0f) * vmax(t2, 2, 1.0f);  // (1 - TEXCOORD2.y)(1 - TEXCOORD2.z): bound only, not exact
    }
  } else {
    bound = INFINITY;
  }
  bound *= Lp3FlareTextureRange(device, ps);
  if (!finite)
    bound = INFINITY;
  int verdict = 0;
  if (zero && finite)
    verdict = 1;
  else if (mode == 2 && bound * 65536.0 < double(g_lp3_flare_cull_min.load(std::memory_order_relaxed)))
    verdict = 2;
  if (verdict == 1) {
    ++cs.zero[k];
  } else if (verdict == 2) {
    ++cs.low[k];
  } else {
    ++cs.kept[k];
    // the kept draws' bound: <1/8192, <1/1024, <1/128, <1/16, <1, >=1, unknown (infinite)
    const u32 b = !std::isfinite(bound) ? 6u
                  : bound < 1.0 / 8192 ? 0u : bound < 1.0 / 1024 ? 1u : bound < 1.0 / 128 ? 2u
                  : bound < 1.0 / 16 ? 3u : bound < 1.0 ? 4u : 5u;
    ++cs.hist[k][b];
  }
  // Once per shader: how its two elements come in (host format, conversion), for the record.
  static bool described[2] = {};
  if (!described[k]) {
    described[k] = true;
    std::string s;
    for (u8 idx = 1; idx <= 2; ++idx) {
      for (const HostVertexElement &e : decl.layout.streams[0].elements) {
        if (e.usage == 5 && e.usage_index == idx)
          s += fmt::format(" TEXCOORD{}: guest offset {} host fmt {} conv {} size {};", idx, e.guest_offset,
                           int(e.host_format), int(e.conversion), e.host_size);
      }
    }
    RGPU_INFO("[LP3 flare] ps {:016X}: up {} count {} prim {} indexed {};{} read {}/{}", ps.hash,
              call.up_vertices != nullptr, call.count, call.primitive, call.indexed, s, why1, why2);
  }
  // The 10 s line.
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  if (now - last >= std::chrono::seconds(10)) {
    last = now;
    for (u32 i = 0; i < 2; ++i) {
      const auto &h = cs.hist[i];
      RGPU_INFO("[LP3 flare] 10 s {}: mode {} min {}/65536; {} draws, dropped {} zero + {} under min, kept {} (bound "
                "<1/8192 {}, <1/1024 {}, <1/128 {}, <1/16 {}, <1 {}, >=1 {}, unknown {})",
                i ? "E5C7F46D" : "veil 2798DBD4", mode, g_lp3_flare_cull_min.load(std::memory_order_relaxed),
                cs.seen[i], cs.zero[i], cs.low[i], cs.kept[i], h[0], h[1], h[2], h[3], h[4], h[5], h[6]);
    }
    RGPU_INFO("[LP3 flare] 10 s reads: ok {}, not a Begin*Vertices copy {}, no TEXCOORD1/2 element {}, host format "
              "not decoded {}", cs.why[kFlareReadOk], cs.why[kFlareReadNotUp], cs.why[kFlareReadNoElement],
              cs.why[kFlareReadFormat]);
    cs = {};
  }
  return mode == 1 && verdict == 2 ? 0 : verdict;
}
```

Notes for the coder:

- Check the `plume::RenderFormat` enumerator names in plume's types header (R32G32B32_FLOAT, R32G32_FLOAT, R32_FLOAT,
  R8G8B8A8_UNORM). Drop any case that does not exist; an undecoded format only counts as "host format not decoded".
- `std::max({…})` needs `<algorithm>` (already used in draw.cpp). `std::bit_cast` needs `<bit>` (already used:
  `std::countr_zero`).
- `ShaderLiteral::value` is copied with memcpy exactly as at line 10706.
- If `TextureFetch::ExpAdjust()` returns an unsigned or bitfield type, cast through `int32_t` as line 10733 does for
  the index word.
- `call.primitive` and `call.count` are logged only once per shader, for the record.

### 3.4 The call: in `DrawStateLocked`, right after the `if (!vs || !declaration) { … return false; }` block

The block ends at line 13955.

```cpp
  // lp3-nx (2026-11-28, docs/diag/veil-cost-t32.md): a lens-flare draw whose output is provably 0 (or under the bound).
  if (ps && Lp3FlareCullOn(ps->hash)) [[unlikely]] {
    if (Lp3FlareCull(*ps, *vs, *declaration, device, call, shader_strides, device_state, replay)) {
      g_lp3_flare_dropped.store(g_lp3_flare_dropped.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
      return true;
    }
  }
```

- `g_lp3_flare_dropped` is the counter the bench already reports as "flare draws dropped/frame".
- With `lp3_renut_skip_flare_veil` on, the earlier drop at 13902 wins and the cull never runs.

### 3.5 Bench: `app/src/lp3_bench_impl.h:106-107`, the int whitelist

```cpp
  } else if (name == "lp3_renut_occlusion_budget_ms" || name == "lp3_renut_occlusion_wait_us" ||
             name == "lp3_renut_occlusion_box_lag_frames" || name == "lp3_renut_flare_cull" ||
             name == "lp3_renut_flare_cull_min_q16") {  // lp3-nx (2026-11-28, veil-cost-t32)
```

### 3.6 Append to `tools/lp3_bench.toml` (then copy it by hand to `/switch/lp3-nx/lp3_bench.toml`)

```toml
[[test]]
id = 6
name = "FLARE CULL ZERO"
help = "LENS FLARE DRAWS OF ZERO OUTPUT DRAWN / DROPPED (EXACT). FACE THE RIG'S LAMPS, ALSO WITH A LAMP HIDDEN."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_flare_cull = 0 }, { lp3_renut_flare_cull = 1 }]

[[test]]
id = 7
name = "FLARE CULL 1/8192 1/1024"
help = "FLARES UNDER A BOUND DROPPED: OFF, 8/65536, 64/65536. FACE THE RIG'S LAMPS. TAKE A SCREENSHOT IN EACH STEP."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_flare_cull = 0 }, { lp3_renut_flare_cull = 2, lp3_renut_flare_cull_min_q16 = 8 }, { lp3_renut_flare_cull = 2, lp3_renut_flare_cull_min_q16 = 64 }]
```

Test 6 is 7 windows ≈ 2.8 min; test 7 is 10 windows ≈ 4 min. Run test 1 (skip) in the same spot as the ceiling.

## 4. What the logs should show

- Once per shader, at the first flare draw with the cull on:
  - Expected:
    `[LP3 flare] ps 2798DBD4B60CF4EE: up true count 4 prim 6 indexed false; TEXCOORD1: … host fmt <R32G32B32A32_FLOAT> conv 0 size 16; TEXCOORD2: … size 16; read 0/0`.
    `up false` or a read code other than 0 means the CPU cannot see these draws' data. The cull then never drops
    anything, and "not a Begin*Vertices copy" grows.
- Every 10 s, two `[LP3 flare] 10 s veil 2798DBD4 / E5C7F46D` lines plus one `reads` line:
  - `draws` ≈ 14×fps×10 for the veil (≈ 3500 at 25 fps) and ≈ 29×fps×10 for E5C7;
  - `dropped N zero`: the exact gain. Each veil draw dropped ≈ 0.5-0.7 ms of GPU in that frame;
  - the kept histogram: if most kept veil draws are `<1/128` or below, test 7's 64/65536 step is worth a screenshot
    look. If most are `<1` or `>=1`, the lamps' veils are bright and the cull cannot help this scene: go to (c).
- Bench, test 6:
  - `[LP3 bench] test 6 step k/7 lp3_renut_flare_cull=1 end … GPU X ms/frame … flare draws dropped D/frame`;
  - the paired line `paired B lp3_renut_flare_cull=1 - neighbouring A: fps …; GPU ms …`.
  - Expect about `GPU ms −0.6 × (veil draws dropped/frame)`, and 0 if D ≈ 0.
- Bench, test 7: the same pairs for B (8) and C (64). B should look identical to A in screenshots. Judge C by eye in
  the dark areas around the rig.

## 5. Decision after one run

- **D (veil) ≥ ~7/frame in the lamp scene:** set `lp3_renut_flare_cull = 1` (or 2 with 8) as the default in
  `lp3.toml` / the cvar, and stop here.
- **D small, histogram mostly `<1` or `>=1`:** the cost is real lit veil pixels. The next build is (c), the half-res
  flare run, in its own Opus design pass. The constraints are verified in §2; the run detection and target binding are
  still open.
- (b) only with the exact (b') variant, and only if (c) proves impractical.
