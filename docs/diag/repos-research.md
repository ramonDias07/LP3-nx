# Other ports' performance techniques for LP3 (2026-11-29, read-only research, Opus)

Scope: GPU/CPU wins in related 360 -> Switch ports that LP3 (`lp3-nx`, base renut_nx_ultimate_base **55a432d3 = port
263**, docs/changelog.md:390) does not have yet. Sources: local clones in `Lost Planet 3\fontes\` (singularity-nx 3be5eae,
deadpool-nx-renut 25a2e309, gears2-nx, renut_nx_ultimate_base 55a432d3) and GitHub via `gh api` (upstream base
b724b9f6 = ports 264-393, BanhMi93P/deadpool-nx f09e21e7 v1.0.2, panalexeu/deadpool-nx, cznn999/dishonored-nx,
hedge-dev/UnleashedRecomp). Not repeated here: what levers-from-other-ports.md and explosions-research.md already cover.

## 0. Correction to the starting numbers (logs-teste45/logs/lp3_001.log, window 01:28:22)
- `resolves | colour 1280x720 format 77` is labelled with the **guest** size. It shaded 3.066 M host pixels in 2.08 ms,
  which is about **5.9 full 960x540 passes a frame**, not 4 copies at 720p. The resolves are already scaled. The cost is
  the number of resolves, about one scene resolve per shadowed light (t27-cost.md item 2), not their size.
- Colour hand-over in 10 s: 4076 not drawn, **2136 drawn after all** (267 for a draw writing the target, **1869 "other"**,
  which is BindTargets binding the target again), 675 drawn at once (format or kind), **147 lost**.
- Depth hand-over: 676 not drawn, **675 drawn after all, all "other"**, and 4826 read-only binds kept.
- Occlusion: 220 waits took **3932 ms of 10 s** (17.9 ms each, mostly 16-33 ms). Frame time is 37.5 ms (26.67 fps) and
  the GPU is busy 32.4 ms of it, so the GPU sits idle about **5 ms a frame**. That idle time is the CPU/GPU
  serialisation the waits cause. Early submit did nothing: "list empty 267", because eager_kicks already submits.

## 1. Ranked techniques
| # | Technique | Source | Gain there | In LP3? | How to apply |
|---|---|---|---|---|---|
| 1 | Colour hand-over kept for binds whose colour mask writes no channel of the target (`dmc_renut_color_handover_readonly`, on, exact) | upstream port 346 (dmc_devil-nx e3cbf45e); upstream draw.cpp:2445-2470 (key + HandOverBeforeDrawLocked mask test), 2709-2730 (BindTargets `color_write_mask`) | no timing published (exact, on by default upstream) | **no** (port > 263) | Port the key and the two mask tests, then pass the draw's colour mask from FastDrawLocked/DrawStateLocked to BindTargets. Targets UE3's colour-mask-0 stencil/light-volume binds among the 1869 "other". Each avoided copy is about 0.35 ms (one 960x540 pass) |
| 2 | A draw whose stencil ops are all KEEP is not a depth write (`dmc_renut_stencil_keep_readonly`, on, exact) | upstream port 345; draw.cpp:2424-2440 `DmcStencilWrites`, 5 call sites | upstream: "fewer depth resolves and hand-overs" (test: 0 mismatches in 4 M) | **no** | Port the helper and replace the 5 `(dc&1) && stencil mask` tests. Targets the 675 depth hand-overs drawn after all, out of the 0.84 ms of depth resolves. UE3 light passes that only test stencil keep the depth image |
| 3 | Opaque full-viewport rectangle over a handed target takes the image instead of copying it (`dmc_renut_handover_fullscreen_take`, off, NOT exact) | upstream port 347; draw.cpp:3486-3560 `DmcFullscreenTakeLocked` | none published | **no** | LP3's per-light restore BC4654D7 is a full-screen 7e3 copy (t27 item 2). Port it, then confirm with banjo_renut_diag_resolve_trace that the restore binds the handed surface itself (it may bind the 7e3 view while the 10-bit view holds the hand-over). Turn it on in lp3.toml only after the rectangle is checked |
| 4 | Late occlusion answered "visible" without waiting (`singularity_oclusion_sin_esperar_ms` 3, `_espera_ms` 40) | singularity-nx switch/src/singularity_gpu.cpp:168-174, commit 9ada9019 | waits 3.6-4.9 -> 1.95-2.3 s per 10 s; 25.5-26.8 -> 25.7-27.6 fps; 2/3 of queries still hidden | partly: lp3_renut_occlusion_wait_us exists (1 s); its fallback answers 1000 = visible | Toml only: wait_us 3000 to 40000 (the fallback is visible, so nothing vanishes). Risk: a flare source that is late shows through walls (the t40 lesson). Safer: a size gate in Answer (occlusion.cpp), with a short wait for boxes that once counted more than N px (meshes) and a full wait for small flare boxes. Can recover the ~5 ms idle GPU time |
| 5 | Hand-over "lost" fix: the other destinations are drawn before the last one takes the image | upstream port 279 (sa2-nx 1.0.8), DepthHandOverBeforeBindLocked; port 281 `banjo_renut_ui_scale_handover` | SA2: 600 lost per 10 s -> 0 (frozen shadows fixed); N&B: 5 % lost -> 0 | **no**: LP3 loses 147 per 10 s | Correctness fix (stale textures), adds about one copy where one was lost. LP3 uses the UI scale (57 HUD composites), so 281 also applies |
| 6 | A resolve of a target untouched since its whole clear clears the destination (`ssasr_resolve_cleared_as_clear`, on, exact) | upstream port 378; draw.cpp:19246-19300 | A/B 302, exact | **no** | Port it. Count LP3's cases first with its log line |
| 7 | Lighter UE3 SystemSettings: LightEnvironmentShadows=False, SkeletalMeshLODBias=1, DynamicDecals=False (plus ParticleLODBias, DetailMode=1, which LP3 has) | panalexeu/deadpool-nx README step 6 (Coalesced.ini) | worst second 20 -> 23 fps; 1 % low 15 -> 20; seconds under 25 fps 10 % -> 0-2 % | partly: detail_mode, particle_lod_bias, dynamic_lights, shadow_res_scale exist; **no** LightEnvironmentShadows, SkeletalMeshLODBias or DynamicDecals | Add the three fields to the lp3_ue3 table (lp3_bench_impl.h, written after init as in t42). explosions-research.md puts LightEnvironmentShadows at +208, and 08AC48B3's +1.1 ms looks like light shadows. Test one per run. DynamicShadows stays forbidden (R5) |
| 8 | PGO build (in place) | Deadpool (panalexeu) README; singularity 46b9ced7 | +10 % in a CPU-bound level (24.6 -> 27.0); singularity 5-10 % | **no**: no pgo/ or pgo-inplace/ in lp3-nx | docs/building.md section 4: instrumented NRO, a console session, tools/pgo_merge.py into pgo-inplace, then `-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON`. Helps the render thread and the GFx-bound menus more than the GPU-bound fights |
| 9 | Dynamic resolution, retested alone | BanhMi93P/deadpool-nx v1.0.2 deadpool.toml: 486-720, gpu_ms 21, down_frames 2, up_s 2, cpu_aware | Deadpool ships it as the default | keys exist; off since t41 (mixed with 2 other changes) | Toml only: handheld_low 486, high 540, gpu_ms about 30 for a 30 fps cap. One change per test |
| 10 | Submit worker (`ssasr_submit_worker`, off) | upstream port 376 (ssasr-nx) | -0.9 ms a frame at 1,200 draws (-1.5 at 1,700); render thread +0.9 | **no** | Game thread only. LP3 draws about 600 a frame, so expect less than 0.5 ms. Low priority while GPU-bound |
| 11 | Data and bss on 2 MB blocks (`ssasr_code_blocks_data`, on upstream since port 387) | upstream ports 373/387 | -0.35 ms a frame, about 34 MB more heap | code only (banjo_code_blocks) | Port it, then set the key in lp3.toml. Check the memory headroom first |
| 12 | Codegen: member copies take registers by reference (`SSASR_MEMBER_REFS`), host50 setter batch | upstream ports 379 and 375 | -0.6 ms; 34.9 -> 36.2 fps | **no** | 379 is generic (tools/localize_native.py). 375 depends on the XDK device layout (ssasr 2.0.9328, LP3 21250) and needs its census first |
| 13 | Deadpool render-thread speed-ups (push-constant skip, 4-way render-state table, delta copies) | upstream port 316 | none published | **no** | Comes with a base sync. LP3's render thread (9.9 ms) is not the limit |
| 14 | Tile-twin merge | upstream port 275 | N&B GPU -1.1 to -1.2 ms, +3 fps | **no** | Only if LP3 uses predicated tiling. Check with banjo_renut_diag_tile_twins first; probably 0 (MSAA 1) |
| 15 | 480p internal + CAS | dishonored-nx README (853x480 "steadiest", CAS about 1 ms) | n/a | 540p today | -21 % pixels. A last resort for the heaviest fights |

## 2. Checked, nothing new for LP3
- **singularity SDK 0002** (counts read as the GPU writes them, plus a partial submit while the game waits): LP3 already
  polls each pair's END word (occlusion.cpp ReportCountLocked), and eager_kicks already submits the list (t43/t45
  "list empty"). The remaining waits come from the GPU being behind, so item 4 is the lever, not 0002.
- **nfsmw `resolver_sin_copia`** (rexglue native renderer, -2.36 of 7.41 ms of copies) is the same idea as renut's
  `banjo_deko3d_color_handover`, which LP3 already has. **UnleashedRecomp** video.cpp `ProcStretchRect` defers the copy
  (the texture samples the surface until the surface is written again), the same idea again. **XenonRecomp** is CPU
  only.
- **singularity 0014** (vfetch buffers cached, 23-25 -> 27-30 fps) and nfsmw `geometria_confianza`: renut already has a
  stream cache (cached streams: 116 checks in 10 s).
- **Early-Z for blended draws** (nfsmw_nativo_z_temprana): LP3 already has banjo_deko3d_early_z and zcull.
- **Deadpool v1.0.2 GPU diff** (draw.cpp): frame-diagnostic logging only. Its other items are FMOD, PhysX and LZX
  natives at its own addresses. A StatsGameFrame early-out at log_level warn saves the 10 s report on the game thread,
  so perf tests should run at warn.
- **Deadpool's FASTARGS** register pass: panalexeu measured no gain; singularity measured 23.6 -> 25.8 min fps. It is
  rexglue-SDK specific, and renut's equivalent is item 12.

## 3. Order suggested (one change per test)
1 -> 2 (exact; port from upstream draw.cpp, read the hand-over line), then 5 (correctness), then 4 (toml or size gate),
then 3 after a resolve trace, then 7 (one field per test), then 8 (PGO). Syncing the base to b724b9f6 brings items 1, 2,
5, 6 and 10-13 at once, but it is 130 ports of change. Cherry-picking 345, 346, 279, 281 and 378 is the smaller step.
