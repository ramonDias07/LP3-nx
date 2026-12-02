# Test 20: the multi-second stalls and the cost of the occlusion-query wait

This is a read-only investigation. No code was changed, nothing was built and nothing was committed.

Inputs:
- `trabalho/diagnostico/logs-teste20/`: `t20_all_concat.log` (72.8 MB), `t20_timeline.txt`, `logs/rex/banjo_profiler.log`, `deko3d*.txt|log`, `lp3_diag/`
- toml backup `diagnostico/toml/lp3-20261126-152736.toml`
- build `c64403de46+changes`: `F:/ClaudeAUX/lp3/app-out/switch/renut` (NRO sha256 65694a1b…, the same as the one on the SD)

Method: I put the stall-watchdog dumps in `banjo_profiler.log` through `tools/switch-cpu-profile.py --elf .../renut`, so every
offset now has a function name. I then matched each dump to the 10 s reports by its duration ("frames resumed after N s",
`[hitch] longest N ms`), and matched those to the pacing lines' "slowest frames" split.

Filtering note: about 70 of the 72.8 MB in the log are `[drawlog]` lines. Without them the log has 10,690 lines. 3,877 more
are the per-frame `UI colour target for BBCAB470` info line. Without both it has 6,813 lines.

## 1. Summary

| # | When (10 s window) | Length | Thread that stopped | What it waited on | Root |
|---|---|---|---|---|---|
| 1 | 16:14:48-58 | 5.6 s without a frame. Frames of 3433 ms at 127.6 s and 1820 ms at 129.7 s. Render thread busy 3387 and 1778 ms. | **render thread** | `pthread_mutex_lock` in the DKSH cache's *Contains* callback, called from `createGraphicsPipeline` → `loadVariant` | The cache mutex was held by the uam compile worker inside **`fsync`** on the SD |
| 2 | 16:16:19-29 | 6.4 s. One frame of 6311.7 ms at 211.3 s with no renderer waits (render 8 ms). | **guest main thread** | `XamUserWriteProfileSettings` → `UserProfile::SaveSetting` → `fclose` → `fsFileWrite` → **`sessionmgrAttachClient`** (no free FS session) | The SD's FS sessions were busy with diagnostics and with the cache's fsync |
| 3 | 16:18:29-39 | 4.5 s. A 4384.9 ms frame at 346.6 s (render 4338.7 ms), then 3708.2 ms at 350.4 s (fence waits 3646.7). | **render thread** | Its own `ofstream::flush` of `deko3d_variants.txt` (`banjo_deko3d_variant_log`) in `fsdev_write`. The prebuild worker was on the cache mutex. | Synchronous SD write on the render thread, during SD saturation |
| 4 | 16:21:10-20 | 6.2 s. A 6002.4 ms frame at 510.6 s (fence waits 5957), render thread longest 4185.7 ms. | **render thread** | `memcpy` in `PrepareMemExportLocked` / `CompleteMemExportsLocked` | **2004 memexport draws, 3,700,692 KB of seeds** in that window (normally 3-6 draws and 36-188 KB), at a cutscene transition. Not I/O. |

- **Stalls 1-3 are SD I/O.** Locks are held across SD writes on the render path, and the libnx FS session pool has only **3**
  sessions (`__nx_fs_num_sessions` is the weak default: `.data` at 0x0d9f2b50 holds `03000000`). The diagnostics saturate
  both: L3+R3 captures, each 9-27 s of writing, plus their 8-frame drawlog bursts.
- **Stall 4 is a renderer CPU cost** at a scene or cutscene transition. It needs instrumentation before a fix.
- **The occlusion wait is not what causes the big stalls.** In stall 3's window it was only 989 ms (longest 32.8 ms). It is
  a steady cost:
  - The game's D3D thread waits **205 s in total over 9,007 frames (22.7 ms a frame, 0.84 waits a frame)**.
  - **33 % of that time (67 s) is 1,341 waits that ran the full 50 ms and then got the fallback 1000 anyway.**
  - Test 20 is GPU-bound (GPU 40-84 ms a frame in play). The GPU sits idle only 3-13 ms a frame, so a non-blocking design
    can gain at most about 5-15 % fps there.

## 2. Evidence

### 2.1 The FS session pool is full in every I/O stall

| Dump | Threads inside an FS IPC (svc 0x21) | Threads waiting for a session (`sessionmgrAttachClient`) |
|---|---|---|
| #1 | 3: log writer `WriterFileSink::WriteBatch` (fflush); compile worker `fsdev_fsync` in the DKSH store callback; `PipelineListWriterMain` (fflush) | 3: `lp3::diag::Capture` (ostream::write), guest `NtReadFile` (XThread6E23DF40, `HostPathFile::ReadSync`), +1 |
| #2 | 2: compile worker `fsdev_fsync` (DKSH store); `lp3::diag::Capture` (fsdev_write) | 2: guest **main** (profile save, above); guest `NtReadFile` |
| #3 | 3: log writer WriteBatch; compile worker DKSH store (`fflush`); **render thread** variant-log flush | 3: `lp3::diag::Capture`; guest `NtReadFile`; … |
| #4 | 0 | 0 (render thread in memexport memcpy) |

The named stacks are in `banjo_profiler.log`, put through the profile tool. Dump #1, line 53:
`pthread_mutex_lock ← InstallShaderCache()::{lambda(unsigned long)#1} ← Deko3DDevice::loadVariant ←
createGraphicsPipeline ← renut::gpu::Build ← GetPipelineSlow ← GetPipelineLocked ← FastDrawLocked ← DrawStateLocked ←
QueueCapture lambda` (render thread). Dump #1 also has `fsdev_fsync ← InstallShaderCache()::{lambda(unsigned long, vector
const&)#1} ← Deko3DDevice::finishAsync ← compileWorker`.

### 2.2 The diagnostics capture was being written during stalls 1, 2 and 3

All the `[LP3 captura]` lines:

| Capture | Asked | `host thread dump: not asked` (log_recente + io + estado written) | `done` (BMP written) | Total |
|---|---|---|---|---|
| 175 | 16:14:45.192 | 16:14:49.307 | 16:15:00.806 | **15.6 s** (stall 1 at 16:14:5x) |
| 179 | 16:16:05.974 | 16:16:21.711 (**15.7 s** for 380 KB) | 16:16:26.784 | **20.8 s** (stall 2 at 16:16:1x-2x) |
| 181 | 16:18:21.448 | 16:18:25.752 | 16:18:42.231 | **20.8 s** (stall 3 at 16:18:3x) |
| 184 | 16:20:12.759 | 16:20:16.907 | 16:20:39.895 | 27.1 s (no stall: only 6 uam compiles in that window, so the cache mutex was rarely held) |
| others | | about 4 s | about 5-6 s after that | 9-10 s each |

There were 12 captures in 6 minutes, plus some presses left out because one was still being written: 16:14:38, 16:14:50 and
16:18:54.

A capture writes about 380 KB of text and a 2.7 MB BMP. The BMP goes out **one 3,840-byte row at a time**, which is 720
`fsFileWrite` IPCs (`lp3_diag.h:245-256`). Even at quiet times that took 5-6 s, about 0.5 MB/s.

### 2.3 Drawlog bursts

| Bursts | First line → last line | Lines | Size |
|---|---|---|---|
| 16 | 0.28-1.18 s each | 5k-36k | 1-6.8 MB per 10 s bucket; ~70 MB in all |

- During a burst the 8 frames take 70-150 ms each, against 50-80 ms normally. That is about 0.3-0.6 s of render-thread
  formatting per burst, as estimated in `code-review-t20.md` §4.
- The render thread does not wait for the SD (`WriterFileSink` buffers), but the log writer then holds one of the 3 FS
  sessions for seconds.
- **Bursts without a capture** (the stale triggers at 16:17:09, 16:19:07 and 16:20:25) produced **no frame over 500 ms**
  in their windows.
- On their own the bursts do not stall the game. Together with a capture and the per-compile fsyncs, they help fill the
  session pool.

### 2.4 The locks held across SD I/O (code)

- `app/src/renut_engine/gpu/banjo_renut_deko3d.cpp`:
  - :659-663 `SetDeko3DShaderCacheContains`: takes `c.mutex`.
  - :664-683, lookup: takes `c.mutex` and does `fseek` + `fread` under it.
  - :684-711, store: takes `c.mutex`, then `fwrite` + `fflush` + **`fsync(fileno(c.file))` (:705)**, all under the same
    mutex.
  - So while the compile worker syncs one record to the card, every `createGraphicsPipeline` that asks *Contains* (the
    render thread and the prebuild workers) waits for the SD.
- `app/src/renut_engine/gpu/render/pipeline.cpp:602-619`: with `banjo_deko3d_variant_log = true`, each new variant line is
  written and **`log_file.flush()`ed (:618) on the thread that builds the pipeline**, which is the render thread for
  `FastDrawLocked` misses.
- `app/src/renut_engine/gpu/render/pipeline.cpp:946-978` (`PipelineListWriterMain`): every `kListSync` it does fwrite +
  fflush + fsync on its own thread. It is harmless by itself, but it takes a session.

### 2.5 Stall 4: memexport at a cutscene transition

Context:
- `16:21:11.852 [LP3 io] not found ... 1030_jimmeetbra_PTB.bik` (the cutscene movie is missing)
- `16:21:12.870 [deko3d] blocks: 128 made ... GPU region 848 MB`
- `16:21:18.397 Textures: memory short ... 999 cold host textures released`

The 10 s line at 16:21:20:
`memexport GPU work: 2004 memexport draws (3700692 KB of seeds from guest memory, 0 streams written in place,
banjo_renut_export_in_place), 1728 readback copy groups`.

Dump #4.1 shows the render thread in `memcpy ← PrepareMemExportLocked ← DrawStateLocked ← QueueCapture lambda ←
render_thread::Execute`. Dump #4.2 shows `memcpy ← CompleteMemExportsLocked ← WaitForExportsLocked ← DrawStateLocked`.

That works out to about 1.85 MB of seed and readback per draw. `export_in_place` (draw.cpp:9020) never applied ("0 written
in place").

### 2.6 Occlusion queries (`render/occlusion.cpp`)

Test 20 toml: `lp3_renut_occlusion_real = true`, `wait_us = 50000`, `budget_ms = 1000`. With these values the allowance in
`AllowanceLocked` (:269-279) never runs dry, so every wait can last up to 50 ms.

| Window | Queries | Waited (ms in N answers, longest) | Timeouts (50 ms → fallback) | GPU ms a frame | Frame ms | GPU idle a frame |
|---|---|---|---|---|---|---|
| 16:14:27 | 7718 | 6361 in 222 (53.1) | 102 | 74.9 | 83.5 | 8.6 |
| 16:15:48 | 6187 | 7171 in 210 (51.8) | 105 | 84.3 | 95.3 | 11.1 |
| 16:17:39 | 4707 | 5043 in 172 (41.7) | 0 | 46.6 | 58.1 | 11.4 |
| 16:19:49 | 3512 | 3842 in 271 (50.1) | 2 | 31.8 | 34.9 | 3.1 |
| 16:21:00 | 6188 | 99.7 in 25 (7.9) | 0 | 25.1 | 33.3 | 8.2 (30 fps cap) |
| session | 207,990 real | **204,824 ms in 7,552** | **1,341 (67 s)** | | | |

Readings:
- The wait time tracks the GPU frame time. Timeouts cluster where the GPU frame is above 50 ms (16:14-16:16). The game asks
  for the previous frame's queries, and the GPU is about one frame behind.
- The waits mostly replace the wait at Swap's frames-ahead limit, which is about 0 ms in every window. The cost is bounded
  by the GPU idle gap, 3-13 ms a frame.
- In test 19 (same mechanism, GPU 25-36 ms) the game held 27-30 fps with 5 s of waits per 10 s
  (`logs-teste19`, 05:00:01: 27.2 fps, GPU 36.4 ms).
- **Bug in the census:** "0 of them 0 = occluded" is always 0, because the count is taken on `answer` *after* the clamp to
  `lp3_renut_occlusion_min = 1` (:477, counted at :527). The occluded count should test `host == 0`.

### 2.7 Why test 20 is slower than test 19 overall

It is the GPU content, not the occlusion queries. PS `1501B17EC096503C` costs 17.0-27.5 ms a frame (46-115 draws a
frame, 1.1-1.7 M pixels shaded). For example, 16:15:30: 22.04 ms of 66.5 ms. This shader never appears in test 19's
profile, so it is a new, heavier area. It is the biggest single GPU lever, but it needs its own shader-cost investigation
and is not part of this report.

## 3. Ranked hypotheses

| Rank | Hypothesis | Confidence | For | Against / open |
|---|---|---|---|---|
| H1 | Stalls 1 and 3 come from SD writes inside locks on the render path: the DKSH cache mutex across fsync, and the variant log flush on the render thread. They are made long by SD saturation from the L3+R3 capture, its drawlog burst and per-compile fsyncs, with 3 FS sessions. | **90 %** | Named dumps #1 and #3. 3/3 sessions busy in both. Capture write in progress. Background compiles active (uam 17-30 per 10 s until 16:20). The late capture with few compiles caused no stall. | No per-lock timing yet (instrumentation in §5) |
| H2 | Stall 2: the game's main thread waits for an FS session while it saves profile settings, behind the diagnostics writers and the cache fsync. | **80 %** | Dump #2 (main in `sessionmgrAttachClient` inside `XamUserWriteProfileSettings`). Render idle; renderer waits 0 for that 6.3 s frame. Capture 179's first step took 15.7 s. | Only one dump; how long the profile save takes with an idle SD is unknown |
| H3 | Stall 4: a memexport seed and readback storm (2004 draws, 3.7 GB memcpy) at the cutscene transition. Renderer CPU, not I/O. | **85 %** | Both dumps #4 in memexport memcpy; the 10 s counters | Which shader or stream, and why in-place failed, is unknown |
| H4 | The occlusion waits cost about 5-15 % fps in GPU-bound scenes (the idle gap) plus 67 s of useless 50 ms timeouts per session. They do **not** cause the multi-second stalls. | 75 % | §2.6 | The idle gap may have other causes; needs the A/B in §4.3 |
| H5 | The drawlog bursts alone cause stalls. | **10 %** | | Bursts without a capture produced no frame over 500 ms. Render-thread cost is about 0.3-0.6 s spread over 8 frames. |

## 4. Proposed fixes (none of them changes the picture)

### 4.1 Code, low risk (for test 21)

1. **DKSH cache: no SD I/O under the index lock** (`banjo_renut_deko3d.cpp:659-711`).
   - Split `DkshCache::mutex` into `index_mutex` (index, `end`, counters) and `file_mutex` (every `FILE*` operation).
   - *Contains* (:659-663) takes only `index_mutex`, which is never held during I/O.
   - Lookup (:664-683) finds the offset under `index_mutex`, then does `fseek`/`fread` under `file_mutex`.
   - Store (:684-711): check and claim the offset under `index_mutex`; write and fflush under `file_mutex`; add the key to
     the index; then **`fsync` outside `index_mutex`**. It can be coalesced: set a "dirty" flag and let
     `PipelineListWriterMain`'s `kListSync` tick, or the HOME/exit path (:835), do one fsync. Coalescing keeps the
     banjo-nx 2026-10-20 reason for the fsync (records lost on HOME) at a loss of at most one tick.
   - This removes stall 1 and the prebuild-worker waits in stalls 2 and 3.
2. **Variant log off the render thread** (`render/pipeline.cpp:602-619`).
   - Queue the line (under `log_mutex`) and let a background thread write it, for example the `PipelineListWriterMain`
     loop.
   - Or at least drop the per-line `log_file.flush()` (:618) and flush at exit.
   - Until then, use the toml (§4.2).
3. **Capture: one write per file** (`app/src/lp3_diag.h:178-185`, `:245-257`).
   - Build the BMP in one `std::vector` and `out.write` it once, instead of 720 row writes.
   - Build `log_recente.txt` as one string and write it once.
   - This turns the 5-6 s BMP write into about 2.7 MB in one IPC.
4. **Occlusion census fix** (`render/occlusion.cpp:527`): count `host == 0`, not `answer == 0`, so the "occluded" figure
   is real.
5. Optional, medium risk: a strong `u32 __nx_fs_num_sessions = 6;` in a Switch-only source file (libnx max 16,
   `sf/sessionmgr.h`). It keeps the game's own reads and the profile save from queueing behind diagnostics writers. Test it
   on the console before keeping it.

### 4.2 Toml for test 21 (diagnostics config, not the game)

| Key | Test 20 | Test 21 | Why |
|---|---|---|---|
| `lp3_renut_diag_drawlog_on_capture` | 8 | **0** (or 8 only in a run meant for draw lists) | 3-6 MB per press on top of the capture |
| `lp3_renut_diag_drawlog_on_stale` | 8 | 8 (or 4) | Rare, and caused no stall alone |
| `banjo_deko3d_variant_log` | true | **false** until 4.1.2 is in | Render thread wrote to the SD in stall 3 |
| `banjo_stall_watch_seconds` | 3 | 3 | Keep: the dumps solved this |

User instruction: **press L3+R3 only when needed, at least 30 s apart.** Each capture keeps an FS session busy for 9-27 s.

### 4.3 Occlusion: a design that never blocks and keeps the lens-flare fix

Option A, recommended behind a new key `lp3_renut_occlusion_stale` (default off, A/B in test 21). When a result is not
ready, answer the **last real count of the same query object** instead of waiting. This is one frame late, the same as the
console's buffered queries. Only the first issue of an object waits, briefly (`wait_us` about 4000), or falls back.

- `Record` (occlusion.cpp:84-101): add `prev_answer`, `prev_valid` and `prev_issue_frame`.
- `Issue` BEGIN (:309, `r = Record{}`): carry the `prev_*` fields over the reset.
- `Answer` (:490-496, at `if (!waiting)` :492): if `prev_valid` and the earlier answer is at most 2 frames old,
  answer `prev_answer`, mark it answered (`real` = true, counted as "stale"), and skip the wait.
- On timeout (:497-502): answer `prev_answer` when there is one, and the fallback only when there is not.

Risk: UE3 pools its query objects, so an address can pass to another primitive. A flare could then show another object's
count for one frame. Meshes are never culled by mistake while `lp3_renut_occlusion_min = 1`. The address-stability
counter in §5 measures this risk before Option A becomes the default.

Option B, toml only, as a fallback: `lp3_renut_occlusion_wait_us = 25000`, `budget_ms = 1000`. Timeouts would cost
25 ms instead of 50, but the fallback answer (1000, flares through walls) would come more often. It is not recommended
alone.

The expected gain of A is at most the GPU idle gap (3-13 ms a frame, about 5-15 % fps in the heavy area), plus the 67 s of
timeouts. It does not help a GPU-bound frame beyond that.

## 5. Logging for test 21

1. Occlusion, on the 10 s line: a wait histogram (<1, 1-4, 4-8, 8-16, 16-33, 33-50 ms, timeout). For each wait, whether
   its END mark had been recorded by the render thread when the wait began (`marked`). This separates "render-thread
   queue lag" from "GPU one frame behind". Also the frame distance between the query's frame slot and the GPU-completed
   frame. Address stability: for consecutive real answers of the same query address, the share within 2x of each other
   (this is what Option A needs). The fixed occluded count (`host == 0`).
2. DKSH cache, a 10 s line: store lock held (max and total ms), fsync (max and total ms), *Contains* and lookup lock wait
   (max ms, and count over 10 ms).
3. Render thread: a warning for any single queued item or `Build` over 100 ms, with its kind (pipeline build, memexport,
   upload, variant log).
4. Memexport: a warning when one frame seeds more than 64 MB. Give the stream base, size and draw count, the VS/PS hashes,
   and why the in-place path was refused (draw.cpp:9020-9030, `InPlaceWindow`).
5. Capture: the time of each step (log_recente, io, estado, BMP) on the `done` line.
6. Keep the stall watchdog at 3 s. Run `tools/switch-cpu-profile.py logs/rex/banjo_profiler.log --elf <the NRO's ELF>` on
   every pull (it takes about 3 s).

## 6. Other fps items that do not change the picture

- `banjo_deko3d_variant_log` off, or made async (§4.1.2 and §4.2).
- `lp3_renut_diag_drawlog_on_capture = 0` (§4.2).
- The per-frame `UI colour target for BBCAB470` info line (3,877 lines in about 9 minutes). It is log noise only; its source
  is not in `app/src` (probably the SDK).
- `renut_gpu_profile_counters` / `banjo_renut_diag_gpu_shaders` / `sasrt_gpu_diag_profile_vs`: they add GPU reports and
  timestamps. Their cost is **not measured** here. Run one session segment with `renut_gpu_profile = 0` and compare fps in
  the same area before claiming a gain.
- Not free (it may change visuals): PS `1501B17EC096503C`, 17-27 ms a frame in the new area (§2.7). It needs a separate
  shader-cost study.
