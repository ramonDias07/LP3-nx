# t45: UE3 downsampled translucency + particle alpha discard (2026-11-29, read-only, Opus; recipe for Sonnet)

Two independent parts, each behind its own live cvar, **both default ON for the test** (turned off in the toml if bad).
Plan: light. No generated-code edit, no codegen, no post_codegen. Only `app/src/lp3_bench_impl.h`,
`app/src/renut_engine/gpu/render/draw.cpp`, `tools/lp3_bench.toml` and three new scripts.
Sources: explosions-research.md items 2 and 4, t42-system-settings.md, generated `app/generated/renut_recomp.*.cpp`
(asm comments), `out/renut_image.bin` (strings), `out/deko3d_shaders/glsl_opt/ps_*.glsl`.

---------------------------------------------------------------------------------------------------------------------
## A. UE3 downsampled translucency (GSystemSettings +96 / +100)

### A.1 What the code does (proved from the readers)
GSystemSettings = 0x8374C45C, GSceneRenderTargets = **0x83766B54** (`lis -31882; addi 27476`).

| Where | Function (my name, from the code) | What it does with the flags |
|---|---|---|
| renut_recomp.265.cpp:12547-12556 (sub_82A714A8) | FTranslucentPrimSet::Draw (per DPG) | `bAllowDownsampling = GSS+100 && GSS+96` into the drawing context (r1+96); if also `GSS+104 == 0` (BehindFogVolumes) it scans the prim list backwards for the last prim behind a fog volume (only prims after it may downsample). Its end calls sub_82A6ADB8 (finish) at :12792/:12855/:13340, so a low-res run never stays open past the pass |
| renut_recomp.96.cpp:13907-13940 (sub_82A63458) | prim-set sort | `GSS+100 && GSS+96` -> re-sorts the 5 translucent lists (sub_82A62C00/sub_82A63000) so low-res-capable prims group (fewer switches). Sort only, no target access |
| renut_recomp.200.cpp:13547-13611 (sub_82A00530, loc_82A0060C) | FTranslucencyDrawingPolicyFactory::DrawDynamicMesh | per draw: if the material **uses scene colour** (vtbl+80) -> finish the low-res run (sub_82A6ADB8) and draw full res with a scene-colour resolve. Else if `GSS+96` && `View->Family+68 == 0` && `context.bAllowDownsampling` && **blend mode != 4/5** (Modulate, ModulateAndAdd) && **`GSceneRenderTargets+1356 != 0`** -> if not already low-res: `sub_82A55550(GSRT, View, 1, 1)` (begin low-res) and set the flag; otherwise finish (sub_82A6ADB8) |
| renut_recomp.100.cpp:7280-7300 (sub_82730C50) | console Exec | `LOWRESSCENETRANSLUCENCY` (0x820A97B0) toggles +100 and forces +96 = 1, logs "Scene translucency downsampling %u"; `DOWNSAMPLEBEHINDFOGVOLUMES` toggles +104. **The engine itself supports a live toggle.** |

No other reader of +96/+100 exists (also checked the `-15172/-15168` absolute forms and every `addi -15268` base within
12 lines). **Nothing at init reads them.** So: +96 alone does nothing (the context flag needs +100 too) -> one cvar writes both.

**No material flag is needed**: every translucent that is not scene-colour-reading and not modulate goes low res
(particles, glass, flares, decals drawn as translucent). That is the gain and the risk.

### A.2 The low-res target is always allocated (no crash from writing the flags late)
- sub_82A511F0 = FSceneRenderTargets::InitDynamicRHI (renut_recomp.82.cpp:13426; runs only if BufferSizeX +204 and
  BufferSizeY +208 are non-zero). At :15661-15684, **unconditionally** (only refcount branches around it):
  `RHICreateTargetableSurface(+252, +256, fmt, ..., L"TranslucencyBuffer" @0x8210459C)` -> `+1356` (TRefCountPtr assign
  sub_82634FF8), the next one `L"HalfResPostProcess"` @0x82104574 -> `+1400`. +252/+256 = BufferSize / `+248`
  (SmallColorDepthDownsampleFactor; 2 in UE3 defaults). The depth for the low-res pass is `+608` = `L"SmallDepth"`
  @0x821048DC, also unconditional (:13426+283). InitDynamicRHI reads GSS +60, +112, +204, +224, +228, +244 only.
- DrawDynamicMesh itself refuses the low-res path if `+1356 == 0` (the line above), so even before allocation the
  flags are harmless.
- sub_82A55550 (renut_recomp.236.cpp:13362): low res = `RHISetRenderTarget(+1356, +608)`, viewport = view rect / +248,
  clear (0,0,0,1) (transmittance in alpha); full res = `RHISetRenderTarget(+432 scene colour, +564 scene depth)`.
- sub_82A6ADB8 (renut_recomp.113.cpp:14410): if the flag: flag = 0, resolve the low-res rect into the
  TranslucencyBuffer texture (+1344) (sub_82A49F68), **upsample pass** sub_82A6ABA0 (renut_recomp.152.cpp:13925: a
  global VS/PS pair via sub_825E7150, samples +1344, DrawDenormalizedQuad sub_82A30518 over the view), then back to the
  full-res scene colour (sub_82A55550(GSRT, View, 0, 1)).

### A.3 Can renut handle it
Everything is ordinary Xenos work: a second EDRAM colour surface (480x270 at a 960x540 view if factor 2), a depth
surface (SmallDepth), a clear, a resolve to a texture, a fullscreen draw sampling it. Renut emulates all of these
generically (surfaces.cpp / resolves); nothing game-specific is skipped. Points to watch (not blockers):
1. **SmallDepth must hold this frame's depth.** It is written by sub_82A42058 (renut_recomp.145.cpp:13339, depth-only
   target +608 when `+608 && +2792`) and sub_82A34290 (renut_recomp.5.cpp:13253) - the UE3 depth downsample. If LP3 does
   not run it every frame, low-res particles depth-test against stale depth (particles drawn through walls / cut off).
   Watch for that in the test; the census line (A.6) logs `+2792`.
2. **Flare-half interplay** (draw.cpp:3200-3470): flares 2798DBD4/E5C7F46D are additive, not scene-colour: they now go
   into the TranslucencyBuffer. The flare-half run is sized from its target, so it would make a 1/4-of-1/4 target. Read
   the `[LP3 flare half] 10 s` line: target size (should drop to ~240x135 if redirected from the small buffer) and
   fallbacks. If flares look wrong, test with `lp3_renut_flare_half = 0` once.
3. **DOF weight in scene alpha** (t21/t26): the upsample composite may blend into scene alpha. Watch DOF edges.
4. **Switch count.** Every scene-colour-reading or modulate translucent between low-res draws closes the run
   (resolve + full-screen upsample + clear). The engine's sort (96.cpp) groups them, but if many switches happen per
   frame the overhead (each upsample ~0.15-0.3 ms full-screen) can eat the gain. Use the GPU profile
   (`banjo_renut_diag_gpu_shaders`) to see the new upsample PS and its draws/frame.
5. **Shader compiles**: the upsample VS+PS are new to the console (2 shaders, one uam compile each, 15-38 ms, shader
   notice) plus, only if the TranslucencyBuffer's format differs from the scene's (constants 924/925 per target), new
   variants of the translucent PSs drawn into it (expect 0-4). Compiled once and saved to deko3d_shaders.bin (periodic
   save); rebuild the shipped cache from the pulled pipeline_list.bin afterwards (as t27/t38).

**Verdict: do it.** No crash path found (target allocated at init regardless of the flags; per-draw gate on the
surface; the engine has its own live console toggle). Expected gain in fights: -1 to -2 ms (particles 2.8 ms at 1/4
the pixels, minus clear/resolve/upsample); in calm frames 0 to +0.3 ms. Image: softer particles, small halos at
silhouettes (plain bilinear upsample).

### A.4 Code (app/src/lp3_bench_impl.h, namespace lp3::ue3)
1. New cvar after `lp3_ue3_shadow_res_scale` (:841-844):
```cpp
// lp3-nx (2026-11-29, t45-translucency-alpha.md A): UE3's own downsampled translucency. Both words are written: +96
// alone does nothing (the drawing context needs +100 && +96, renut_recomp.265.cpp:12547). The TranslucencyBuffer is
// allocated at init whatever the flags (renut_recomp.82.cpp:15661); the engine has a live console toggle for it.
REXCVAR_DEFINE_INT32(lp3_ue3_downsample_translucency, 1, "LP3/Engine",
                     "lp3-nx: GSystemSettings.bAllowDownsampledTranslucency (+96) and bDownsampleSceneTranslucency "
                     "(+100): translucent draws (particles) into UE3's low-res buffer, upsampled once per run. -1 = the "
                     "game's values; 0 off; 1 on. Live")
    .range(-1, 1);
```
2. `g_cuts[]` (:997-1006): append
```cpp
    {96, Kind::kBool, "bAllowDownsampledTranslucency"},   // lp3-nx (2026-11-29, t45 A)
    {100, Kind::kBool, "bDownsampleSceneTranslucency"},   // lp3-nx (2026-11-29, t45 A)
```
3. `Compute()` (:1017-1041), new cases before the closing `}` of the switch:
```cpp
    case 96:
    case 100: {  // lp3-nx (2026-11-29, t45 A)
      const int32_t m = REXCVAR_GET(lp3_ue3_downsample_translucency);
      return m < 0 ? g : (m != 0 ? 1u : 0u);
    }
```
4. The `cuts:` line (:1084-1091): add `downsample_translucency {}` with `REXCVAR_GET(lp3_ue3_downsample_translucency)`.
5. Update the comment "8 loads a frame" (:1049) to 10.

### A.5 First-Swap log fix (same file, OnSwap :1050-1097)
The first Swap runs **before** FSystemSettings::Initialize (t42/t43 logs: all False, Bloom/LensFlares False too).
Initialize ends with `stw 1,1108(this)` (bIsInitialized, renut_recomp.112.cpp sub_825F09C8). Add two one-shot dumps of
the game's real values, both **before** the cut loop writes anything that Swap:
```cpp
// globals in the anonymous namespace (:1043-1045)
bool g_init_logged = false;    // lp3-nx (2026-11-29, t45): bIsInitialized seen
bool g_moved_logged = false;   // lp3-nx (2026-11-29, t45): first "game changed" seen
bool g_trans_logged = false;   // lp3-nx (2026-11-29, t45 A): TranslucencyBuffer seen allocated
constexpr uint32_t kGsrt = 0x83766B54;  // GSceneRenderTargets (t45 A.2)

// in OnSwap, right after the `if (g_first) LogAll(...)` line:
if (!g_init_logged && Load32(base, kGss + 1108) != 0) {
  g_init_logged = true;
  LogAll(base, "FSystemSettings initialized (bIsInitialized +1108): the game's own values");
}
if (!g_moved_logged && !g_first) {
  bool moved = false;
  for (const Cut& c : g_cuts) moved |= c.taken && Load32(base, kGss + c.off) != c.written;
  if (moved) {
    g_moved_logged = true;
    LogAll(base, "the game wrote its own values over ours (first change): the game's values");
  }
}
if (!g_trans_logged && Load32(base, kGsrt + 1356) != 0) {
  g_trans_logged = true;
  REXLOG_WARN("[LP3 ue3] scene targets 0x{:08X}: buffer {}x{}, downsample factor {}, TranslucencyBuffer {}x{} "
              "(surface 0x{:08X}), SmallDepth 0x{:08X}, +2792 0x{:08X}; downsample_translucency {}",
              kGsrt, Load32(base, kGsrt + 204), Load32(base, kGsrt + 208), Load32(base, kGsrt + 248),
              Load32(base, kGsrt + 252), Load32(base, kGsrt + 256), Load32(base, kGsrt + 1356),
              Load32(base, kGsrt + 608), Load32(base, kGsrt + 2792), REXCVAR_GET(lp3_ue3_downsample_translucency));
}
```
(Each check costs one load a frame until it fires once. The `moved` scan stops after the first hit.) Expected order in
the log: first-Swap dump (zeros) -> "game wrote its own values" (or "initialized") dump -> the existing `the game
changed a value we had written` line -> `scene targets` line.

### A.6 Validate (lp3_bench_impl.h:107-129)
Add `name == "lp3_ue3_downsample_translucency"` to the `'i'` list (:114-121). (Part B adds a `'s'` branch, B.5.)

---------------------------------------------------------------------------------------------------------------------
## B. Discard near-transparent particle pixels (PS 71C2592770E01E4C, 0F379F0AD0327CCC)

### B.1 How renut emulates the Xenos alpha test (proved)
- Per draw, from ColorControl: `func = (cc & 8) ? (cc & 7) : 7` (7 = always = no test), `ref = ValuesPacket.AlphaRef`
  (float 0..1). Two sites compute it:
  - full path `DrawStateLocked` (draw.cpp:14413): **draw.cpp:15043-15058** (alpha-to-mask adjust at :15050-15056, then
    `SetShared(sc, sc.alpha_test_func, ...)` :15057, `sc.alpha_threshold` :15058);
  - fast path `FastDrawLocked` (draw.cpp:12190): **draw.cpp:12774-12794** (`func`/`threshold`, alpha-to-mask, then
    `SetShared` :12792-12793). The host-packet branch above it (:12757-12764) replays `pk->alpha_test_func/threshold`,
    which the fast path stores from its own (already adjusted) values (:13388-13389), so it needs no hook.
- They land in SharedConstants (draw.cpp:874: `alpha_threshold` +552 = `v[34].z`, `alpha_test_func` +556 = `v[34].w`).
- With `banjo_deko3d_alpha_spec = true` (katamari_switch_defaults.toml:146) MakeKey sets `key.alpha_func = func + 1`
  (draw.cpp:8875-8879) -> **specialization constant 903** (pipeline.cpp:513-516). In the GLSL (tools/deko3d_glsl_opt.py
  pass_alpha :217-240): `DK_ALPHA_FUNC = 903 ? 903-1 : v[34].w`. With 903 = 8 (func 7) the compare and discard are
  compiled out (early Z kept). The **reference is always read from the UBO** (`v[34].z`), never baked.
- The func is also in the fast path's pipeline lookup (`key_misc ... alpha_test_func << 9`, :12990 / :13471), so a
  changed func picks its own pipeline.
- Both PS GLSLs (out/deko3d_shaders/glsl_opt/ps_71C2592770E01E4C.glsl, ps_0F379F0AD0327CCC.glsl) already contain the
  full alpha test, **including the early-alpha block** (`if (DK_ALPHA_FUNC != 7u && g_vivaEarly)`, 71C2 :164-317,
  constant 976 default 1): whole 2x2 quads whose alpha fails are discarded **before** the colour fetches; the late test
  (:439-445) discards per pixel. Their alpha = vertex alpha x a texture term x the soft-particle depth fade
  (`clamp(v254.x * (sceneDepth - particleDepth))`), so the near-zero region includes the soft intersections.

### B.2 Design: force `func = 4 (greater), ref = 2/255` for the listed PS only
In both sites, right before the `SetShared` of the func, call:
```cpp
// lp3-nx (2026-11-29, t45-translucency-alpha.md B): listed particle pixel shaders get "alpha > ref else discard".
// Only when the game has no alpha test (7), or a weaker greater/greater-equal one (raised to ref). The reference is a
// UBO word; the function is constant 903 (banjo_deko3d_alpha_spec): one new variant per listed PS and spec set.
inline void Lp3ParticleAlphaDiscard(const ShaderRecord *ps, u32 &func, float &ref) {
  if (!g_lp3_pad.n || !ps) return;
  bool hit = false;
  for (u32 i = 0; i < g_lp3_pad.n; ++i) hit |= g_lp3_pad.hash[i] == ps->hash;
  if (!hit) return;
  ++g_lp3_pad.draws;
  if (func == 7) {
    func = 4;  // greater
    ref = g_lp3_pad.ref;
    ++g_lp3_pad.forced;
  } else if ((func == 4 || func == 6) && ref < g_lp3_pad.ref) {
    ref = g_lp3_pad.ref;
    ++g_lp3_pad.raised;
  } else {
    ++g_lp3_pad.kept;  // the game's own stronger/other test stays
  }
}
```
Full path (after :15056, before :15057): `Lp3ParticleAlphaDiscard(ps, alpha_test_func, alpha_threshold);`
Fast path (after the alpha-to-mask `if` that ends at :12782, before the verify `if`): `Lp3ParticleAlphaDiscard(ps,
func, threshold);` (`ps` there is draw.cpp:12462, null for depth-only: the helper returns).
Not needed for blend state: SRC_ALPHA / INV_SRC_ALPHA, depth test on, no depth write (both PS), so a discarded pixel
is exactly "no change" up to `a <= 2/255` (<= 0.8% of a unorm target, invisible). `banjo_renut_blend_skip` (the generic
"discard what the blend would not change") is **not** usable: Vulkan-only latch and it broke water/DOF on deko3d
(banjo_renut_tuning.cpp:130-134).

### B.3 State and cvars (draw.cpp, next to lp3_renut_flare_half :202-213)
```cpp
// lp3-nx (2026-11-29, t45-translucency-alpha.md B)
REXCVAR_DEFINE_STRING(lp3_renut_particle_alpha_discard, "71C2592770E01E4C,0F379F0AD0327CCC", "Banjo/Renut",
                      "lp3-nx: pixel shaders (hex hashes, comma-separated, at most 8) whose draws discard pixels with "
                      "alpha <= lp3_renut_particle_alpha_ref/255 (the alpha test forced to 'greater' where the game has "
                      "none). Empty: off. Live (from the next frame)");
REXCVAR_DEFINE_INT32(lp3_renut_particle_alpha_ref, 2, "Banjo/Renut",
                     "lp3-nx: the reference of lp3_renut_particle_alpha_discard, in 1/255. Live (from the next frame)")
    .range(1, 32);
struct Lp3ParticleAlpha {          // render thread only, except the pending copy below
  uint64_t hash[8] = {};
  u32 n = 0;
  float ref = 2.0f / 255.0f;
  uint64_t draws = 0, forced = 0, raised = 0, kept = 0, frames = 0;
};
Lp3ParticleAlpha g_lp3_pad;
std::mutex g_lp3_pad_mutex;                 // guards g_lp3_pad_pending (callbacks run on the bench/menu thread)
std::string g_lp3_pad_pending;              // the list as last set
std::atomic<int32_t> g_lp3_pad_ref_pending{2};
std::atomic<uint32_t> g_lp3_pad_gen{0};     // bumped by either callback
static const bool g_lp3_pad_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_particle_alpha_discard", [](std::string_view, std::string_view v) {
    std::lock_guard<std::mutex> lock(g_lp3_pad_mutex);
    g_lp3_pad_pending = std::string(v);
    g_lp3_pad_gen.fetch_add(1, std::memory_order_release);
  });
  rex::cvar::RegisterChangeCallback("lp3_renut_particle_alpha_ref", [](std::string_view, std::string_view v) {
    g_lp3_pad_ref_pending.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 1, 32), std::memory_order_relaxed);
    g_lp3_pad_gen.fetch_add(1, std::memory_order_release);
  });
  return true;
}();
```
The helper (B.2) goes after the struct (e.g. after AlphaToMaskTestSingleSample, draw.cpp:3533-3540; move the struct
there too if the cvars are defined later in the file - the struct/global must precede both call sites).

### B.4 Frame end (draw.cpp, new function right before `AdvanceStreamCacheFrameLocked` :16888, called from it after
`Lp3FlareHalfFrameLocked();` :16889)
```cpp
// lp3-nx (2026-11-29, t45 B): take a changed list/ref (first frame: the boot value), then the 10 s line.
void Lp3ParticleAlphaFrameLocked() {
  static bool booted = false;
  static uint32_t seen_gen = 0;
  const uint32_t gen = g_lp3_pad_gen.load(std::memory_order_acquire);
  if (!booted || gen != seen_gen) {
    std::string list;
    int32_t ref = 0;
    if (!booted) {                      // boot: the toml value, no writer yet
      list = REXCVAR_GET(lp3_renut_particle_alpha_discard);
      ref = REXCVAR_GET(lp3_renut_particle_alpha_ref);
    } else {
      std::lock_guard<std::mutex> lock(g_lp3_pad_mutex);
      list = g_lp3_pad_pending;  // set by the callback that bumped gen (or the ref callback: then the last list)
      ref = g_lp3_pad_ref_pending.load(std::memory_order_relaxed);
    }
    // parse as BlendSkipExcluded (draw.cpp:823-840): comma-separated hex, at most 8
    ...
    g_lp3_pad.ref = float(std::clamp(ref, 1, 32)) / 255.0f;
    booted = true;
    seen_gen = gen;
    InvalidateFastDrawLocked();  // kept fast state / host packets hold the old func and ref (draw.cpp:11961)
    RGPU_INFO("[LP3 particle alpha] list {} hashes ({}), ref {}/255", g_lp3_pad.n, list, std::clamp(ref, 1, 32));
  }
  ++g_lp3_pad.frames;
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::seconds(10)) return;
  last = now;
  if (g_lp3_pad.n || g_lp3_pad.draws)
    RGPU_INFO("[LP3 particle alpha] 10 s: {} frames, {} draws of listed PS ({:.1f}/frame): forced {}, raised {}, "
              "game test kept {}", g_lp3_pad.frames, g_lp3_pad.draws,
              g_lp3_pad.frames ? double(g_lp3_pad.draws) / double(g_lp3_pad.frames) : 0.0,
              g_lp3_pad.forced, g_lp3_pad.raised, g_lp3_pad.kept);
  g_lp3_pad.draws = g_lp3_pad.forced = g_lp3_pad.raised = g_lp3_pad.kept = g_lp3_pad.frames = 0;
}
```
Coder: `InvalidateFastDrawLocked` is defined at :11961 (before :16888), fine. Only call it when the list/ref changed
(not every frame). The `!booted` branch takes the toml's boot value whether or not the callback fires at boot. If only
the ref callback fired after boot, `g_lp3_pad_pending` may still be empty: initialise it with the boot list in the
`!booted` branch (`g_lp3_pad_pending = list;` under the mutex) so a ref-only change keeps the list.

### B.5 Validate (lp3_bench_impl.h:107-129)
Add `lp3_renut_particle_alpha_ref` to the `'i'` list and a string branch before the `else`:
```cpp
  } else if (name == "lp3_renut_particle_alpha_discard") {  // lp3-nx (2026-11-29, t45-translucency-alpha.md B)
    want = 's';
```
(ValueText already returns type `'s'` for toml strings, :83-86; steps apply with SetFlagByName, :301-302.)

### B.6 Shader variants (the user's rule: compile once, cached)
- New pipelines/variants only for the 2 listed PS: each spec set they run with today (903 = 8) gets a twin with
  **903 = 5**. Expect **2 to 4 uam compiles in total** (1-2 spec sets per PS; the `[LP3 particle alpha]` + renderer
  `uam compiles / DKSH added` lines give the real number). Nothing else changes keys.
- No stall expected: while a specialised variant compiles, the draw uses the **generic** pipeline (903 = 0, function
  read at run time; draw.cpp:2694 notes, GetPipelineSlow kind 1), which is already in the cache (deko3d_variant_cache.py
  adds the generic for every specialised key, :403-404), and it honours the forced func/ref, so the image is right from
  the first frame. The shader notice may blink once.
- Compiled variants are added to deko3d_shaders.bin by the periodic save (banjo_renut_deko3d.h). After t45, pull the
  SD's pipeline_list.bin and rebuild the shipped cache as in t27/t38 (the list records alpha_func 5 for these PS).
- Toggling the list off/on later costs nothing (both variants cached).

### B.7 Early-Z and gain
- The listed draws do not write depth, so the discard cannot corrupt depth; Maxwell keeps ZCULL. If the hardware
  falls back to late Z for a discarding shader, occluded particle pixels would run the PS: watch the A/B, not assumed.
- Gain: the ROP read-modify-write is skipped for every discarded pixel, and quads fully under the reference skip the
  colour fetches (early block). For kept quads the early block repeats ~4 fetches (71C2 has 7 `texture(` calls,
  0F37 4), so the net depends on how much of each sprite is near-zero: **-0.2 to -0.8 ms in fights** (of the 2.8 ms
  these two PS cost), possibly ~0 or slightly worse if sprites are mostly opaque. If the A/B shows a cost, turn the
  list off (do not use `vivapinata_shader_noearly`: it changes every PS, constant 976).
- Image risk: none expected at 2/255 (unorm target). If halos thin out visibly, lower `lp3_renut_particle_alpha_ref` to 1.

---------------------------------------------------------------------------------------------------------------------
## C. Bench (append to tools/lp3_bench.toml after test 17, line 171)
```toml

[[test]]
id = 18
name = "UE3 DOWNSAMPLE TRANSLUCENCY 0 / 1"
help = "IN A FIGHT WITH EXPLOSIONS. SCREENSHOT EACH STEP: SOFT OR BLOCKY PARTICLES, HALOS, PARTICLES THROUGH WALLS, FLARES, DOF EDGES. THE FIRST ON MAY COMPILE 2 SHADERS."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_ue3_downsample_translucency = 0 }, { lp3_ue3_downsample_translucency = 1 }]

[[test]]
id = 19
name = "PARTICLE ALPHA DISCARD OFF / ON"
help = "IN A FIGHT WITH EXPLOSIONS. SCREENSHOT EACH STEP: THE EDGES OF SMOKE AND FIRE SHOULD LOOK THE SAME."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_particle_alpha_discard = "" }, { lp3_renut_particle_alpha_discard = "71C2592770E01E4C,0F379F0AD0327CCC" }]
```
Run 19 with test 18's best value already in the toml (one change per test). The user's toml gets the new keys at their
defaults only (no commented suggestions): `lp3_ue3_downsample_translucency = 1`,
`lp3_renut_particle_alpha_discard = "71C2592770E01E4C,0F379F0AD0327CCC"`, `lp3_renut_particle_alpha_ref = 2`.

## D. What to read in the t45 log
- `[LP3 ue3] FSystemSettings initialized ...` / `the game wrote its own values ...` dumps: the real
  bAllowDownsampledTranslucency / bDownsampleSceneTranslucency / BehindFogVolumes (+104), Distortion, Bloom, etc.
- `[LP3 ue3] scene targets ...`: TranslucencyBuffer size and non-zero surface (allocated), factor, `+2792`.
- `[LP3 ue3] live:` lines at bench steps 18 (two words each step).
- `[LP3 particle alpha] list 2 hashes` at boot and at each step of 19; `10 s: ... forced N` > 0 in fights (else the
  hashes are not drawn there, or the game has its own test: `game test kept`).
- Renderer 10 s: `uam compiles` / `DKSH added` (expect +2..4 for B, +2..6 for A, once), `[LP3 stall]`.
- `[LP3 flare half] 10 s`: target size and fallbacks with A on.
- Bench result lines for tests 18 and 19 (GPU ms per step).

## E. Scripts (tools/, copies of t44 with the names moved)
- `lp3_build_t45.ps1` = lp3_build_t44.ps1 with `t44` -> `t45` in the comment and `lp3-nx_teste44.nro` ->
  `lp3-nx_teste45.nro`.
- `lp3_send_t45.ps1` = lp3_send_t44.ps1 with `t44` -> `t45`, `lp3-nx_teste44.nro` -> `lp3-nx_teste45.nro`, and the push
  tag `teste43` -> `teste44` (`& $py tools\lp3_switch.py push $nro teste44`; comment "old one kept as
  sd-antigo-teste44-...").
- `lp3_pull_t45.ps1` = lp3_pull_t44.ps1 with `pull teste44` -> `pull teste45` and `logs-teste44` -> `logs-teste45`
  (keep the file's UTF-8 BOM as the t44 file has it).
Build through the queue as usual (`lp3_build_queue.ps1` is already called by the build script; launch the build
script itself through `usogeral\fila\fila.ps1`). Plan leve: Opus reviews the diff before sending.

## F. Risks summary
- A: stale SmallDepth (particles through walls), flare-half on a small target, DOF alpha, switch overhead, 2-6 one-time
  compiles. Off = `lp3_ue3_downsample_translucency = 0` (live) or `-1` (the game's values).
- B: late Z for the discarding variant (would show as a cost in test 19), early-block fetch duplication for opaque
  sprites, 2-4 one-time compiles. Off = empty list (live).
- Both are live, so a bad result needs no new build.
