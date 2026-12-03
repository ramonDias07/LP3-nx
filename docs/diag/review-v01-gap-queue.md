# lp3-nx v0.1 review: gap pass over the queue, ring, publish and draw.cpp diag sections

Read-only review of branch renut-wip at 0fd0917a, diffed with `git diff -w --ignore-cr-at-eol bac0436f HEAD`.
This pass covers the files that `review-v01-backend.md` left open:

- `backend/queued.cpp`: the whole diff, including everything after line 560.
- `backend/render_thread.cpp`: lines 1-1300, which cover the ring, `BeforePush`, the submit worker, `Push`, `QueuePrefetchedPlain*` and draw runs.
- `backend/video.cpp`: the whole diff, including the ring cleaner, `PublishAll`, `StageSubmitCall`, the S4 slot table, `KickLocked` and `BeginShutdown`.
- `backend/gpu_profile.cpp`: `BeginList`, `EndList`, `Collect` and the frame-diag writer.
- `backend/delta_layout_guard.h`.
- `render/draw.cpp`, about lines 15470-16830: tile twins, the RTT static diag and the S4 frame capture.

D1-D7, O1-O3 and S1-S5 from `review-v01-backend.md` are not repeated here.

Runtime evidence comes from the t63 console log (`trabalho/diagnostico/logs-t63/logs/lp3_001.log`):

- Exactly 1 drawing device and 1 drawing thread ("drawing since the start: 1 devices (BBC90000), 1 threads").
- No "twin" lines at all, so no tile-twin pair ever reached the render thread.
- The layout guard retired about 60 s after boot: "1024 clean looks (130954 marked groups, 5025 changed, every change marked): retired".
- Volume: 15506 draws per 10 s, 447 B per draw, 286 whole copies per 10 s (one rebase per frame).

## Table 1: defects

None of these is hit by LP3 today. Each one was checked against LP3's runtime: 1 drawing thread, no predicated tiling, and staging off.

| ID | severity | file:line | what is wrong | concrete failure scenario | proposed fix | confidence | how to confirm |
|---|---|---|---|---|---|---|---|
| G1 | low (latent) | queued.cpp:1340-1355 (`FlushHeldTwin`) with queued.cpp:1381 (fast exit in `TakeTwinCapture`) | `FlushHeldTwin` stores `g_twin_holding = false` *before* it calls `QueueCapture(held)`. The fast path in `TakeTwinCapture` (`tile < 0 && !g_twin_holding`) reads that flag without `g_twin_mutex`. | Thread B is in the `BeforePush` hook, inside `FlushHeldTwin`: it has cleared the flag but not yet pushed the held delta. Thread A, a chain draw under the chain lock, sees `holding == false` and pushes its own newer delta first. The render thread then applies the deltas out of chain order, so the device state is wrong for one or more draws (wrong textures or constants), until the next rebase. | Clear `g_twin_holding` only after `QueueCapture(held)` has returned. Alternatively, while the hook is installed, take `g_twin_mutex` on the fast path. | race exists: 0.75. Reachable on LP3: about 0.05, because LP3 has 1 thread, never holds a twin and logs no twin lines. | Add a `tile_twin` test with 2 drawing threads plus predicated tiling (N&B-style), and assert the chain sequence numbers in the render-thread apply. On LP3 the simplest move is to turn the feature off (Table 2, F1), which removes the path entirely. |
| G2 | info (refuted) | queued.cpp `ChainMutex` lock/unlock (host50 `On(13)` tested separately in each) | Lock and unlock each re-test `host50::On(13)`. A flip between them would leave the mutex unlocked twice, or locked forever. | None: host50 is latched once at init (kInitOnly), so both tests always agree. | None needed. Optionally cache the result in the guard object. | refuted, 0.9 | Read `ssasr_host50.cpp` `On()`: it reads a latched bitset. |
| G3 | info (refuted) | render_thread.cpp:987 (`PushItem`) | If `PushRing` fails, `PushItem` runs the item inline with `Execute(item)`. The worry was that the item also stays in a slot and runs a second time. | None: `PushRing` returns false before it writes the slot. | None. | refuted, 0.9 | Code read. |
| G4 | info (refuted) | render_thread.cpp:393 (`RunRing` done path) | The done path takes `lock_guard(g_mutex)` only when there are waiters. The worry was a lost wake-up. | None: N20 puts a seq_cst fence before the `g_waiting` read on the push side, and the done path pairs with it. | None. | refuted, 0.8 | Code read of N4/N20 around render_thread.cpp:864. |
| G5 | info (refuted) | video.cpp:1595 (`SetTextureSlotLocked` S4 table) | The question was whether the slot-table write is gated by its cvar. | It is gated: `S4SlotTableOn()` is `[[unlikely]]` and reads `s4ep2_frame_capture`, which is false. | None. | refuted, 0.95 | Code read. |
| G6 | info | gpu_profile.cpp:454 (`FrameDiagNoteEvent`) and :462 (`FrameDiagNextDrawOrdinal`) | `g_diag_events` and `g_diag_draw_ordinal` are plain, unlocked globals. `BeginList` (:526) clears them, and draw.cpp:3255/18201/19769/22092 appends to them. | All of these run on the render thread, and only while `deadpool_frame_diag_at_s > 0`, which defaults to 0.0. No race and no cost on LP3. | None for LP3. If the call sites can also run on the game thread, document that the events are render-thread only. | 0.8 | Grep the callers' thread. All four sit in `*Locked` draw paths. |

No error path was found that leaves a lock held. Every lock in the covered code is a `lock_guard`/RAII except the `ChainMutex` pair (G2).

No queued pointer was found to memory that can change before its command runs:

- Captures are copied into pooled `DrawCapture`s.
- `QueueTwinPair` copies into its own static 12.7 KB image under `g_twin_mutex`, and that path is dormant anyway.
- `StageSubmitArgs` is copied with `memcpy` (video.cpp:882-884).

## Table 2: features on by default that cost or change something on LP3

The defaults were read from `REXCVAR_DEFINE`, `app/katamari_switch_defaults.toml` (compiled in) and `release-v0.1/lp3.toml`. None of the cvars below appear in either toml, so the source defaults apply. The one exception is `banjo_deko3d_ring_cleaner = true` at defaults.toml:162.

| ID | file:line | cvar and default | what it does per draw/frame on LP3 | recommendation |
|---|---|---|---|---|
| F1 | draw.cpp:15697 (cvar). Hook installed at queued.cpp:1363-1365 and run in render_thread.cpp:640-649 (`BeforePush`) | `banjo_renut_tile_twin_merge` = true. The hook is installed because `TileTwinMergeOn() && DeltasOn() && !StagingOn()` is true on LP3. | Since `g_before_push2` is set, every ring push on the game thread pays a `t_render_thread` TLS read (a call on the Switch), an indirect call to `FlushHeldTwin`, and an atomic load of `g_twin_holding`. Every `QueueDraw` also calls `TakeTwinCapture` (queued.cpp:2771). That is about 1550 draws per second plus the clears, resolves and plain items, all for a feature LP3 never uses: there are 0 twin lines in t63, and banco-tecnicas `lp3/repos-research.md` row 14 says "probably 0". It does not change what is drawn. | Set it **false for LP3** in `katamari_switch_defaults.toml`. This also removes the latent race G1. Expect a small gain on the game thread, under 0.1 ms per frame (estimated, not measured). Confirm with t63-style render/game-thread ms. |
| F2 | video.cpp:893 (cvar) and 900-911 (`PublishAll`). Called at video.cpp:1141 and 1205, once per submit (1-2 per frame plus early submits). | `deadpool_publish_all_direct` = true, with `banjo_deko3d_ring_cleaner` = true | Upload ranges that were never handed to the cleaner are now cleaned (cache flush) by `UploadRing::Publish` **on the render thread**, after it waits for the cleaner. Before, they went into the cleaner's queue. The same ranges are cleaned either way, so nothing drawn changes. The render-thread time per submit does change. It was ported "exact" from deadpool-nx (checkpoint 8c90b5ca) and has **no LP3 measurement**: it is not in the t-series A/Bs, and the ESTADO A/B list does not cover it. | **A/B on the console**: set `deadpool_publish_all_direct=false` and compare render ms and fps in the t53/t63 scene. LP3's render thread (8.2-11 ms) is not the bottleneck while the GPU is at 29 ms, so the result may be neutral, but it is a free check. |
| F3 | queued.cpp:99 (cvars) and 2410-2416 (`Note` at every capture). Logic in delta_layout_guard.h. | `renut_delta_layout_guard` = 256, `_looks` = 1024 | Once every 256 deltas it does an 8 KB compare plus an 8 KB copy. It retires after 1024 clean looks; in t63 that took about 60 s, with every change marked. It never changes what is drawn. `ForgetSnapshotDeltas` calls `Restart` and re-arms it, so it runs again after each device reset or load. | Keep it. The cost is about 0 after the first minute, and it guards a correctness property. If you want zero cost, set it to 0 for LP3, since t63 proved LP3's layout is correct. Low priority. |
| F4 | render_thread.cpp:145 (`MakeWork`, `make_unique<std::function>`). Callers: queued.cpp:2914 (`QueueClear`) and 2956 (`QueueResolve`) through `render_thread::Queue` | always on (no cvar) | Every clear and every resolve pays one heap malloc and free for the `std::function` box, plus whatever the closure itself allocates, on top of a pool Take/Give. LP3 does a few dozen of these per frame, against about 1550 draws per second that take the H12 plain path with no allocation. This is not the same as O1 (occlusion marks). | Low priority. Move clears and resolves to `QueuePrefetchedPlain` with a fixed POD payload, as the draws already do. Measure first with the profiler counter (`deadpool_switch_profiler_counters` gives resolves per frame). |
| F5 | video.cpp KickLocked / SubmitAndAdvance / StageSubmit (3 sites) | always on | `detail::NoteSubmitted` CAS, plus `NoteWorkloadSubmit`. The second is a branch on `g_workload_on`, which is off (`deadpool_switch_profiler_counters` = false, tuning.cpp:531). One CAS per submit. | Negligible; keep. (D2, the missing `NoteSubmitted` in `KickLocked`, is already in the backend review. The current HEAD does have `NoteSubmitted` in the pending-list branch, video.cpp:1474, so check whether D2 still applies to the other branch only.) |
| F6 | ssasr host50 (off-list "45,320,323") | `ssasr_renut_host50` = true | This includes the #2 mark check every 256 deltas and the `ChainMutex` choice. | **Already measured on LP3** (t54b: off was not better; render 11.19 vs 10.85 ms, fps 27.45 vs 28.18). Keep it. Listed only so it is not re-tested. |
| F7 | gpu_profile.cpp:492-570 (`BeginList`) | `renut_gpu_profile` = 0.0 (defaults.toml:194), `deadpool_frame_diag_at_s` = 0.0 | Each list costs one `REXCVAR_GET(renut_gpu_profile)` (a cvar lookup, not cached in a `static`) at gpu_profile.cpp:500, plus the slot reset. Nothing is recorded and nothing changes. | Negligible (once per list). Optionally cache it in a `static const` like `diag_at_s`. |

Nothing on by default was found that changes **what is drawn** on LP3 without a measurement. F1-F5 cost time only.

## Table 3: dead or dormant code on LP3 (defaults)

| file:line | gate (default) | what is dormant |
|---|---|---|
| render_thread.cpp:673-1159 | `ssasr_submit_worker` false (`StartSubmitWorker` returns early) | The submit worker and its ring. |
| render_thread.cpp (draw runs), queued.cpp staging | `ssasr_draw_runs` false, `ssasr_setter_log` false, so `StagingOn()` is false | Draw runs, staging, setter log. |
| queued.cpp:2147-2363 | `StagingOn()` false | `FinishStagedWithLog`, `FinishStagedCapture`. |
| queued.cpp:1289-1337, draw.cpp:15747 (`TileTwinPrepareLocked`, called at draw.cpp:17676 only when `g_tile_twin.active`) | no twin is ever held on LP3 (only `QueueTwinPair` sets `active`, queued.cpp:1327) | The twin pair item and the render-side twin merge, including `TileTwinReport`. The hook itself is *not* dormant (Table 2, F1). |
| draw.cpp:15479 (`TileTwinsDiagOn`), tested in `DrawStateLocked` draw.cpp:16811 | `banjo_renut_diag_tile_twins` false (a static bool, one branch per draw) | The tile-twin diagnostic records. |
| draw.cpp:15898 (used at 18220) | `banjo_renut_diag_rtt_static` false | `NoteRttDrawLocked`, `RttFrameEndLocked`. |
| draw.cpp:16017-16031, 16727 (`S4CaptureFrameBoundaryLocked`, called per frame from banjo_renut_tuning.cpp:2668); `S4CaptureActive()` sites at draw.cpp:16835, 16855, 18005, 19758, 22000, 22146, 22295, 22366, 22376, 22638 | `s4ep2_frame_capture` false, `s4ep2_capture_auto_s` 0, `s4ep2_capture_combo` false | The S4 frame capture: it returns false on the first test, and each active site is one plain-bool branch. |
| video.cpp (S4 slot table), video.cpp:1595 | `S4SlotTableOn()` (same cvar) false | `g_s4_slot_textures` writes in `DrainSlot` and `SetTextureSlotLocked`. |
| video.cpp init (host shaders) | `asura_*`, `s4ep2_*` 32float, `dmc_*` float-only, `ilomilo_*` noclip GS, all false | The conditional host shaders, which are never created. `asura_renut_null_texel_opaque` and `asura_renut_set_texture_null_clears_fetch` are also false. |
| queued.cpp rebase `TakeBig` | N23 off | The big-buffer rebase path. |
| queued.cpp:2549-2557, 2580-2646 | report cadence / diag cvars | `TwinQueueCensus` (reports 0 on LP3); the snapshot report (it runs every 10 s, and its cost is already in O3). |
| queued.cpp:2651-2683 | marked deltas on, so it returns early | `PrefetchDeltaLines`. |
| gpu_profile.cpp:440-460, 509-545, 585-599, 673-695 (frame-diag writer `WriteDiagCaptureFile`, log dir at :186) | `deadpool_frame_diag_at_s` 0.0 (the in-game "capture frame" request also needs `Armed`, which only `RequestFrameDiagCapture` sets) | The frame diag capture and its file writer. |
| gpu_profile.cpp:466-479 (`CountDraw`), 481-490 (`Mark`), 602-671 (`Collect` regular path) | `renut_gpu_profile` 0.0, so `slot.regular_profile`, `slot.active` and `slot.diag_capture` are all false | The per-draw counting and timestamp marks: two bool tests per draw. |
| video.cpp:1430-1565 `KickLocked(force_through)` early paths | early submit (O2 in the backend review) | Return codes `kEarly*` are reachable only with `force_through != 0`. The t42 fix (an explicit return at the end) is correct. |
| video.cpp:1369 `FlushVariantLog()` in `BeginShutdown` | `banjo_deko3d_variant_log` (off) | Shutdown-only. |

## Not covered

- render_thread.cpp after line 1300, and the submit-worker internals beyond "is it started": dormant, so they were skimmed, not reviewed line by line.
- draw.cpp outside about 15470-16830, except the specific call sites listed above. `DrawStateLocked` (16811 onward) was read only for the gates, not for its state logic.
- gpu_profile.cpp `WriteDiagCaptureFile` body (about :186-420): it is dormant by default and was not read in full.
- `RingCleaner` and `UploadRing::Publish` internals: F2's actual cost per submit was not quantified from code. Only the console A/B can settle it.
- I did not check whether D2 (backend review) is partly fixed at HEAD: video.cpp:1474 now calls `NoteSubmitted` on the pending-list branch. Whoever owns D2 should re-check it.
- No build and no console run (read-only brief). Every per-frame cost estimate in Table 2 is from code, not measured.
