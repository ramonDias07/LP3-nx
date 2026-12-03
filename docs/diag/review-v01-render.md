# Review v0.1: render core (lp3-nx, HEAD 66442fcb, base bac0436f)

Date: 2026-12-02. Read-only review; nothing was built or run. Every confidence level below comes from reading the code,
not from a console log.

Scope: `app/src/renut_engine/gpu/render/draw.cpp`, `textures.cpp`, `surfaces.cpp`, `pipeline.cpp`;
`app/src/renut_engine/gpu/d3d/hooks/state.cpp`, `draw.cpp`, `device.cpp`, `resource.cpp`; `d3d_native_state.cpp`,
`d3d_native.h`; `app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_recompiler.cpp`.

How it was done: the diff `bac0436f..HEAD` of these files is about 13,400 lines, so it was split among five readers
(draw.cpp in three slices, the other render files, the d3d hooks). I then re-read the code behind D1, D2, D3 and D4
myself. The other rows rest on one reader each.

## Summary

| Kind | Count | Note |
|---|---|---|
| Defects, high | 0 | |
| Defects, medium | 2 | D1 is latent (not known to fire today); D2 is open since code-review-t15 |
| Defects, low | 14 | 5 of them sit behind a cvar that is off, or need a device failure |
| Optimizations | 9 | All are CPU nanoseconds per draw. None is expected to move fps: the frame is GPU-bound |
| Dead code / simplifications | 24 rows | About 1,100 lines of ended experiments in draw.cpp alone |

The default-on LP3 paths (flare half resolution, fixed16 bias at the resolve, resolve copies 3, fetch-conversion
spec words for slots 8-15, the BeginIndexedVertices hook, the UP validation) held up against the attempts to break
them. A large part of the diff is not LP3 code: it came with the base sync (asura, ssasr, dmc, deadpool, sasrt, blur,
s4ep2 keys). Those blocks were read for breakage on LP3's path, not audited one by one.

## Table 1: defects

File paths are under `app/src/renut_engine/gpu/`. Line numbers are in the current files.

| ID | Sev | file:line | What is wrong | Failure scenario | Proposed fix | Confidence | How to confirm |
|---|---|---|---|---|---|---|---|
| D1 | medium (latent) | render/textures.cpp:2653 (with 2584-2590 and 2680-2725) | The LP3 stacked LUT texture is published with `fx->slot_texture = true`: the line excludes only `depth_source` and asura's `stacked_source`, not LP3's `stack_src`. On the fast re-bind path, `RefreshBindingLocked` (2687) then treats it as a guest-memory texture, hashes guest memory and calls `Upload` over the copied LUT (2719-2722). It also sets `checked_frame`, so the once-a-frame copy at 2585 is skipped for that frame. | A frame samples the colour-grading LUT and nothing bumped its page epoch since the last bind. Today the per-frame hand-over of the 16x512 resolve bumps it, so the full bind runs first. If the game skips one LUT resolve, or the hand-over is refused: the LUT is overwritten from guest memory (zeros), giving a black or wrongly graded picture until the next LUT resolve. | `fx->slot_texture = !depth_source && !stacked_source && !stack_src;` and make `RefreshBindingLocked` return false for such a binding, so the full bind (and the copy) runs. | Code path proved by reading. Whether LP3 ever reaches it: suspect. A possible link, unproved: the "flicker only at the end of a cutscene" note of t43. | One-shot log in `RefreshBindingLocked` when it reaches `Upload` for a texture whose base page is a resolve target. |
| D2 | medium | render/draw.cpp:19991 (cvar at :112, default true) | Still open from code-review-t15 M1. `lp3_renut_clear_spares_7e3_alias` skips the 7e3 (0x3F) alias on every colour clear through any other view. It tests only the alias's format, not the clearing view (the intended case is the 8888 light-attenuation view) or the colour (white). | The game clears the scene EDRAM through the 0x36 view to black (frame start, menu, loading), then draws into the 7e3 view without covering every pixel. The 7e3 image keeps the previous scene: ghosting in the uncovered area. | Spare only when the cleared target (`src_c`, already in the `aliases` pair) is format 0x06; optionally only for a white clear. | Code proved by reading. Visible effect in LP3 unconfirmed; v0.1 shipped with it. | The existing log "clear through format XX ... leaves the 7e3 view" prints the clearing format. Raise its limit of 4 for one run and look for XX other than 06. |
| D3 | low (latent) | render/pipeline.cpp:1426 | `Specialised()` loops `i < 20`, but `sasrt_words` has 24 entries since LP3 added [20]-[23] (pipeline.h:115). code-review-t15 had checked a range-for here; the asura sync replaced it, so this is a merge regression. | A key whose only specialisation is in words 20-23 (fetch constants 8-15) is treated as generic and is built synchronously on the render thread instead of drawing with the generic pipeline meanwhile: one `[LP3 stall]` hitch. Rare, because other fields are usually set too. | Loop to `std::size(key.sasrt_words)`. | Proved by reading; impact probably nil today. | A `[LP3 stall] ... built here` line for a pipeline whose variant has only constants 978-985. |
| D4 | low | render/surfaces.cpp:1829-1881, render/draw.cpp:3770-3812 | The flare half target copies the scene's format and `color_info_word` but not `sasrt_fixed16`. `Lp3DeferredDrawBias` (draw.cpp:820) defers the exponent bias only for a fixed16 target, so a flare redirected from a fixed16 scene with a non-zero bias would be drawn with the shader-side bias and composited ONE+ONE into a scene stored without it. | Only if a flare (PS 2798DBD4 or E5C7F46D) is ever drawn into a fixed16 target with a non-zero bias. LP3 draws them into the 7e3 scene, so not today. Result would be flares brighter or darker by 2^bias. | In `Lp3FlareHalfRedirectLocked`, fall back (draw at full resolution) when `scene->sasrt_fixed16`. One line. | Suspect; I found no LP3 case. | `[LP3 flare half] accumulation target ... format N`: N is never a 16-bit format. |
| D5 | low | render/draw.cpp:252, 3977, 13783, 17476, 19360-19405 | `lp3_renut_particle_alpha_discard` is on by default with two hashes, yet t45 measured it inert ("0 draws of listed PS"). If the hashes ever match (pak or hash change), it forces alpha test "greater 2/255" on those particles and compiles a new variant per shader mid-game, with no toml change. | A later build where a hash matches: faint particles lose pixels and shader stalls appear. | Default the list to empty, or delete the feature (table 3). | Proved by reading; inert per ESTADO t45. | `[LP3 particle alpha] 10 s`: "draws of listed PS" is 0. |
| D6 | low | render/textures.cpp:1148-1151 | When the stacked copy flips `t.view_swap_red_blue`, it resets `view_swizzle` but keeps `t.swizzle_views` created before the flip. | The LUT texture was bound from guest memory with a swizzle other than its own, then the alias starts: the cached view is reused with red and blue swapped (the t11 orange snow). Needs a non-default swizzle on the early bind. | Retire and clear `t.swizzle_views` when the flag flips. | Suspect. | Check whether `swizzle_views` is non-empty at the flip. |
| D7 | low | render/textures.cpp:1144, 2585 | Open from the notes of code-review-t15 M4. The result of `Lp3MaterialiseLocked` is ignored, and the copy is keyed on `checked_frame`, so a LUT resolved again after the frame's first bind is one frame late. | Hand-over source retired before the bind: stale or undefined LUT for one frame. | Skip the copy when the materialise fails; key the copy on the source's resolve sequence (also O6). | Proved by reading; low impact. | Code path only. |
| D8 | low | render/draw.cpp:20013-20018 | The alias-clear take (`lp3_renut_resolve_copies` bit 1, default on) runs before `BindTargets(a)` is tested. If the bind fails, the images are already swapped and the alias is skipped without its clear. | Framebuffer creation fails (device lost, out of memory): the alias holds the destination's old image. | Take only after `BindTargets(a)` succeeds. | Proved by reading; needs a bind failure. | Code path only. |
| D9 | low | render/draw.cpp:22277-22295 | The overwritten-resolve drop (bit 2) releases the old resolve before the new one is known to land. A biased or DOF-scaled resolve whose draw fails ends in a warn-only branch. | A drawn resolve fails (no descriptor slot): the destination has undefined content instead of the older resolve. | Refuse the drop when the resolve will be drawn and the destination is not a render target. | Suspect; both branches are already error paths. | `[LP3 resolves]` "overwritten dropped N" against the "not drawn" warnings. |
| D10 | low | render/draw.cpp:3661-3690, 3711-3737 | Every early return in `Lp3FlareHalfEndRunLocked` after flares were drawn into the half target (no command list, no descriptor slot, bind or pipeline failure) drops that run's flares; only a counter records it. | Descriptor or device pressure: lens flares vanish for a frame. | Acceptable; add a WARN at power-of-two counts so it shows in a user log. | Proved by reading; t34 measured 0. | `[LP3 flare half] ... lost N`. |
| D11 | low | render/draw.cpp:16840 against 3859-3886 and 17180 | The "is this a flare" check uses the device's PS; the redirect uses the PS that `DrawStateLocked` resolved. If that one is null or replaced for a flare hash, the run stays open and the draw goes to the scene before the composite. | Order only, and additive; no visible effect expected. | In the redirect, end the run when `!ps` while a run is active. | Suspect. | Draw-log burst while a run is open. |
| D12 | low (latent, cvar off) | render/draw.cpp:14031-14033 with 14443 | With `deadpool_rs_key_words` (default true) a render-state number means "words masked by this draw's shaders". The host-packet shortcut reuses a number stored by a draw that may have had other shaders. | Only if `banjo_renut_host_packets` is turned on (default false, not in lp3.toml): a pipeline specialised for another bool set, so a wrong shader branch on some draws. | In the key-words branch always call `RenderStateIdLocked`, or store the number per shader pair. | Likely, reasoned not run. Base-sync code. | Read 14020-14035 against 14440-14445. |
| D13 | low (cvar off) | render/draw.cpp:15282-15310 | `Lp3FlareTexcoord` checks the element offset against the stride but not offset plus size. | Only with `lp3_renut_flare_cull != 0` (default 0): reads under 16 bytes past the renderer's own copy; a garbage bound, no crash expected. | Moot if the flare cull is deleted (table 3). | Suspect. | Code path only. |
| D14 | low (diag off) | d3d/hooks/state.cpp:69-80 | `ViewportLogAfter` reads Katamari device offsets as literals (0x3160, 0x317C, 0x2E48). LP3's are `kDeviceOffsetViewport`, `native::off::ScissorRect` (0x32FC) and 0x3000. These are the only literals in the hooks that were not remapped. | `katamari_diag_viewport_log_s > 0`: the "[vplog] after" lines print unrelated words and mislead a diagnosis. No effect in release. | Use the named offsets, or delete the diagnostic. | Proved by reading. | Turn the key on and compare with the SetViewport arguments. |
| D15 | low | d3d/hooks/draw.cpp:198-212 | `DrawVerticesUP_hook` has no size check, unlike the indexed UP hook (222-249). `vertex_count * stride` is a 32-bit product used as the copy size while the count is kept whole. | Needs garbage arguments from the game: a short copy that the renderer over-reads, or a huge copy that aborts on the game thread. Never seen. | Same bound as the indexed hook (stride 1..1024, count <= 0x100000, 64-bit product <= 32 MiB), log and drop. | Suspect. | A log in the reject path; expect 0. |
| D16 | low | d3d/hooks/draw.cpp:398-403 | A BeginIndexedVertices draw is queued only at the hooked End, or at the next Begin. If any caller ends inline (without calling sub_823E2A88) its draw is queued late, with later state and outside its occlusion query. | A shadow-volume query counting 0 or a neighbour's pixels. The t44 log ("host drew none" 0) argues against it. | Optional net: flush the pending draw at the top of QueueDraw / QueueClear / Resolve when one is pending. | Suspect. | One-shot log when `BeginIndexedVertices_hook` finds a pending draw at line 381. |

Closed findings of earlier reviews that were checked and are fixed in the current code: code-review-t18 M3 and L4
(32 MiB bound and restart index in the indexed UP hook), code-review-t15 M4 (scaled-destination guard of the LUT copy).
Still open: t15 M1 (D2 above), the M4 notes (D7), the t21-A nits of the variant-log writer (key off in the release
toml), and the undecided key `lp3_renut_view_written_since` of t21-B (table 3).

Candidates that were refuted, so nobody raises them again:

| Candidate | Why it does not hold |
|---|---|
| Fast path skips the flare run-end check | `FastDrawLocked` is only called after the check at draw.cpp:16840; flare shaders are forced off the fast path at 13364 |
| Dangling `g_lp3_flare_run.half` | One static surface (surfaces.cpp:1830), recreated only at a run start |
| A redirected flare leaks its half target into the next draw | The reuse key is saved before the redirect (17161-17171) and compares colours and depth |
| Spec-keep misses the new fetch 8-15 words | `SpecInputsSame` compares every fetch slot (9314-9388); words map to [20]-[23] without overlap |
| `Lp3DeferredDrawBias` mask 0x1E1E1E1E | Matches the four factor fields; MakeKey and both write loops use the same function |
| UP vertex or index pointers read late by the render thread | Copied on the game thread at queue time (queued.cpp:2739-2747) |
| Index below MinVertexIndex over-reads | render/draw.cpp:8310, 8329, 8547, 8660 reject or clamp against the vertex count |
| kMaxAnisotropy 0x2A70 / kZFilter 0x2A8A look out of pattern | d3d.h:243-266 static_asserts them (XDK 21250 layout) |
| Resolve census counters race | Atomics, and the destination map has its own mutex |
| v7 to v8 pipeline-list conversion | Bounds and the zero fill are right |

## Table 2: optimizations

Read this first: none of these is expected to change fps. The measurements in the technique bank say the frame is
GPU-bound and that fights follow the draw count on the GPU side; everything below is CPU work on the render or game
thread, in the range of nanoseconds per draw. They are worth doing only as part of the cleanup in table 3. No larger
per-draw cost (hash, allocation or lock per draw) was found in LP3's own code. Nothing below repeats a discarded item
(flare cull, flare at 1/4, sRGB, alpha discard, ports 345/346, scene restore by swap).

| ID | file:line | What it costs today and why | Proposed change | Expected gain and basis | Risk | How to measure on the console |
|---|---|---|---|---|---|---|
| O1 | render/draw.cpp:13362-13366 (with 12846-12859, 3633) | Every fast draw with a pixel shader runs `Lp3SkipPsListed`, three relaxed atomic loads and up to six 64-bit compares (skip_ps, skip_flare, flare_cull, flare_half). The answer changes only with the shader or a bench switch. | One `lp3_special` bit in the draw summary of the PS (next to `scene_end`, 4571-4576), tested inside the existing `shaders_changed` block (13335-13338). Invalidate fast state when a bench switch flips. | 5-10 ns per draw, about 5 µs per frame at 600 draws. Estimate from reading. | Low: a missed invalidation draws a flare at full resolution once. | Not measurable alone. Check `[LP3 flare half] 10 s` keeps the same redirected count. |
| O2 | render/draw.cpp:2728-2745; callers 20425-20440, 20641, 21360-21367, 22241-22254, 22277-22295, 22364-22412 | The t46 resolve census is never gated: each resolve does 3-6 atomic adds (LL/SC loops on the A57) and `Lp3RcDestAdd` takes a mutex and does an `unordered_map` insert, even with logging off. | Gate on one start-time diag flag, or delete (table 3). | A few µs per frame at most (tens of resolves per frame). Reading only. | None; the `[LP3 resolves]` line goes away unless enabled. | Render-thread ms in the `[renut] 10.0 s` line at best. |
| O3 | render/draw.cpp:14349-14353, 18229-18234 (with 861) | `Lp3DofBlurScaleOn()` (static guard plus float compare) per written colour target per draw, for a diagnostic whose cause was fixed in uam (t26). | Delete with the diagnostic (table 3). | A few ns per draw. | None; default 1.0 is off. | Not measurable. |
| O4 | render/draw.cpp:3977-3995, calls at 13783 and 17476 | `Lp3ParticleAlphaDiscard` compares the PS hash with two hashes in the alpha block of both draw paths because the default list is not empty. | Empty default or delete (D5, table 3). | Two compares per draw. | None while it never matches. | `[LP3 particle alpha]` line still 0. |
| O5 | d3d/hooks/draw.cpp:831 and :346 | `logged.fetch_add(1) < 4` runs on every call for the whole session; without LSE that is an LDXR/STXR pair. :831 is every Scaleform shape, :346 every shadow-volume draw. | `if (logged.load(relaxed) < 4) [[unlikely]] { if (logged.fetch_add(1) < 4) log; }` | Tens of ns per such draw. | None. | Not measurable alone. |
| O6 | render/textures.cpp:2585-2589, 1142-1170 | Every frame: materialise the handed-over 16x512 LUT resolve (one draw), three layout transitions and 16 `copyTextureRegion`. | Copy only when the source's resolve sequence changed. Do it together with D1 and D7. | About zero if the game resolves the LUT every frame, as it seems to; otherwise tens of µs of render thread and 16 small GPU copies. | Low. | `[renut] 10.0 s` render-thread ms, same save. |
| O7 | render/draw.cpp:20662-20697 | `DepthHandOverBeforeBindLocked` allocates a `std::vector` on the heap at every call (once per shadowed light), plus a formatted list for a 48-line diagnostic. Base code that LP3 hits. | Static scratch vector, as `ClearTargets` does. | One malloc/free per handed bind. | None (render thread, under the lock). | Not measurable alone. |
| O8 | render/draw.cpp:19991, 21290, 21316 | `REXCVAR_GET` of init-only or dead keys inside the alias and resolve loops. | Read once into a static bool. | Negligible. | None. | Not measurable. |
| O9 | render/draw.cpp:16840 with 3859-3886; 19394, 3893 | The draw that ends a flare run looks its shader up twice and updates an "ended by" census; two `steady_clock::now()` per frame feed 10 s lines. | End the run after the lookup at 16870 using that `ps`; drop the end census; share one timestamp. | Negligible time, about 60 lines less. | Low. | `[LP3 flare half]` composites per frame unchanged (about 1.25). |

Examined and left alone: the SetRenderState / SetSamplerState / SetTexture / SetStreamSource hooks cost one latched
bool each when their census is off; the index scan in the UP hooks runs over tens of indices; the pipeline timing is
only on the slow path; the sRGB and asura checks are latched static bools.

## Table 3: dead code and simplifications

Removing an LP3 experiment that the in-game bench or the menu still drives needs the app-layer side removed too
(another reviewer's area); those rows say so.

| file:line | What | Why it is safe to remove |
|---|---|---|
| render/draw.cpp:196-220, 12856-12859, 13365 (term), 15258-15477, 16930-16936 | Lens-flare cull: `lp3_renut_flare_cull`, `_min_q16`, `Lp3PsConst`, `Lp3FlareTexcoord`, `Lp3FlareTextureRange`, `Lp3FlareCensus`, `Lp3FlareCull` (about 240 lines) | ESTADO t32: 0 cuts in about 2500 veils per 10 s, discarded; default 0; replaced by flare half. Bench tests 6 and 7 go with it. Removes D13. |
| render/draw.cpp:252-281, 3974-3996, 13783, 17476, 19356-19410 | Particle alpha discard (two cvars, live callback, per-frame function, two per-draw calls, 10 s line) | t45 and the technique bank: inert, 0 draws of the listed PS. First confirm in a v0.1 log that the count is still 0. Any menu or bench writer of `g_lp3_pad_pending` goes with it. Removes D5 and O4. |
| render/draw.cpp:285-300, 851-867, 14352-14353, 18233-18236, 21083-21087 and 21134-21138 (`rgb_scale` parameter), 22330-22334, 22457-22464, 22491-22497; `HostSurface::lp3_dof_writes`; `Lp3DiagConstPsSet` near 11790 | DOF x4 diagnostics: `lp3_renut_diag_dof_blur_scale`, `lp3_renut_diag_const_ps` | The cause was proved to be the uam peephole bug and fixed (t26, dof-x4-binary.md). Default 1.0 is off; ESTADO says the key was never put in the toml. Removes O3. |
| render/draw.cpp:157, 18324-18325, 18417-18828, 18831-18832, 22661-22663 | Value probe (`Lp3Probe*`, about 410 lines, 4 MB readback buffer per frame slot when on) | Diagnostic of the t20-t25 light and DOF hunts, all closed; default off. Keep only if another colour-value hunt is expected. |
| render/draw.cpp:2704-2796 and every `Lp3RcAdd` / `Lp3MatCauseScope` / `Lp3RcLater` call; `kRcColorRoKept`, `kRcStencilKeepRo` at 2724, 2853, 2868 | Resolve census of t46 and t47 | t46 is proved and default; t47 measured 0/0. It only prints, and its "F2 not built" text is stale. Alternative: keep behind a diag flag (O2). |
| render/draw.cpp:122-126, 19982-19984, 20066-20073, 21285-21304, 21319; surfaces.h:82 (`lp3_spared_writes`) | `lp3_renut_view_spared_7e3` | Default off; ESTADO 25/11: the rule never fired, the cause was the EDRAM wipe; t15 M2 called it risky. |
| render/draw.cpp:3650-3658, 3864-3883, 3901-3928 | Flare run "ended by" hash census | Added for the t40 fuzzy analysis, which was discarded; feeds one log line. |
| render/draw.cpp:224-235, 3793-3798 (`mode`) | Flare half mode 2 (quarter resolution) | t34: same fps as half, squarer flare; default 1. Bench test 9 goes with it. |
| render/draw.cpp:239-250 | `lp3_renut_resolve_copies` bit 4 "reserved", range 0..7 | Never built (the scene-restore swap is not an identity). Range can be 0..3. |
| render/draw.cpp:184-194, 12851-12854, 12864, 16874-16876 | `lp3_renut_skip_flare_veil` live switch | Closed measurement (t30 test 1: +6 fps but removes all the light). `lp3_renut_diag_skip_ps` does the same at start. Remove with bench test 1. |
| render/draw.cpp:165, 21273-21276 | `lp3_renut_view_written_since` (default false) | Left undecided after code-review-t21-B (its case d). Decide or delete; with `prefer_7e3` on it only changes warnings. |
| render/draw.cpp:142-154, 21332-21345 | `lp3_renut_diag_drawlog_on_stale` trigger | Off by default and in the toml; ESTADO t39 found these bursts caused the stalls they were meant to explain. The capture trigger can stay. |
| render/draw.cpp:3056-3105, 14332, 18192 | `Lp3ProfileVariantStateLocked` ("time on generic variant", perf-t20) | Runs only with the GPU profile on (off in release); the stalls were closed by the prebuilt cache (t27). Low priority: free when off. |
| render/textures.cpp:830-845 | `[lp3 tex] upload` diagnostic (first 48 DXT uploads, scans up to 64 KB each) | The black-3D investigation (t8-t10) is closed; log only. |
| render/textures.cpp:1108-1113 | `lp3_renut_stacked_resolve_alias` cvar | The experiment ended: off gives a black graded frame. Make the behaviour unconditional. |
| render/pipeline.cpp:1166-1168 | `memset` of words [20]-[23] in the v7 conversion | `record.resize(sizeof(PipelineKey), 0)` already zeroes them. |
| d3d/hooks/state.cpp:33-38, 55-80, 320-328, 336-343, 350-360 | `katamari_diag_viewport_log_*` and `ViewportLogAfter` | Another game's diagnostic, default 0, and wrong on LP3 (D14). Base-sync code: it returns at the next sync unless dropped upstream. |
| d3d/hooks/draw.cpp:289, 338 | `g_indexed_left_out` | Written, never read. |
| d3d/hooks/draw.cpp:26-38, 824-829, 841-842 | `lp3_renut_indexed_up`, `lp3_renut_begin_indexed_vertices` (init-only, default true) | Both proved (t15 Scaleform images; t44 shadow volumes). The off path sends draws to an unread ring. Keep only as bisect switches. |
| d3d/hooks/draw.cpp:24 and 39; d3d/hooks/state.cpp:19 and 25 | Duplicate includes | Merge leftovers. |
| render/textures.cpp:1317-1483 and bind hooks 2476-2481, 2506-2512, 2591 | asura's `StackedResolveSource` / `CopyStackedResolve` (default false) | A second mechanism for the same LUT, unreachable while LP3's is on. Base-sync code: removing costs merge conflicts, so keeping it is defensible. |
| render/surfaces.cpp:2023-2043 | ssasr depth-restore-candidates diagnostic | Log only, for another game. Base sync; low value either way. |
| d3d/hooks/resource.cpp:9-17, 37-85, 176-184 | `ilomilo_physical_census` | Another port's leak hunt, default off. Base sync; remove only if the base drops it. |
| d3d hooks bound with `BANJO_RENUT_UNHOOKED_HOOK` (tiling, export, command buffer, predication) | Dead in this port | Listed only so the unhooked set is known. Shared base code: do not remove. |

## What was read, and what was not

| Area | Read | Not read, or only skimmed |
|---|---|---|
| render/draw.cpp diff (7,733 diff lines) | LP3 blocks in depth: flare half, fixed16 bias, resolve copies, clear aliases, sync colour view, fast path call sites, `DrawStateLocked` | Diff lines 3820-4927 (current file about 15710-16820: tile-twin merge, RTT static diag, S4 frame capture), merged upstream code read only at its edges. `banjo_renut_tile_twin_merge` is default true and was not verified idle on LP3. Value probe arithmetic (off). Other ports' blocks (asura 32bpp aliases, ssasr slice-direct and resolve-as-clear, s4ep2, dmc): skimmed; `ssasr_resolve_cleared_as_clear`, `ssasr_depth_slice_direct`, `dmc_gpu_depth_resolve_float_only_fb`, `deadpool_rs_key_words`, `deadpool_rs_id_4way` are default true and have no LP3 A/B on record |
| render/textures.cpp, surfaces.cpp, pipeline.cpp | Diffs in full | `RetireIdleTargetsLocked` and the memory governor beyond the hunks; thread safety of `g_dynamic_steps` when the live range keys change (dynamic resolution is off in the release toml) |
| shader_recompiler.cpp | Diff in full; all changes are offline translator code from the base sync | The do-while structuring was not tested against LP3 shaders |
| d3d hooks, d3d_native_state.cpp, d3d_native.h | Diffs in full | The remapped device offsets and guest addresses could not be checked against the disassembly (generated code off limits); they rest on the static_asserts and on the game running. `occlusion::Answer` / `Issue` bodies (other reviewer). Whether LP3 calls the unhooked Lock3DSurface / LockBox / GetCubeMapSurface |
| Not in the list given to me | - | `d3d/hooks/shader.cpp` (137 changed lines, with `InPlaceShaderHash` and `BindingDeclaration`), `render/draw.h`, `graphics_options.cpp`, `shader_library.cpp`, `ui_scale.cpp`, `vertex_format.cpp`, `tags_narrow_map.h`. Unless another reviewer has them, nobody read them |
| Earlier reviews | Headings of t15, t18, t18-fable, t20, t21-A, t21-B, and a search of them for each candidate | Not re-audited item by item; one of the three draw.cpp readers could not complete that search for its slice (flare cull, alpha discard, rs_key_words), so a repeat there is possible |
| Console evidence | None | No log was opened; "how to confirm" columns are proposals |
