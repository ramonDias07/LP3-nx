# t42: occlusion counts ready earlier (early submit after the query batch)

Opus, 2026-11-28, read-only study. Coder: Sonnet. No new .cpp. Counts stay exact: nothing is guessed. This only
changes **when** the GPU receives commands it would get anyway, in the same order.

Paths below are relative to the repo root `lp3-nx\app\src\renut_engine\gpu\`.

## 1. What happens today (from the code and logs-teste40fiel\logs\lp3_001.log)

**Where a count comes from.** `render/occlusion.cpp`: `Issue` (game thread, after the game's own D3DQuery_Issue,
`d3d/hooks/state.cpp:675`) queues `BeginMarkLocked` / `EndMarkLocked` to the render thread. Each mark records
`record::ReportCounter(s.command_list, pool, 2*pair(+1), SamplesPassed)` into the **open** command list (a proxy that
the command stage plays into deko3d). The count is ready when the GPU *executes* the END report
(`ReportCountLocked`: `slot.words[4*pair+3] != 0`). `Answer` (game thread, from the GetData hook
`state.cpp:396`, before the game's GetData) polls this with `sleep_for(100 us)`. It does **not** kick or flush.
The game's own GetData FLUSH kick only runs after our wait.

**When the list holding the END reaches the GPU** (`backend/video.cpp`):
- At a game kick (`KickOff_hook` -> `checks::QueueKickFlush` -> fills + `Video::KickLocked`). The builtin config has
  `banjo_deko3d_eager_kicks = true` (`app/katamari_switch_defaults.toml:172`) and `kick_submit = true` (:161). So the
  open list ends at a kick **only if it holds >= 100 draws** (`kEagerKickDraws`) and there are fewer than
  `kKickLists = 6` lists in the frame. It is then submitted at that same kick.
- Otherwise it goes at the present (`SubmitAndAdvance`, with stage submit on).
- In fights: about 3.8 game kicks a frame (974 kicks in 259 frames, 20:42:04) but only about 1.1 submits at a kick a
  frame (280-374 per 10 s). Kicks bunch up around resolves and the present. So most of a frame, including its
  occlusion batch, which UE3 issues early (after the prepass), goes to the GPU **only at the present**.

**The critical path while the game waits.** UE3 asks for frame N-1's queries at the start of frame N (InitViews),
in `sub_82C0F760`, with an unbounded bWait loop. By then frame N-1 has been presented, and the END was recorded by
the render thread in **nearly 100 %** of waits ("END marked ... when the wait began" 111-333 of 111-333). So the
render thread is not what is late. The game waits for the GPU to reach N-1's occlusion point, and the GPU only got
N-1 at its present. About one wait a frame (the first query not ready; the rest are then ready). 68 % of waits take
16-33 ms.

**Is it GPU-bound or a submit bubble?** Each 10 s window paired with its frame pacing (frame = game frame mean,
GPU = GPU mean, wait = time in Answer):

| window | fps | frame ms | GPU ms | frame-GPU | wait ms / waits |
|---|---|---|---|---|---|
| 20:42:04 | 25.8 | 38.7 | 28.0 | **10.7** | 3556 / 184 |
| 20:42:14 | 26.1 | 38.3 | 37.3 | 1.0 | 4869 / 333 |
| 20:42:24 | 28.5 | 35.1 | 29.5 | **5.6** | 1744 / 111 |
| 20:43:38 | 22.1 | 45.2 | 42.0 | 3.3 | 1994 / 198 |
| 20:43:48 | 26.5 | 37.8 | 30.8 | **7.0** | 1604 / 134 |
| 20:43:58 | 26.9 | 37.2 | 31.9 | **5.3** | 2156 / 213 |
| 20:44:18 | 24.0 | 41.7 | 41.0 | 0.7 | 4555 / 245 |
| 20:45:08 | 29.0 | 34.4 | 30.9 | 3.6 | 2563 / 237 |
| 20:45:18 | 28.8 | 34.8 | 32.6 | 2.2 | 3454 / 224 |

- Where frame ≈ GPU (20:42:14, 20:44:18) the GPU is saturated. The wait only *absorbs* slack, and an earlier submit
  cannot help: the GPU still has to finish N-1 first.
- Where frame - GPU is 3-11 ms, the GPU idles for that long each frame. The likely bubble is this: the game waits
  for N-1's count, then issues N; N reaches the GPU only at present(N) (few eager pieces). So the GPU runs dry
  between the end of N-1 and present(N), and N's occlusion point (hence the next wait) is pushed back by the same
  amount. That gap is exactly what an early submit of N's prefix removes.

**Precedent.** `docs/diag/levers-from-other-ports.md:58` has one line: "singularity-nx SDK 0002: occlusion results
read early: render thread 15%->2% waiting". Its source is **not** in `usogeral\referencias` (rexglue-sdk-nx-deko has
no occlusion code in `src/x360/deko`), nor in `\\RAMON-NOTE\Compartilhada\PORTS` (nfsmw-nx only fakes 1000). The
mechanism is therefore not verified. The design below is our own, built on the existing kick path.

## 2. Options

- **(a) Submit right after the query batch. CHOSEN.** The first D3D draw, clear or resolve the game queues outside an
  open query, after at least one END, asks the render thread for a forced kick. That forced kick does the fills,
  ends the open list (any draw count) and submits it at once. The GPU then gets frame N's prefix (prepass plus every
  query) while the game and render thread still make the rest. It is safe like a ring-full kick: this happens at the
  start of a D3D call, before that call's capture, and the fills are the same ones a game kick runs. Up to 3 per
  frame.
- **(a') Submit when a wait starts and the END's list is not yet submitted.** Today this almost certainly never
  happens, because the frame was presented. It is included because it is cheap and exact, and its counter proves
  the "already submitted" claim. If it fires, it saves the remaining time until the present.
- **(b) toml only. Nothing to gain.** eager_kicks and kick_submit are already on (builtin), and progressive submit is
  ignored while eager is on. Lowering the eager threshold would need code, and it would split lists everywhere,
  which costs more (banjo measured kick_submit at +1.65 % GPU a draw). `banjo_deko3d_latency_trim = true` is in the
  user's lp3.toml. It holds the render thread after a present until the GPU has done all but the frame's last part.
  It held 4-5 of 261 frames for 18-37 ms in fights, which can delay N+1's prefix. It is optional bench step 13b, not
  part of this change.
- **(c) Issue queries earlier in the frame. Rejected.** The order is UE3's (guest code, BeginOcclusionTests after the
  prepass). Moving it would change the game's renderer, not be faithful, and need guest patches.

## 3. Recipe (Sonnet)

### 3.1 `backend/video.h`
- `static constexpr uint32_t kKickLists = 6;` -> **10**, so early submits do not use up the eager pieces. The
  `kick_lists` and `kick_fences` arrays are sized by it and their lists and fences are created lazily, so nothing
  else changes.
- `VideoState`: add `uint64_t pending_generation = 0;` next to `pending_ticket`. This is the generation of
  `pending_list`.
- `class Video`: change `static void KickLocked();` to
  `static int KickLocked(uint64_t force_through = 0);`. Its result is one of
  `enum EarlySubmitResult { kKickNormal = 0, kEarlySubmitted, kEarlyEmpty, kEarlyNoList, kEarlyOff, kEarlyCovered, kEarlyResultCount };`
  (declare the enum in `video.h`, in `namespace renut::gpu`).
- Add `static uint64_t SubmittedGeneration();`. It reads an atomic and can be called from any thread.

### 3.2 `backend/video.cpp`
- At file scope in `detail`: `std::atomic<uint64_t> g_submitted_generation{0};` and a helper
  `NoteSubmitted(uint64_t gen)` that stores `max(old, gen)` (relaxed). `Video::SubmittedGeneration()` returns it.
- Wherever a list is handed to the GPU, mark its generation:
  - `SubmitAndWaitLocked` (after `executeCommandLists`, ~1053): `NoteSubmitted(s.list_generation)`. Do this before
    the `++s.list_generation` further down.
  - `SubmitAndAdvance`, stage path (~1091, after `StageCall`): `NoteSubmitted(s.list_generation)`. The stage submits
    in stream order, so the hand-off counts.
  - `SubmitAndAdvance`, direct path (~1115): `NoteSubmitted(s.list_generation)`.
  - `KickLocked`, pending submit (~1369): `NoteSubmitted(s.pending_generation)`.
  - `KickLocked`, immediate (eager/trim) submit (~1429): `NoteSubmitted(s.pending_generation)`.
- `KickLocked(uint64_t force_through)`:
  - Top: `if (!s.list_open || !IsDeko3D()) return force_through ? kEarlyOff : kKickNormal;`
  - After the pending block (~1380): if `force_through && Video::SubmittedGeneration() >= force_through` (for the
    wait trigger, where force_through is the END's list generation and may be covered now), set
    `force_through = 0` and remember `covered = true`. Then continue as a normal kick.
  - `force = force_through != 0 && s.list_generation <= force_through` (UINT64_MAX means "the open list"). If the
    open list is newer than the target, `force = false`, which also means covered.
  - Replace the early `return` condition with:
    ```cpp
    if (force) {
      if (!banjo::renut_gpu::KickSubmitOn() || banjo::renut_gpu::g_ab_off_plain == 179) return kEarlyOff;
      if (s.list_draws == 0) return kEarlyEmpty;
      if (s.kick_lists_used[cur] >= VideoState::kKickLists) return kEarlyNoList;
    } else if (<the existing condition>) {
      return covered ? kEarlyCovered : kKickNormal;
    }
    ```
  - Where the list ends: `s.pending_generation = s.list_generation;` right before `++s.list_generation;` (~1407).
  - The immediate-submit condition (~1415): `if ((((trim && !sent) || eager) || force) && s.pending_list)`.
  - After that submit: `return force ? kEarlySubmitted : kKickNormal;`. At the very end:
    `return covered ? kEarlyCovered : kKickNormal;`.
- The existing caller `banjo_renut_checks.cpp:15` keeps calling `KickLocked()` and ignores the result.

### 3.3 `render/occlusion.h`
```cpp
// lp3-nx (2026-11-28, t42-early-occlusion.md): a game thread, at the start of a queued draw / clear / resolve
// (backend/queued.cpp, after FlushDeferredVertices): the first one outside a query after an END asks the render
// thread to send the list holding the batch to the GPU now (lp3_renut_occlusion_early_submit).
extern std::atomic<bool> g_end_armed;
void EarlySubmitAfterBatch();
inline void NoteQueueOutsideQuery() {
  if (g_end_armed.load(std::memory_order_relaxed) && !g_counting.load(std::memory_order_relaxed)) [[unlikely]]
    EarlySubmitAfterBatch();
}
```

### 3.4 `render/occlusion.cpp`
- **cvar** (next to box_fuzzy, same live pattern as `lp3_renut_occlusion_guest_box`, lines 96-105):
  `REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_early_submit, true, "Banjo/Renut", "lp3_renut_occlusion_real (deko3d): after the game's occlusion query batch (the first draw, clear or resolve outside a query after an END) the command list holding it goes to the GPU at once, as at a game kick (its fills first), at most 3 times a frame; and a GetData that starts waiting for a count whose list is not yet submitted sends it. The GPU then reaches the queries before the present, so the next frame's GetData waits less. Same commands, same order, exact counts. Live");`
  Add the mirror `std::atomic<bool> g_live_early_submit{true};` with a `RegisterChangeCallback` (`v == "true"`).
- **Globals** (in the namespace, outside the anonymous one for `g_end_armed`):
  `std::atomic<bool> g_end_armed{false};`. In the anonymous namespace:
  `constexpr u32 kEarlyPerFrame = 3; std::atomic<uint64_t> g_early_frame{0}; std::atomic<u32> g_early_in_frame{0};`
  The counters are `g_early_req[2]` (0 by batch end, 1 by a wait), `g_early_capped`,
  `g_early_result[kEarlyResultCount]`, `g_wait_unsub` (waits whose END was marked but its list not yet submitted
  when the wait began), `g_wait_by_mode_us[2]` and `g_waits_by_mode[2]` (index = the cvar's value at the wait).
- **Record**: add `uint64_t list_gen = 0;` (the generation of the list that holds the END).
- **`EndMarkLocked`**: in the `r.issue == issue` path, after `r.marked = true;` (~1096), add
  `r.list_gen = State().list_generation;`. Here `same` is true and the list is open (`EnsureCommandListLocked`).
  In the pend path, nothing is needed (pend issues are not waited on).
- **`Issue`**: in the END branch, when `mark` is true and the mark is queued (after
  `render_thread::Queue(... EndMarkLocked ...)`, ~1285), add
  `if (g_live_early_submit.load(relaxed)) g_end_armed.store(true, relaxed);`.
- **`RequestEarlySubmit(uint64_t through, u32 source)`** (anonymous namespace, game thread, never under `g_mutex`:
  a stopped render thread runs the lambda inline, and `EndMarkLocked` takes `g_mutex`):
  ```cpp
  g_early_req[source].fetch_add(1, relaxed);
  render_thread::Queue([through] {
    FlushVertexFillsLocked();   // render/draw.h, as checks::QueueKickFlush
    FlushTextureFillsLocked();  // render/textures.h
    const int r = Video::KickLocked(through);
    if (r > 0 && r < kEarlyResultCount) g_early_result[r].fetch_add(1, relaxed);
  });
  ```
- **`EarlySubmitAfterBatch()`**:
  ```cpp
  g_end_armed.store(false, relaxed);
  if (!g_live_early_submit.load(relaxed) || !RealOn() || g_dead.load(relaxed)) return;
  const uint64_t f = g_frames.load(relaxed);
  if (g_early_frame.exchange(f, relaxed) != f) g_early_in_frame.store(0, relaxed);
  if (g_early_in_frame.fetch_add(1, relaxed) >= kEarlyPerFrame) { g_early_capped.fetch_add(1, relaxed); return; }
  RequestEarlySubmit(UINT64_MAX, 0);
  ```
- **`Answer`**, wait-start block (`if (!waiting) { ... waiting = true; marked_at_start = r.marked; ...`, ~1551):
  record `const bool unsub = r.marked && r.list_gen > Video::SubmittedGeneration();` and
  `if (unsub) g_wait_unsub.fetch_add(1, relaxed);`. If the cvar is on, set a local `uint64_t submit_through =
  unsub ? r.list_gen : 0;`. Remember `early_mode = g_live_early_submit.load()` for the by-mode sums. At the loop's
  `lock.unlock();` (~1608), before `sleep_for`:
  `if (submit_through) { RequestEarlySubmit(submit_through, 1); submit_through = 0; }` (once per wait, outside
  `g_mutex`).
  In the `if (waiting)` statistics block (~1617), add `us` to `g_wait_by_mode_us[early_mode]` and increment
  `g_waits_by_mode[early_mode]`.
- **`LogCensus`**: one new line after the "10 s waits" line (exchange every counter even when the line is skipped):
  ```
  [LP3 occlusion] 10 s early submit (lp3_renut_occlusion_early_submit {on/off}): asked after a batch {req0} (capped
  {capped}), by a wait {req1}; lists sent early {submitted}, already sent {covered}, list empty {empty}, no kick list
  left {nolist}, off/closed {off}; waits whose END list was not yet submitted {unsub}; waits with early submit on
  {n1} in {ms1} ms ({avg1} ms each), off {n0} in {ms0} ms ({avg0} ms each)
  ```

### 3.5 `backend/queued.cpp`
Add `occlusion::NoteQueueOutsideQuery();` **right after** the `FlushDeferredVertices(device_va);` line of:
`QueueDraw` (1132), `QueueDeferredDraw` (1159), `QueueClear` (1258) and `QueueResolve` (1286). It must come after
that flush, so a deferred Begin*Vertices draw of the batch is queued first, and before `RunReadyCallbacks` and the
capture. Do **not** put it in `QueueCapture` (it also runs from inside `FlushDeferredVertices`). `occlusion.h` is
already included there (`occlusion::NoteQueuedDraw`).

### 3.6 Bench (`tools/lp3_bench.toml`)
```toml
[[test]]
id = 13
name = "OCCLUSION EARLY SUBMIT 0 / 1"
help = "IN A FIGHT OR FACING THE ROBOT. JUST PLAY; WATCH FOR BROKEN OR FLICKERING GEOMETRY."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_occlusion_early_submit = false }, { lp3_renut_occlusion_early_submit = true }]
```
Optional 13b (toml-only lever, no code): `steps = [{ banjo_deko3d_latency_trim = true }, { banjo_deko3d_latency_trim
= false }]`. Check first that it is not init-only (`REXCVAR_GET` per call at `banjo_renut_tuning.cpp:1876`, no
`kInitOnly` seen at :494).

### 3.7 toml
None needed. The default is on. The SD lp3.toml stays as it is (stale=false, wait_us 1000000, budget 1000, min 0,
fuzzy 0). Do not add commented lines.

## 4. Expected gain, cost, risks

- **Gain:** only where the GPU idles. The upper bound is frame - GPU: 0-1 ms in GPU-bound windows (20:42:14,
  20:44:18: no gain) and 3-11 ms in the others (20:42:04: 25.8 fps, ideally up to ~29-30; 20:43:48 26.5 -> ~28-29).
  A realistic expectation is **+0 to +2 fps in fights**, more where frame - GPU is large. The time in Answer will
  shrink by about the bubble it removes. In GPU-bound windows it stays: the wait is then the GPU itself, and nothing
  but less GPU work helps there.
- **Proof in the log:** "lists sent early" about 1-3 a frame; "waits with early submit on" average below "off"; the
  frame pacing line's frame - GPU gap closes; GPU ms must not rise by more than about 0.3. If the gap does not
  close, the bubble is the game's CPU, not the submit, and the line says so.
- **Render thread cost:** each early submit is one stage drain (about 0.33 ms: 189.6 ms in 570 drains) plus the fills
  and `executeCommandLists`. That is ≤3 a frame, so ≤~1 ms on a render thread that is 8-13 ms busy (it is not the
  limit).
- **GPU cost:** a list boundary is not free (banjo measured kick_submit at +1.65 % GPU a draw). 1-3 more boundaries a
  frame is small, but the bench must show it.
- **Exactness:** the counter is cumulative across lists and is never reset by a submit. The BEGIN and END reports
  stay in one frame slot. The batch trigger never fires inside a query (`g_counting`). Counts are unchanged.
- **Data risk:** the fills run at that draw call and read guest vertex and texture memory earlier than at the game's
  next kick. On the console a ring-full kick can happen at any D3D call, so a game cannot rely on writing a buffer
  after a draw call returns. The risk is low, but watch for broken or flickering geometry and the "stale caught
  (banjo_renut_exact_streams)" count.
- **Side effects:** each early submit counts as one more "kick" in the 10 s line (`CountKick` in
  `FlushVertexFillsLocked`) and makes one more exact-streams interval, so a few more checks.
- **Kick lists:** 10 a slot. If "no kick list left" is above 0, the frame already had 10 pieces, which is harmless
  (it falls back to the present).

## 5. Console test (2-3 steps)
1. Fight with several enemies for 30 s, then run bench 13 standing in the fight area.
2. Stand facing the robot's lights for 20 s (look for flicker or broken geometry; take a screenshot if seen).
3. Bring back the logs: compare the early submit line, the waits by mode, and frame - GPU per window against
   logs-teste40fiel.
