# Lights, test 19: H1 (texture-fetch exponent adjust not applied)

Verdict: **REFUTED** (confidence high). The fetch exponent adjust is applied; the 10 s warning text is stale.

## 1. Evidence

- The warning is from banjo-nx 2026-10-20, before sasrt-nx's fix was merged:
  `app/src/renut_engine/gpu/banjo_renut_tuning.cpp:1675` ("which Renut does not apply") is printed from the counter
  `CountExpAdjust` (`render/textures.cpp:2131-2134`). Nothing checks whether the adjust is applied.
- It is applied: `render/draw.cpp:4578` (`BindingWords`):
  `int exponent = banjo::renut_gpu::TextureExpAdjustOn() ? int(i32(fetch.dword[3] << 13) >> 26) : 0;` put in
  texture_indices bits 20-25. The key is `sasrt_renut_texture_exp_adjust`, **default true**
  (`gpu/ultimate.cpp:178`), kInitOnly. The test 19 toml (`diagnostico/toml/lp3-20261126-040102.toml`) does not set it.
- The shaders apply it. Each fetch in `out/deko3d_shaders/glsl_opt/ps_*.glsl` ends in `* exp2(float(e))`, for example
  `ps_003383F3D4389D70.glsl:238/274`:
  `int _286 = g_sasrtConvKnown4 ? (int(g_sasrtConv4 << 19u) >> 26) : (int(g_UboShared.v[1u].x << 6u) >> 26);`.
  That expression reads bits 20-25 of texture_indices[0][4], or bits 7-12 of the spec word.
  - The spec word is consistent end to end: `draw.cpp:8165` packs `((word >> 20) & 63u) << 7`, `pipeline.cpp:514-533`
    passes it as constants 950+r and 978+(r-8), and `tools/deko3d_glsl_opt.py:1318` reads it.
  - The plain-fetch mask (`draw.cpp:7912`) skips the block only when all three words have bits 20-25 at 0.
  - The memo keeps the computed index word, keyed by all six fetch words, so a memo hit keeps the exponent too
    (`draw.cpp:4306-4316`, 5001-5025).
  - Only 6 of the 512 texture-sampling PS have no exp2 multiply. None of them appears in the test 17 draw log.
- What it pairs with: LP3's bloom chain resolves are biased, and the bias is applied too (`blur_renut_resolve_exp_bias`,
  default true, `draw.cpp:17184-17280`). The test 17 draw log, frame 4416:
  `resolve colour at BBCAB5F0 (320x180) -> texture 44823B80, flags EC000000` (bias -5) and
  `BBCA02F0 (640x360) -> 44823A80, flags F0000000` (bias -4). The logs of tests 15-19 confirm the first 4 biased
  resolves:
  `resolve of 320x180 with exponent bias -5 (times 0.03125; blur_renut_resolve_exp_bias)`. None of them has the
  ": not drawable here, copied without it" suffix.
  - Every exp-adjust count is positive ("0 negative"), so these are reads that undo the -5/-4.
  - The textures (fmt 26 = 16_16_16_16 and fmt 32) are read by the blur passes (PS A04ED5E6D96BF33F, 07DEB2C37E23A0EB,
    BB02F9F0A3C35ACE...) and by the tonemap PS 4D44F6C80CA0BDE1, which also samples the 7e3 scene 44823E40.
  - Net scale is resolve 2^-5 times fetch 2^+5, which is 1.
  - If the fetch scale were missing, bloom would be 32 times too DIM, never brighter. So H1 could not cause the white
    light even if it were true.
- Timing: in test 19 the counter fires only at 04:59:41, 05:00:41 and 05:07:56-05:08:36. The white-bloom captures
  161/162/165/167 (05:03:58-05:06:50) fall outside those windows. This is weak evidence, because the counter only
  sees memo misses.

## 2. Refuting in one run

Set `sasrt_renut_texture_exp_adjust = false` in the toml. If H1 were true (adjust not applied), nothing would change.
Since it is applied, bloom and glows should become about 32 times dimmer, and the whiteness that is bloom should mostly
disappear.

## 3. Permanent instrumentation (default off)

This is the residual risk next to H1: a biased resolve that fell to an unscaled copy while the fetch still applies +5
would make bloom **32 times too bright**. The existing log shows only the first 4 resolves.

(a) `render/draw.cpp`, at file scope next to `lp3_renut_view_spared_7e3` (about line 99, before `namespace renut::gpu`
at line 510):
```cpp
REXCVAR_DEFINE_BOOL(lp3_renut_diag_exp_adjust, false, "Banjo/Renut",
                    "lp3-nx diagnostic: each distinct texture bound with a fetch exponent adjust, and each distinct "
                    "biased colour resolve with its destination and path ([lp3 exp], 64 lines each). Off: none")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
```
In `ResolveTargetsLocked` (or its caller's resolve block), right after the existing
`if (exp_bias != 0) { static uint32_t logged = 0; if (logged++ < 4) RGPU_INFO(...); }` block (about line 17276), and
before `if (grid_alias && DrawSampleGridResolveLocked(`:
```cpp
        if (exp_bias != 0 && REXCVAR_GET(lp3_renut_diag_exp_adjust)) {
          static std::unordered_set<uint64_t> seen;
          const bool scaled = grid_alias || biased_slot != kInvalidDescriptor;
          if (seen.size() < 64 &&
              seen.insert(uint64_t(dest_texture_va) << 8 | uint64_t(uint32_t(exp_bias) & 63u) << 1 | (scaled ? 1u : 0u)).second)
            RGPU_INFO("[lp3 exp] resolve {}x{} -> texture {:08X} bias {} dest format {} {}", surface->width,
                      surface->height, dest_texture_va, exp_bias, u32(dest->host_format),
                      scaled ? "scaled" : "NOT SCALED (copied without the bias)");
        }
```
(`<unordered_set>` is already included at draw.cpp:25. `dest_texture_va`, `surface`, `dest`, `grid_alias` and
`biased_slot` are in scope there.)

(b) `render/textures.cpp`, at file scope before `namespace renut::gpu {` (line 36):
`REXCVAR_DECLARE(bool, lp3_renut_diag_exp_adjust);`. In `BindTextureLocked`, replace lines 2133-2134 with:
```cpp
  if (const int adjust = fetch.ExpAdjust()) {
    banjo::renut_gpu::CountExpAdjust(adjust);
    static const bool diag = REXCVAR_GET(lp3_renut_diag_exp_adjust);
    static std::unordered_map<uint64_t, int> seen;
    if (diag && seen.size() < 64 && seen.emplace(uint64_t(texture_va) << 8 | uint64_t(uint32_t(adjust) & 63u), adjust).second)
      RGPU_INFO("[lp3 exp] bind {:08X} page {:05X} fmt {} {}x{} exp adjust {} ({})", texture_va, fetch.BasePage(),
                u32(fetch.Format()), (fetch.dword[2] & 0x1FFFu) + 1, ((fetch.dword[2] >> 13) & 0x1FFFu) + 1, adjust,
                banjo::renut_gpu::TextureExpAdjustOn() ? "applied" : "NOT applied: key off");
  }
```
Also correct the stale warning text in `banjo_renut_tuning.cpp:1675-1676`, for example to "applied when
sasrt_renut_texture_exp_adjust is on".

How to read it: every bind's texture va with adjust +N should match a resolve line into the same va with bias -N
"scaled". A "NOT SCALED" line on a texture that is read with +N is a 2^N over-brightening.

## 4. Toml-only A/B (keys exist, kInitOnly)

- `sasrt_renut_texture_exp_adjust = false`: bloom about 32 times dimmer. Whiteness that remains is not from the bloom
  chain; it comes from the 7e3 scene, the tonemap or exposure.
- `blur_renut_resolve_exp_bias = false`: bloom 32 times brighter, up to the clamp. If the picture does not change, the
  biased resolves are not reaching the bloom textures.

## 5. Fix shape / what it explains

Nothing to fix for H1. It does not explain the white light, the haze or the trails.

Side observation for other hypotheses: the tonemap PS 4D44F6C80CA0BDE1 decodes the 7e3 scene by hand
(`x*8 -> floor/fract -> exp2 ... * 0.03125`, glsl_opt lines 991-1002). So it needs the raw 10-bit bits of the 0x36 view,
not float values. Its slot 2 is a 16x16 texture with guest hash 0000000000000000.
