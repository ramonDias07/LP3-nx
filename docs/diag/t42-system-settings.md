# t42: UE3 system settings (GSystemSettings) in Lost Planet 3, as X-Men did

Goal: cut GPU work in fights with explosions by writing UE3's own FSystemSettings fields, as XMOW does
(`xmow-g2/src/xmow_resolucao_interna.cpp`, its win: Distortion = False gave -5 ms with the same image).
Read-only investigation (Opus, 2026-11-28). Everything below comes from `app/generated/renut_recomp.*.cpp` (the asm
comments) and the decompressed image `out/renut_image.bin` (base 0x82000000, file offset = address - 0x82000000).
The recipe is for a Sonnet coder. Plan: light. Nothing here was run on the console yet.

## 1. What the game has (proved)

### 1.1 GSystemSettings and the field table
- **GSystemSettings = 0x8374C45C** (`lis r11,-31883; addi r11,r11,-15268` everywhere, e.g. LoadFromIni
  `renut_recomp.209.cpp` sub_825E79E8 `addi r26,r11,-15268`, ApplyNewSettings sub_825F0A70 `addi r3,r11,-15268`).
  All offsets below are **from 0x8374C45C** (DetailMode is at +4; +0 is not a setting).
- This UE3 (2012-13) has no per-function stack tables like XMOW's: it has **one static table of 101 entries at
  0x83697FE0**, 28 bytes each: `{u32 type, u32 group, name (UTF-16BE), address (absolute, inside GSystemSettings),
  range/limits ptr, description, u32 found}`. type 5 = UBOOL, 2 = INT, 4 = FLOAT. LoadFromIni walks it 101 times
  (`li r25,101`) and turns each address into an offset: `field = this + (address - 0x8374C45C)`, then GetBool
  sub_8242C370 / GetFloat sub_8242C2C8 / GetInt sub_8242C220 by type.
- **UBOOLs are full 32-bit words, not bitfields** (each table address is 4 bytes from the next, GetBool writes a
  UBOOL*, readers do `lwz rX,84(rGSS); cmplwi rX,0`). No mask: write 0 or 1 to the whole word.
- Texture LOD groups follow at +332 (LoadFromIni calls sub_826382B8 on this+332). Do not touch +332..+1027.
- The full table (offset, type, name) is in section 6, ready to paste.

### 1.2 The functions
| Address | What it is | Evidence |
|---|---|---|
| sub_825E79E8 | FSystemSettingsData::LoadFromIni(this r3, section FString* r4, ini r5, recursion r6, GConfig r7) | renut_recomp.209.cpp:4447; walks the table at 0x83697FE0; recursive call for the parent section |
| sub_825F09C8 | FSystemSettings::Initialize(this r3 = 0x8374C45C, bSetupForEditor r4 = 0, GConfig r5) | renut_recomp.112.cpp:4884: LoadFromIni, then sub_825EECC0 (command line overrides), then `stw 1,1108(this)` (bIsInitialized) |
| sub_82C55FD0 | engine pre-init; calls Initialize twice (one conditional) | renut_recomp.65.cpp:19408 and :19654, both `mr r3,r28` with r28 = 0x8374C45C |
| sub_825E9488 | reload of the ini into `this` (LoadFromIni + UseVsync from the command line) | renut_recomp.40.cpp:4896 |
| sub_825F0CC0 | FSystemSettings::ApplyNewSettings(this, new, bWriteIni): copy old, reload, set new, sub_825F0A70(this,&old), SaveToIni if asked | renut_recomp.81.cpp:4918. Callers: only sub_82E48658 (SetResolution, PC path) |
| sub_825F0A70 | the "settings changed" step: DetailMode or bAllowHighQualityMaterials changed -> FGlobalComponentReattachContext (sub_826809E8/sub_82680B68); restores DirectionalLightmaps (+52) and +1084/+1088 to the old values; sub_825F0350 (texture LOD); resolution -> viewport resize | renut_recomp.145.cpp:4202 |
| sub_827375B8 | console Exec "SCALE ..." path (sub_82621878) | renut_recomp.197.cpp:7521 |
| **sub_82757300** | **UGameEngine::LoadMap(this r3, const FURL& r4, Pending r5, FString& Error r6)** | renut_recomp.114.cpp; strings "DEMOSTOP" 0x8202CDA4, "TheWorld" 0x820AF844, "Failed to load package '%s'" 0x820B1804 all referenced only here (as XMOW's sub_82422088). URL.Map = FString at **r4+28** (Data +28, ArrayNum +32), read by the function itself (`addi r4,r19,28`, `lwz r4,28(r19)`). One direct caller: renut_recomp.89.cpp:17964 (`__imp__sub_82757300(ctx, base)`), plus the function table (renut_init.cpp:16529) |

There is **no render-thread copy** of the settings in this build (XMOW had UpdateRenderThreadSettings sub_82585940;
ApplyNewSettings here sends no render command). Readers load GSystemSettings directly. So nothing has to be called
after a write: each reader sees the new word the next time it runs.

### 1.3 Who reads each field (direct `lis/addi -15268` + offset; scratchpad scan of all 615 files)
| Field (offset) | Readers | When it is read | Live? |
|---|---|---|---|
| Distortion (+84) | 1: sub_8250DBE0, first thing it does; called from sub_82A45460 (scene renderer, per DPG, `bSceneColorDirty |= RenderDistortion`) | every frame, rendering side | **yes** |
| DropParticleDistortion (+92) | **0** (no load of 0x8374C4B8 anywhere) | never | writing it does nothing; keep the cvar, expect 0 gain |
| CompositeDynamicLights (+44) | 2: sub_824F1858, sub_82A13140 (light environment update: light colour x brightness, then the flag, then the light's flags/type) | light-environment updates (game thread, per tick of a DLE) | probably; lights already split out of a DLE may keep their own pass until it re-evaluates. Safe: next map |
| ParticleLODBias (+128) | 2: sub_82ABA7A8 (`if bias > 0` -> sub_82AB52B8), sub_82AB52B8 | particle component tick / LOD set | yes for systems ticked after the write; only systems with LOD levels > 0 change |
| ShadowFilterQualityBias (+212) | 10, e.g. sub_82510188: `q = max(0, quality + bias)` then picks the projection shader | per shadow projection, rendering side | yes (but see risk R2) |
| DetailMode (+4) | 16 (attach / tick time; ApplyNewSettings reattaches all components when it changes) | component attach | next map (no reattach done by us) |
| DynamicLights (+40) | 1: sub_82A2CAB8 (light attach) | light attach | next map |
| MaxShadowResolution (+224) | 7 (sub_82A4A5A8, sub_82A6EAA8, sub_82A511F0 ...) | per frame, but shadow targets are sized from it at allocation | boot only (Phase 2 hook), default unchanged |
| MaxDrawDistanceScale (+8, float) | 4: sub_82A64EF8, sub_82A64C48, sub_82A40748, sub_82A43320 (visibility) | per frame | yes |
| FogVolumes (+112) | 3 | attach + render | do not touch (XMOW: False crashed at gameplay start and froze live) |
| bAllowLightShafts (+80) / LensFlares (+108) | 1 each: sub_82A213F0 / sub_82B080D0 | per frame | diagnostic only (flares are the user's priority to keep right) |

## 2. Current values (not known yet)
The ini is Coalesced_INT.bin, AES-encrypted (shader-cost-t14.md:194); nothing in the image gives the values the game
runs with. **The first boot of t42 prints them** (section 4.4). UE3 Xbox 360 defaults are usually Distortion True,
DropParticleDistortion False, CompositeDynamicLights True or False depending on the game, ParticleLODBias 0,
ShadowFilterQualityBias 0, DetailMode 2. If the log shows that a cut is already the game's value (e.g.
CompositeDynamicLights True), that cut buys nothing and is not a lever. Only Distortion has a measured win (XMOW).

## 3. Design
- **Phase 1 (do this): no generated-code edit.** Write the fields from the game-frame tick the bench already uses
  (`banjo::renut_gpu::StatsGameFrame()`, called every D3DDevice_Swap, banjo_renut_tuning.cpp:1343-1345). Initialize
  has run long before the first Swap (engine pre-init). At the first Swap: log every field (game's values), write the
  cuts, log them again. Every later Swap: compare the few cut words with what was last written; if a cvar changed or
  the game put a value back (a reload, SCALE), take the game's new value as its own and write again (XMOW's
  "a value that differs from what we wrote is the game's"). Attach-time fields (DetailMode, DynamicLights,
  CompositeDynamicLights) then hold from the next map load, i.e. every gameplay map; the startup/frontend map already
  attached with the game's values (that is also what XMOW wanted for its frontend).
- **Phase 2 (only if wanted later):** (a) hook Initialize sub_825F09C8 to write before anything attaches and before
  the shadow targets are sized (needed only for lp3_ue3_shadow_res_scale != 100); (b) hook LoadMap sub_82757300 for
  "gameplay maps only" (map name rule `<name>_P`: 27 `*_P.xxx` packages, e.g. ABB_A1_P, KL_A1_P, credits_P; anything
  else = frontend: Startup, ...). Both need the hook registration of section 5.
- Code location: **append a new section to `app/src/lp3_bench_impl.h`** (it is included once, at the end of
  `renut_engine/gpu/banjo_renut_tuning.cpp`, the same TU as StatsGameFrame: no new .cpp, no CMake change). Namespace
  `lp3::ue3`. Declare `namespace lp3::ue3 { void OnSwap(); }` next to the bench's declaration at
  banjo_renut_tuning.cpp:1341 and call `lp3::ue3::OnSwap();` right before `lp3::bench::OnSwap();` at :1345.

## 4. Recipe (Phase 1)

### 4.1 Guest memory access
StatsGameFrame has no ctx/base. Use the pattern of `app/src/rex_macros.h`:
`uint8_t* const base = ::rex::system::kernel_state()->memory()->virtual_membase();` (include
`<rex/system/kernel_state.h>` and `<rex/system/xmemory.h>`); return if null. Read/write with memcpy + byte swap as
`renut_engine/env_map_pool.cpp:41-45` (`Load32`), and a `Store32` the same way (`rex::byte_swap`, `<rex/types.h>`).
Never REX_LOAD_U32 (it lives in generated/renut_pch.h, not included here). 0x8374C45C is in the image's data
section: always mapped once the game runs; no readability check needed for these fixed addresses.

### 4.2 Cvars (category "LP3/Engine"; all REXCVAR_DEFINE_* in the new section)
| Cvar | Type, default | Field | Rule | When |
|---|---|---|---|---|
| lp3_ue3_settings | bool, true | all | false = write nothing (and put back the game's values once, if we had written) | live |
| lp3_ue3_distortion | bool, **false** | +84 Distortion | value written as is | live |
| lp3_ue3_drop_particle_distortion | bool, **true** | +92 DropParticleDistortion | as is (no reader found: expect no effect) | live |
| lp3_ue3_composite_dynamic_lights | bool, **true** | +44 CompositeDynamicLights | as is | written live, effect from the next map |
| lp3_ue3_particle_lod_bias | int, **1**, range -2..3 | +128 ParticleLODBias | game's value + cvar, clamped >= 0 | live |
| lp3_ue3_shadow_filter_bias | int, **-1**, range -2..2 | +212 ShadowFilterQualityBias | game's value + cvar (the engine clamps quality at 0 itself) | live |
| lp3_ue3_detail_mode | int, **-1**, range -1..2 | +4 DetailMode | -1 = game's; 0..2 absolute | written live, effect from the next map |
| lp3_ue3_draw_distance_scale | int (percent), **100**, range 25..100 | +8 MaxDrawDistanceScale (float) | game's value x cvar/100 | live |
| lp3_ue3_dynamic_lights | int, **-1**, range -1..1 | +40 DynamicLights | -1 = game's; 0/1 absolute | effect from the next map |
| lp3_ue3_shadow_res_scale | int (percent), **100**, range 25..100 | +224 MaxShadowResolution | game's x cvar/100, at least MinShadowResolution (+216), rounded down to a multiple of 16 | **Phase 2 only**: Phase 1 logs "needs the Initialize hook, ignored" when != 100 |

No other field is written. FogVolumes is never written (XMOW crash). Do not put any commented suggestion in the
user's toml (rule of the project); new keys appear with their defaults.

### 4.3 Writing (lp3::ue3::OnSwap, every Swap)
```
struct Corte { uint32_t off; Tipo tipo; const char* nombre; bool tomado; uint32_t juego, escrito; };
// one entry per writable field above (+84, +92, +44, +128, +212, +4, +8, +40)
OnSwap():
  base = virtual_membase(); if (!base) return;
  static bool primera = true;
  if (primera) { LogAll(base, "first Swap, the game's values (after the ini and the command line)"); }
  for each Corte c:
    actual = Load32(base, 0x8374C45C + c.off);
    if (!c.tomado || actual != c.escrito) { c.juego = actual; c.tomado = true; }   // the game's own value
    nuevo = master ? Compute(c, c.juego) : c.juego;
    if (nuevo != actual) { Store32(base, 0x8374C45C + c.off, nuevo); changed += "name old -> new (game g); "; }
    c.escrito = nuevo;
  if (primera) { LogAll(base, "first Swap, after lp3_ue3_*"); primera = false; }
  else if (!changed.empty()) REXLOG_WARN("[LP3 ue3] live: {}", changed);
```
Cost: 8 loads per frame, no lock (one thread). Float field +8: compute in float (`std::bit_cast`), keep the game's
raw word in `juego`. Clamp ParticleLODBias at >= 0 and DetailMode to 0..2.

### 4.4 Boot log (the answer to section 2)
`LogAll(base, when)`: three REXLOG_WARN lines (the bench uses WARN so they survive the log level), one per type,
from the table of section 6:
```
[LP3 ue3] <when>: GSystemSettings 0x8374C45C, 101 fields
[LP3 ue3] ints: DetailMode 2; SkeletalMeshLODBias 0; ParticleLODBias 0; ...
[LP3 ue3] floats: MaxDrawDistanceScale 1; ...
[LP3 ue3] bools: SpeedTreeLeaves True; ... Distortion True; DropParticleDistortion False; ...
```
Then one line with the cvars: `[LP3 ue3] cuts: lp3_ue3_settings 1, distortion 0 ... ; written: Distortion True ->
False, ...`. Also, every 60 s, the 8 written fields if any differs from what was written (should never print).

### 4.5 Bench
Add the live cvars to `Validate()` in lp3_bench_impl.h:104-113 (bools: lp3_ue3_settings, lp3_ue3_distortion,
lp3_ue3_drop_particle_distortion; ints: lp3_ue3_particle_lod_bias, lp3_ue3_shadow_filter_bias,
lp3_ue3_draw_distance_scale). Suggested tests for lp3_bench.toml (live, in a fight with explosions): 13 =
lp3_ue3_distortion true/false; 14 = lp3_ue3_shadow_filter_bias 0/-1; 15 = lp3_ue3_particle_lod_bias 0/1/2; 16 =
lp3_ue3_draw_distance_scale 100/75. CompositeDynamicLights / DetailMode are not live: compare two boots (or two
map loads) instead.

### 4.6 Build
Only app/src changes: normal Switch build, no codegen, no post_codegen (Phase 1 names no sub_X). Plan leve: Opus
reviews the diff before sending.

## 5. Phase 2 hooks (not now; for the record)
In this codegen every call is `__imp__sub_X(ctx, base)` (tools/direct_calls.py); a `REX_HOOK_RAW(sub_X)` only sees the
function table (indirect calls) until the direct call sites are switched back to `sub_X(ctx, base)`.
- Initialize: `REX_EXTERN(__imp__sub_825F09C8); REX_HOOK_RAW(sub_825F09C8) { __imp__sub_825F09C8(ctx, base);
  lp3::ue3::AfterInitialize(base); }`; call sites renut_recomp.65.cpp:19408 and :19654: `__imp__sub_825F09C8(ctx,
  base); REX_R1_RELOAD();` -> `sub_825F09C8(ctx, base); REX_R1_RELOAD();`.
- LoadMap: `REX_HOOK_RAW(sub_82757300)`: read URL.Map (FString at ctx.r4 + 28: Data, ArrayNum; UTF-16BE) as XMOW's
  LeerMapaUrl (xmow_resolucao_interna.cpp:1012-1026, with a readability check: the URL is on the heap), classify
  `<name>_P` (case-insensitive, path and extension dropped) = gameplay, then the original. Call site
  renut_recomp.89.cpp:17964 -> `sub_82757300(ctx, base); REX_R1_RELOAD();`.
- Either by hand (as done for 823E2A98 / 823DD178, gfx-images-t15.md:118-125) or `python tools/direct_calls.py --redo
  --gen app/generated` after the hook exists in app/src. Do not touch codegen.build.stamp. No copies in generated/hot.

## 6. All fields (offset from 0x8374C45C, from the table at 0x83697FE0)
```
enum class Tipo : uint8_t { kInt, kFloat, kBool };
struct Campo { uint32_t off; Tipo tipo; const char* nombre; };
constexpr Campo kCampos[] = {
    {4, Tipo::kInt, "DetailMode"},
    {8, Tipo::kFloat, "MaxDrawDistanceScale"},
    {12, Tipo::kBool, "bUseMaxQualityMode"},
    {16, Tipo::kBool, "SpeedTreeLeaves"},
    {20, Tipo::kBool, "SpeedTreeFronds"},
    {24, Tipo::kBool, "StaticDecals"},
    {28, Tipo::kBool, "DynamicDecals"},
    {32, Tipo::kBool, "UnbatchedDecals"},
    {36, Tipo::kFloat, "DecalCullDistanceScale"},
    {40, Tipo::kBool, "DynamicLights"},
    {44, Tipo::kBool, "CompositeDynamicLights"},
    {48, Tipo::kBool, "SHSecondaryLighting"},
    {52, Tipo::kBool, "DirectionalLightmaps"},
    {56, Tipo::kBool, "DisableMPParticleDynamicLighting"},
    {60, Tipo::kBool, "MotionBlur"},
    {64, Tipo::kBool, "MotionBlurPause"},
    {68, Tipo::kBool, "DepthOfField"},
    {72, Tipo::kBool, "AmbientOcclusion"},
    {76, Tipo::kBool, "Bloom"},
    {80, Tipo::kBool, "bAllowLightShafts"},
    {84, Tipo::kBool, "Distortion"},
    {88, Tipo::kBool, "FilteredDistortion"},
    {92, Tipo::kBool, "DropParticleDistortion"},
    {96, Tipo::kBool, "bAllowDownsampledTranslucency"},
    {100, Tipo::kBool, "bDownsampleSceneTranslucency"},
    {104, Tipo::kBool, "bAllowDownsampledTranslucencyBehindFogVolumes"},
    {108, Tipo::kBool, "LensFlares"},
    {112, Tipo::kBool, "FogVolumes"},
    {116, Tipo::kBool, "FloatingPointRenderTargets"},
    {120, Tipo::kBool, "OneFrameThreadLag"},
    {124, Tipo::kInt, "SkeletalMeshLODBias"},
    {128, Tipo::kInt, "ParticleLODBias"},
    {136, Tipo::kBool, "AllowOpenGL"},
    {140, Tipo::kBool, "AllowRadialBlur"},
    {144, Tipo::kBool, "AllowSubsurfaceScattering"},
    {148, Tipo::kBool, "AllowImageReflections"},
    {152, Tipo::kBool, "AllowImageReflectionShadowing"},
    {156, Tipo::kInt, "MotionBlurSkinning"},
    {160, Tipo::kFloat, "TessellationAdaptivePixelsPerTriangle"},
    {164, Tipo::kBool, "HighPrecisionGBuffers"},
    {168, Tipo::kBool, "bAllowSeparateTranslucency"},
    {172, Tipo::kBool, "bAllowPostprocessMLAA"},
    {176, Tipo::kBool, "bAllowHighQualityMaterials"},
    {180, Tipo::kInt, "MaxFilterBlurSampleCount"},
    {184, Tipo::kBool, "bAllowFracturedDamage"},
    {188, Tipo::kFloat, "NumFracturedPartsScale"},
    {192, Tipo::kFloat, "FractureDirectSpawnChanceScale"},
    {196, Tipo::kFloat, "FractureRadialSpawnChanceScale"},
    {200, Tipo::kFloat, "FractureCullDistanceScale"},
    {204, Tipo::kBool, "DynamicShadows"},
    {208, Tipo::kBool, "LightEnvironmentShadows"},
    {212, Tipo::kInt, "ShadowFilterQualityBias"},
    {216, Tipo::kInt, "MinShadowResolution"},
    {220, Tipo::kInt, "MinPreShadowResolution"},
    {224, Tipo::kInt, "MaxShadowResolution"},
    {228, Tipo::kInt, "MaxWholeSceneDominantShadowResolution"},
    {232, Tipo::kFloat, "ShadowTexelsPerPixel"},
    {236, Tipo::kFloat, "PreShadowResolutionFactor"},
    {240, Tipo::kBool, "bEnableBranchingPCFShadows"},
    {244, Tipo::kBool, "bAllowHardwareShadowFiltering"},
    {248, Tipo::kBool, "bEnableForegroundShadowsOnWorld"},
    {252, Tipo::kBool, "bEnableForegroundSelfShadowing"},
    {256, Tipo::kBool, "bAllowWholeSceneDominantShadows"},
    {260, Tipo::kBool, "bUseConservativeShadowBounds"},
    {264, Tipo::kFloat, "ShadowFilterRadius"},
    {268, Tipo::kFloat, "ShadowDepthBias"},
    {272, Tipo::kFloat, "HardwarePCFShadowDepthBias"},
    {276, Tipo::kFloat, "HardwarePCFShadowSlopeScaleDepthBias"},
    {280, Tipo::kFloat, "PerObjectShadowTransition"},
    {284, Tipo::kFloat, "PerSceneShadowTransition"},
    {288, Tipo::kFloat, "CSMSplitPenumbraScale"},
    {292, Tipo::kFloat, "CSMSplitSoftTransitionDistanceScale"},
    {296, Tipo::kFloat, "CSMSplitDepthBiasScale"},
    {300, Tipo::kFloat, "CSMMinimumFOV"},
    {304, Tipo::kFloat, "CSMFOVRoundFactor"},
    {308, Tipo::kFloat, "UnbuiltWholeSceneDynamicShadowRadius"},
    {312, Tipo::kInt, "UnbuiltNumWholeSceneDynamicShadowCascades"},
    {316, Tipo::kInt, "WholeSceneShadowUnbuiltInteractionThreshold"},
    {320, Tipo::kInt, "ShadowFadeResolution"},
    {324, Tipo::kInt, "PreShadowFadeResolution"},
    {328, Tipo::kFloat, "ShadowFadeExponent"},
    {1028, Tipo::kBool, "OnlyStreamInTextures"},
    {1032, Tipo::kInt, "MaxAnisotropy"},
    {1036, Tipo::kFloat, "SceneCaptureStreamingMultiplier"},
    {1040, Tipo::kBool, "UseVsync"},
    {1044, Tipo::kFloat, "ScreenPercentage"},
    {1048, Tipo::kBool, "UpscaleScreenPercentage"},
    {1052, Tipo::kInt, "ResX"},
    {1056, Tipo::kInt, "ResY"},
    {1060, Tipo::kBool, "Fullscreen"},
    {1064, Tipo::kInt, "MaxMultiSamples"},
    {1068, Tipo::kBool, "bAllowD3D9MSAA"},
    {1072, Tipo::kBool, "bAllowTemporalAA"},
    {1076, Tipo::kFloat, "TemporalAA_MinDepth"},
    {1080, Tipo::kFloat, "TemporalAA_StartDepthVelocityScale"},
    {1084, Tipo::kBool, "bForceCPUAccessToGPUSkinVerts"},
    {1088, Tipo::kBool, "bDisableSkeletalInstanceWeights"},
    {1092, Tipo::kBool, "AllowSecondaryDisplays"},
    {1096, Tipo::kInt, "SecondaryDisplayMaximumWidth"},
    {1100, Tipo::kInt, "SecondaryDisplayMaximumHeight"},
    {1104, Tipo::kBool, "Use16BitTextureMovies"},
};
```
(+0 and +132 are not settings; +332..+1027 is the texture LOD block.)

## 7. Risks
- R1. The cut may already be the game's value (section 2). The first boot log decides; no gain is promised except
  Distortion, and even that only if LP3's explosions use distortion materials (heat haze). DropParticleDistortion has
  no reader: zero effect by construction.
- R2. **Shader variants.** ShadowFilterQualityBias -1 makes the engine pick the lower-quality shadow projection shader;
  CompositeDynamicLights and DetailMode can select other material permutations. Those variants may not be in the
  SD's DKSH cache (deko3d_shaders.bin, built from what the console saw): first use compiles on the console (15-38 ms
  each, the shader notice shows). Check `uam compiles` / `DKSH added` and `[LP3 stall]` in the t42 log; if they rise,
  rebuild the cache from the SD's pipeline_list.bin as in t27/t38.
- R3. Attach-time fields (CompositeDynamicLights, DetailMode, DynamicLights) only reach components attached after the
  write: the frontend keeps the game's values; a change in the menu shows from the next map. No reattach is done
  (XMOW crashed reattaching live, 0.1.22).
- R4. The writes run on the thread that calls D3DDevice_Swap. The bench calls it the game thread; in UE3 it may be the
  rendering thread. Either is safe for single 32-bit stores of these flags (each reader tests the word once per use);
  no FlushRenderingCommands is needed (no render-side copy exists, section 1.2).
- R5. Never write FogVolumes (+112), DynamicShadows (+204), ResX/ResY/ScreenPercentage (+1044..+1056) or
  DirectionalLightmaps (+52, ApplyNewSettings puts it back anyway). Shadow resolution only at Initialize (Phase 2): the
  shadow targets are sized from it.
- R6. ParticleLODBias +1 drops detail of particle systems that have LOD levels: explosions may look thinner. A/B with
  prints (bench test 15) before keeping it on by default.
