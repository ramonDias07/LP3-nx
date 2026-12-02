# Code review: draw-log bursts (commit 70c3dde7), for test 20

Read-only review of `git show HEAD -- app/src`: `lp3_renut_diag_drawlog_on_capture` / `lp3_renut_diag_drawlog_on_stale`
(app/src/lp3_diag.h, app/src/renut_engine/gpu/render/draw.cpp). Nothing was built or run. Line numbers are those of
HEAD.

## Findings, most severe first

### 1. Link error in the BANJO_RENUT_RENDERER=OFF build (the emulated-GPU PC bench) — fix first

`lp3_diag.h:60-62` declares and `lp3_diag.h:175` calls `renut::gpu::Lp3RequestDrawLogBurst()` unconditionally.
lp3_diag.h is included by renut_app.h -> main.cpp in every build. The definition is in render/draw.cpp, which is only
compiled when `BANJO_RENUT_RENDERER` is ON (`app/cmake/banjo_renut_gpu.cmake`). With OFF, `app/CMakeLists.txt:326`
adds only `renut_off_stubs.cpp`, which has no such function. `tools/build_pc.bat` defaults to `RENUT=OFF`, and
`app/out/pc/CMakeCache.txt` has `BANJO_RENUT_RENDERER:BOOL=OFF`. That tree will fail at link time with an
undefined reference. The Switch tree (`out/switch`) and `out/pc-renut` are ON and are not affected.

Minimal fix, whichever is preferred:
- add `namespace renut::gpu { void Lp3RequestDrawLogBurst() {} }` to `app/src/renut_engine/renut_off_stubs.cpp`
  (this needs no CMake change); or
- wrap the call in `#if BANJO_RENUT_RENDERER ... #endif`, as renut_app.h already does for `GrabFrame`.

### 2. The burst does not cover the frames around the BMP or the press — fix first (cheap, it is the point of the feature)

The request is made inside `Capture()` (lp3_diag.h:175). That runs on the diagnostics worker thread (`c.worker`,
lp3_diag.h:298-312), which polls `capture_pending` every 100 ms. The burst then starts at the frame after the first
`DrawLogFrameLocked` call. The BMP (`c.grab_frame`, lp3_diag.h:216) is taken only after `log_recente.txt`, `io.txt`
and `estado.txt` are written, plus the optional stall dump. In the earlier test logs, the time from the
`[LP3 captura] request` line to the `host thread dump` line (the one just before the grab) was 0.7 s (t10),
2.1 s (t13b), 4.1 s (t14b) and 3.8-3.9 s (t17).

A logged frame takes about 42 ms (median; see 6 below), so a 30-frame burst lasts about 1.3 s and an 8-frame one
about 0.35 s. The picture saved for the capture is therefore almost never one of the logged frames, and the press
itself is 100-200 ms before the burst.

Minimal fix:
- in `OnChord` case 2, in the accepted branch (the `else` at lp3_diag.h:280), call `renut::gpu::Lp3RequestDrawLogBurst()`.
  This runs on the UI thread; the request is an atomic store, so it is safe there. The burst then starts at most one
  frame after the press. Keep the call in `Capture()` only for the `lp3_diag_after_s` path, or call it twice: a second
  request during a burst is handled by fix 3.
- optionally take the BMP before the text files, and add the frame number to the grab's log line so the BMP and
  `[drawlog] frame N` can be matched.

### 3. A second trigger during an active burst cuts the current frame short — fix (two lines)

`DrawLogFrameLocked` (draw.cpp:10288-10290) and the stale trigger (draw.cpp:16621-16623) both overwrite
`g_lp3_burst_from` with `frame + 1`. This happens with the first stale burst (its `!g_lp3_stale_bursts` test does not
look at an active burst), or with a capture during a stale burst. If the current frame `frame` is inside the old range,
the draws after the trigger in that frame stop being logged, which leaves a partial frame in the log. The 900-frame
spacing also uses `g_lp3_burst_from`, so a capture burst pushes the next stale burst back. That is harmless, but the
key's description does not say so.

Minimal fix, used at both sites:

```cpp
if (frame < g_lp3_burst_to && frame >= g_lp3_burst_from)  // a burst is on: extend it, keep its start
  g_lp3_burst_to = std::max(g_lp3_burst_to, frame + 1 + n);
else { g_lp3_burst_from = frame + 1; g_lp3_burst_to = frame + 1 + n; }
```

For the stale spacing, keep its own `g_lp3_stale_last` instead of reading `g_lp3_burst_from`.

### 4. Log volume vs. the log writer and the file rotation — config, not code

Measured on test 17's draw log (`logs-teste17-2026-11-26/logs`, 66 logged frames, every 30th frame, city / lava,
`[drawlog]` lines including the `tex slot` lines):

| per logged frame | median | p90 | max |
|---|---|---|---|
| lines | ~3,230 (mean) | | 4,390 |
| bytes | 653 KB | 811 KB | 830 KB |
| wall time, first line to last | 42 ms | 50 ms | 61 ms |

A burst therefore writes about 0.65-0.8 MB per frame at about 15 MB/s, and the game runs at about 20 fps while it lasts.

| burst | MB per burst | 15 captures + 4 stale bursts |
|---|---|---|
| 30 frames | 20-24 MB in ~1.3 s | ~380-460 MB |
| 10 frames | 6.5-8 MB in ~0.45 s | ~125-150 MB |
| 8 frames | 5.2-6.5 MB in ~0.35 s | ~100-125 MB |

- Writer (sdk/src/core/logging.cpp:150-360, `WriterFileSink`): the render thread only formats the line and appends it
  to a buffer under a mutex. It never waits for the SD, so the render thread does not stall on I/O. If the SD falls
  behind, lines past `log_file_writer_buffer_kb` (default 4096) are dropped, which leaves frames with holes, and a
  `[log] N lines dropped` line marks it. At 15 MB/s in and, say, 8-10 MB/s to the SD, the backlog grows about
  5-7 MB/s. A 30-frame burst therefore overflows 4 MB after about 0.6-0.8 s, so its second half is likely to have
  holes. An 8-10 frame burst stays under about 3 MB. The capture's own SD writes (log_recente about 400 KB, the
  2.7 MB BMP) run at the same time and make this worse. Raising the buffer costs up to twice its size in RAM
  (`pending_` plus `batch_`), which matters given the heap pressure.
- Rotation: the defaults (`log_max_file_size_mb = 5`, `log_max_files = 20`) keep about 105 MB per session. With
  30-frame bursts, or even 10-frame bursts with 15 captures, the oldest files rotate out, and with them the session
  head (`[LP3 session]`, `[LP3 build]`) and the first bursts. Each 5 MB rotation also renames up to 20 files on the SD
  while the writer holds its I/O lock, which adds to the backlog. Suggest `log_max_file_size_mb = 20` for burst tests:
  rotation every ~3 bursts, cap ~420 MB, nothing lost in a 15-capture session.
- Per line on the render thread: each line is formatted twice, once by the file sink and once by the lp3_diag
  `RingSink`. The RingSink also allocates a std::string and does a deque push/pop for each line, about 3,000 times a
  frame. This is part of the 42 ms. There is no console or stderr sink on the Switch (t17's `rex_stderr.log` is
  502 bytes).
- Test 19 also had 37k-97k dropped draws per 10 s. In a burst frame each of them adds a `[drawlog] dropped draw` line
  (about +300 a frame).

### 5. Logged frames take the full draw path (an observation, keep it in mind)

With only the burst keys on, the burst frames leave `FastDrawLocked` (draw.cpp:11447) and run at about 20 fps.
If the trails come from the fast path, or depend on timing, they may not appear in the logged frames. Compare the
picture during the burst with what the user saw. Do not set `banjo_renut_diag_draw_log_s` for this test, as the
H3 doc's older instructions did: it turns the fast path off for the whole session (`c.draw_log`).

### 6. Thread safety: OK

- `g_lp3_burst_requested` is a `std::atomic<bool>`. It is written by `Lp3RequestDrawLogBurst` on the
  diagnostics worker thread (or on the UI thread with fix 2) and consumed with `exchange` in `DrawLogFrameLocked`.
  The `static const bool on` is a thread-safe local static. A double request collapses into one burst.
- `g_lp3_burst_from`, `g_lp3_burst_to` and `g_lp3_stale_bursts` are plain globals. They are read and written only in
  `DrawLogFrameLocked` and `SyncColorViewLocked`. All `DrawLogFrameLocked` callers were checked:
  - `DrawFetchFiltersLocked` (draw.cpp:4751)
  - `DrawLog` (10331)
  - `FastDrawLocked` (11447)
  - `DrawStateLocked` (13403, 13644)
  - `ClearTargetsLocked` (16753)
  - `ResolveTargetsLocked` (17132, 17528)

  `SyncColorViewLocked` is called only from `ResolveTargetsLocked` (17220). These are all reached only from
  render-thread items:
  - `queued.cpp:743` `QueuePrefetched`
  - `queued.cpp:1262` and `:1303` `render_thread::Queue`
  - `command_buffers.cpp` `Replay` via `QueueReplay` -> `render_thread::Queue` (4434, 4440)

  The only inline `Execute` in `render_thread.cpp:604-634` runs at shutdown or from the render thread's own push into
  a full ring. Locked items run under the renderer lock. `g_texture_frame` advances in the Present item under
  `State().mutex` (`d3d/hooks/device.cpp:987/1006`). There is no data race.

### 7. Keys at 0: as before, no measurable cost

- With both keys at 0, `from = to = 0`, so the range is empty and every caller returns exactly what it did before.
- Fast draw: one extra test of a `static const bool` (`cfg.draw_log_burst_only`, always false).
- Full path: `DrawLogFrameLocked` was already called at least once per draw (4751). It now adds one relaxed atomic
  load and two global compares before the existing `at <= 0` return, a few ns per draw.
- `DrawStateLocked`'s static `draw_log` stays false, so `DrawLog` is not called.
- Stale branch: one static int test per not-carried resolve (rare).
- With a key on but no burst active: one `DrawLogFrameLocked` call per fast draw (about 2-3 ns, about 2 µs a frame),
  and `DrawLog` is called per full-path draw but returns at its frame test.

### 8. Together with `banjo_renut_diag_draw_log_s > 0`: works

`c.draw_log` is true, so the fast path is off (as before) and `draw_log_burst_only` is false. In
`DrawLogFrameLocked`, the burst test comes before the timed window, so bursts still log after the window's `done`.
During a burst the window's state is not updated (early return), which can delay its `first_frame` by up to the
burst length. That is harmless.

### 9. Frame completeness: OK, apart from 3

`TextureFrameLocked()` is advanced once per swap, in the Present item on the render thread. The request can be
consumed anywhere in a frame: from a texture fill, a fast draw, a clear or a resolve. It always sets
`from = frame + 1`, so the burst starts at a frame boundary and covers whole frames. `g_drawlog_tex_mask` (4751)
and `DrawLog` (10331) see the same answer within one draw, so the texture lines match their draw. The trigger
frame's own draws (for a stale burst, the frame with the bad resolve) are not logged, by design.

### 10. Stale trigger logic: correct as written

`g_lp3_stale_bursts < 4 && (!g_lp3_stale_bursts || frame >= g_lp3_burst_from + 900)` gives at most four bursts,
each starting at least 900 frames (about 30 s at 30 fps) after the previous burst start of either kind. The first
not-carried resolve of the session fires unconditionally, and per H3 that can happen outside the scene of interest.
The stale branch's `RGPU_WARN` (a flush level) wakes the writer, which is fine.

### 11. Compile-level checks: OK, apart from 1

- `Lp3RequestDrawLogBurst` and `DrawLogFrameLocked` are defined at `renut::gpu` namespace scope, between the anonymous
  namespaces closing at draw.cpp:9978 and opening at 10794. They have external linkage and match the header's
  declaration (same namespace, same signature, no `extern "C"`).
- lp3_diag.h is included once (main.cpp), so its declaration has no ODR issue. The `g_lp3_*` names appear nowhere
  else.
- No `-Werror`. `-Wall` does not include `-Wmissing-declarations`. `<atomic>` is already used in draw.cpp.
- Hygiene (optional): put the three plain globals in an anonymous namespace, and declare `Lp3RequestDrawLogBurst` in
  `render/draw.h`.

## Recommended burst length

For a user who presses L3+R3 about 10-15 times a session:

```toml
lp3_renut_diag_drawlog_on_capture = 8
lp3_renut_diag_drawlog_on_stale = 8
log_max_file_size_mb = 20
```

- 8 frames is about 0.27 s of game at 30 fps and about 0.35 s of wall time logged. It covers several frames of a
  trail burst.
- That is 5-6.5 MB per burst, under the 4 MB writer buffer's overflow point for an SD doing at least ~8 MB/s.
- A session totals about 100-125 MB. That fits only with `log_max_file_size_mb = 20`; with the default 5 MB x 20
  files, the session head rotates out.
- Use 10 at most; 30 is not recommended, for the reasons in 4.
- About 100-150 MB of logs come back from the SD per session; ask the user before copying them.
- Check the log for `[log] ... lines dropped` before trusting a burst frame as complete.

## Verdict

Fix first:
- 1, the OFF-build link error (a one-line stub).
- 2, request on the chord rather than inside the slow `Capture`; otherwise the burst misses the press and the BMP.
- 3, extend an active burst instead of restarting it.

All three are small. The rest is config: burst 8 and `log_max_file_size_mb = 20`.
