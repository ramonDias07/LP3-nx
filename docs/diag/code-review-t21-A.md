# Code review t21-A (uncommitted diff, 2026-11-26)

Scope: `banjo_renut_deko3d.cpp/.h`, `banjo_renut_tuning.cpp`, `render/pipeline.cpp/.h`, `backend/video.cpp`,
`lp3_diag.h`, `render/occlusion.cpp/.h` (manifest ignored). This was a read-only review. Nothing was built.

## Verdict

I found no blockers. The two-lock DKSH cache has no lock-order cycle: no path holds `index_mutex` and `file_mutex`
together. It cannot lose or duplicate a record: a key is claimed through `storing`, and a record is added to the index
only after its fwrite and fflush succeed under `file_mutex`. `end` and every FILE* operation stay under `file_mutex`.
Every read seeks first, so the update-stream read/write switch rule holds. Each new thread starts once
(`sync_started` exchange, `VariantLog::started` under its mutex). With `lp3_renut_occlusion_stale` off,
`Answer`/`Issue`/`EndMarkLocked`/`CollectLocked` behave as before; the only differences are the new log lines and the
`g_occluded` census fix. I counted the fmt placeholders against the arguments in every new or changed log call, and
they all match. Line endings were not damaged: each file keeps its original ending style (CRLF or LF, nothing mixed).

## Findings (most severe first)

### 1. should-fix: the coalesced fsync still holds the lock that lookups need
`banjo_renut_deko3d.cpp:389-399` (`SyncCacheFile`): `fsync` runs while it holds `file_mutex`. The lookup callback takes
`file_mutex` for its fseek+fread (around line 765).
- Scenario: the 1 s sync thread starts an fsync that takes seconds (the same SD contention as in test 20). A lookup
  arrives during it and waits for the whole fsync, exactly as before.
  - On the render thread this is `plume_deko3d.cpp:2866` (`g_cacheLookup` for an urgent or non-droppable variant, or
    with `asyncCacheReads` off).
  - On the uam worker it is the cached background read at `plume_deko3d.cpp:2194`, which also delays every compile
    queued behind it.
- Contains is now free, but lookups are not. Stated intent (1) is only partly met.
- Fix: call `fsync(fd)` without `file_mutex`. The fd is constant once `LoadCache` returns, and every record was
  already fflushed before `dirty` was set, so the stdio buffer holds no data to protect. Read `fileno(c.file)` once and
  keep the lock only for the counters. Alternatively, give the sync its own mutex. Check the result with the new
  `read_wait_max` figure: the FS service may still serialize reads on the same file behind the flush.

### 2. nit (behaviour change, not keyed): a key being stored is reported absent
`banjo_renut_deko3d.cpp:738-745` and `:791` (the `storing` set).
- Before: Contains or lookup waited on the single mutex until the store finished, then hit.
- Now: from the claim until the record is added to the index, Contains returns false and lookup misses. A render-thread
  request for that variant at `plume_deko3d.cpp:2866` then compiles it again on the render thread (hundreds of ms)
  instead of waiting for one fwrite. The second store is dropped correctly, so the file is not affected.
- This is rare: plume's in-memory variant is usually found first.
- Fix, if the logs show it: in lookup, when the key is in `storing`, wait on a condition variable signalled at publish
  (index lock only).

### 3. nit: long-lived threads read globals that are destroyed at a normal exit
`CacheSyncMain` (`banjo_renut_deko3d.cpp:409`) and `VariantLog::WriterLoop` (`render/pipeline.cpp:370`) are never
joined.
- Scenario: the process ends through `exit()` or a return from main, not through HOME. Static destructors then run
  `g_variant_log.~VariantLog()` (its `std::string` and `unordered_set`) while the writer may be inside
  `WritePending`'s `batch.swap(pending)`: a use-after-free. The same applies to `g_cache` (its `std::mutex` and
  `unordered_map`) if a store marked the cache dirty after `SaveShaderCache`.
- The pipeline-list writer has the same pre-existing pattern, and this only applies with the variant-log key on or a
  late store.
- Fix: allocate these globals with `new` and never free them (`static auto &g = *new VariantLog;`), or have
  `BeginShutdown` set a stop flag that the loops check.

### 4. nit: concurrent `WritePending` calls can reorder batches
`render/pipeline.cpp:349`. `FlushVariantLog` (shutdown) and the writer's tick can run at the same moment. Each swaps
`pending` under `mutex` and only then takes `file_mutex`, so batch 2 can reach the file before batch 1. The lines are
unique and order does not matter here, so this is harmless. To fix it, hold `file_mutex` across the swap.

### 5. nit: `CacheIoReport` wording and accounting
`banjo_renut_deko3d.cpp:972-989`.
- "the index lock (Contains, lookup) waited" also counts the store's claim and publish (both use `LockCacheIndex`).
- "records stored" counts store attempts, including those that wrote nothing under `read_only`.
- The counters are reset one by one, so one line can mix two windows. Diagnostics only.

### 6. nit: a recent count found during a stale wait is not used until the deadline
`render/occlusion.cpp:691-707`. With the key on, `HarvestLocked` runs on every loop iteration. The "recent count, no
wait" test (`stale = 1`) runs only on the first iteration. If the earlier issue's count arrives mid-wait, the loop keeps
waiting until its own result or the deadline, then answers `stale = 2`. The answers are correct; the waits are just
longer than needed. To fix it, repeat the `kStaleFrames` test after each `HarvestLocked` while waiting.

### 7. nit: `NoteBurstLocked` runs on every BEGIN mark, whatever the new key says
`render/occlusion.cpp:309`. With `lp3_renut_occlusion_real` on, each BEGIN mark now calls `DrawLogFrameLocked`. That
function keeps state: it consumes `g_lp3_burst_requested`, and its first call initialises its static start time and
`first_frame`. Both callers pass the same `TextureFrameLocked()` frame, so the burst frames do not change. The cost is
one more call per query. Nothing needs changing; this note records that the call is not gated by the stale key.

### 8. nit: wrong label on the slow-pipeline line after a failed worker build
`render/pipeline.cpp:1615-1634`. `TakePrebuilt` returns null after it has waited for a worker whose build failed. The
render thread then builds the pipeline itself and the line says "built here", although the time includes the wait for
the worker. Only the label is wrong.

### 9. nit: variant-log lines pile up if the writer thread cannot start
`render/pipeline.cpp:341-346`. `started` is set before `StartLongLivedThread`. If thread creation fails, the lines
collect in `pending` until `FlushVariantLog`. Diagnostic key only.

## Checked and found correct
- DKSH lookup erases a bad record only when the index still has the offset it read (`it->second.first == at`).
- Store failure path: `read_only` is set under `file_mutex`, the claim is released, and the partly written record
  stays after `end`, as before.
- `SaveShaderCache` is now called from `BeforeDeviceDestroyed`, under `State().mutex`. It takes only `file_mutex`, and
  no thread that holds `file_mutex` waits for `State().mutex`, so there is no deadlock.
- `dirty` ordering: every record is fflushed before `dirty = true`. Neither the sync thread's `exchange(false)` nor
  `SaveShaderCache`'s `store(false)` can drop a sync for a flushed record.
- Occlusion stale mode:
  - `Pend` only moves forward. An own count clears it in `Answer`, and a newer issue's pending entry replaces it in
    `Issue`.
  - `CollectLocked` reads a pending entry before its slot's epoch is bumped.
  - `EndMarkLocked` drops a pending entry when the marks were split across frames (`!same`) or when it had no draws
    (safety rule).
  - Queries with `kNoDraw` or `kOther` still get the fallback.
  - The frame age `g_frames - prev_frame` cannot underflow: `prev_frame` is always an earlier read of the same
    increasing counter.
- `DrawLogFrameLocked` is declared and defined with external linkage in `renut::gpu` (`draw.cpp:4336`, `:10365`), so
  the declaration in `occlusion.cpp` links.
- Includes are present where the new code needs them: `<thread>`, `<chrono>`, `<unordered_set>`, `<cstdio>` in
  `pipeline.cpp`; `<cstring>`, `<sstream>` in `lp3_diag.h`; `textures.h` in `occlusion.cpp`.
- The BMP buffer is `54 + row*h` and zero-filled, so the row padding is zero, as before.
