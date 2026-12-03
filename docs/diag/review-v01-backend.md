# Review v0.1: occlusion queries, deko3d back end, command queue

Read-only review of HEAD 66442fcb against base bac0436f (2026-12-02). No source was edited, nothing was built.
Paths are relative to `app/src/renut_engine/gpu/` unless they start with `app/` or `sdk/`.

Context that shapes every finding below:

- The shipped configuration is the "faithful" occlusion mode (ESTADO 28/11 19:25, banco-tecnicas/lp3 row 12):
  `lp3_renut_occlusion_stale = false`, `wait_us = 1000000`, `budget_ms = 1000`, `min = 0`, `box_fuzzy_pixels = 0`
  (release-v0.1/lp3.toml lines 65-70; `stale` is also false in the cvar's own default).
- Newest console log read for numbers: `trabalho/diagnostico/logs-t63/logs/lp3_001.log`. Peak window: 66 109 queries
  issued in 10 s (about 220 a frame at 30 fps), 65 927 answered real, 333 waits totalling 2 073 ms (longest 27 ms),
  0 "not ready within the budget".
- `queued.cpp`, `render_thread.cpp`, `video.cpp`, `gpu_profile.cpp`, `banjo_renut_tuning.cpp` and `ssasr_host50.cpp`
  differ from the base mostly by code merged from other ports (ssasr-nx, deadpool-nx, blur-nx, S4ep2). Only the
  lp3-nx hunks and the paths they call were reviewed in depth; see "Coverage" at the end.

## Table 1: defects

| ID | Severity | File:line | What is wrong | Failure scenario | Proposed fix | Confidence | How to confirm |
|---|---|---|---|---|---|---|---|
| D1 | medium | render/occlusion.cpp:79, 87, 113, 228 (cvars at 66, 73, 107, 223); sdk/src/core/cvar.cpp:300-342, 500-517 | Four "live mirror" atomics start with values that are not the cvar's declared default: `g_live_wait_us{2000}` (cvar 1 000 000), `g_live_budget_ms{400}` (cvar 1000), `g_live_early_submit{true}` (cvar false), `g_live_box_fuzzy_px{256}` (cvar 0). A mirror is only updated by the change callback, and the callback only fires in `SetFlagFromSource` (a key present in the toml, or a runtime set). `ResetToDefault` / `ResetAllToDefaults` call the setter directly and fire no callback. | (a) lp3.toml missing, or without `lp3_renut_occlusion_wait_us` / `_budget_ms` (a user who deletes the file, or a toml written by hand): the game runs with a 2 ms wait and a 400 ms/s budget while `stale` is false, so every late query is answered the fallback 1000 = "fully visible": lens flares through walls and no occlusion culling, the pre-t40 picture. `lp3_padrao.toml` holds no occlusion key, so it does not cover this. (b) Already true in v0.1: `lp3_renut_occlusion_early_submit` is absent from the release toml, so early submit is ON although the cvar reads false. logs-t63 prints "early submit (lp3_renut_occlusion_early_submit on) ... lists sent early 499-746" per 10 s. (c) Any code path that resets a cvar to default leaves the mirror at the old value. | Initialise each mirror from the cvar's default (one constant used for both), or drop the mirrors and read `REXCVAR_GET` (the cvars are plain atomics/ints). If the mirrors stay, decide the early-submit default on purpose (see O2) and make the cvar say it. | Proved by reading (callback path and reset path); (b) also proved by the log. | Boot once with no lp3.toml and read the first "[LP3 occlusion] 10 s" lines: "not ready within the budget" above 0 and waits capped near 2 ms. For (b): the "early submit (... on)" line with the release toml. |
| D2 | low | backend/video.cpp:1539-1560 (second submit block of `KickLocked`), 1505 | The list a kick ends and sends at once (latency trim's first list, eager kicks, or the forced early submit) is executed without `NoteSubmitted(s.pending_generation)`; only the "pending list from the previous kick" block (line 1474) and the Swap paths note it. `Video::SubmittedGeneration()` therefore lags behind what the GPU really has. Separately, a forced kick returns `kEarlyEmpty` when `list_draws == 0`, even if the open list holds a query's END report recorded after the last kick. | A GetData that starts waiting for a query whose list was just sent early sees `r.list_gen > SubmittedGeneration()`: it counts a false "waits whose END list was not yet submitted" and queues one more early-submit item that does nothing (`kEarlyCovered` / `kEarlyOff`). No wrong picture. The `kEarlyEmpty` case would leave a same-frame query's END report unsent until the next kick or Swap; the game only asks for the previous frame's queries (ESTADO 28/11 19:30), so it is not reached today (logs: "not ready within the budget 0"). | Add `detail::NoteSubmitted(s.pending_generation)` after the `executeCommandLists` at line ~1553. Only relevant if early submit is kept (O2 / S2). | Proved by reading; impact limited to the census and one spare queue item. | t63 window 4: "by a wait 2 ... off/closed 2; waits whose END list was not yet submitted 2". |
| D3 | low | banjo_renut_deko3d.cpp:514-538 (`ReadCacheIndex`), 974 | `deko3d_shaders.bin.idx` is trusted record by record. Only the first and last records are checked against the cache; `h.count` is bounded by 16 M (a 256 MB `resize` before the read that would reject it), and each record's offset and size go into the index unchecked. | A damaged .idx on a FAT32 card whose 72-byte head survives: a huge `count` throws `bad_alloc` in `records.resize` at every boot until the file is deleted; a middle record with size 0-3 makes the lookup `resize(0)`, "read" 0 bytes successfully and `memcpy` 4 bytes from an empty vector (line 974). A record with a wrong offset is harmless (the DKSH magic check drops it). | Before the `resize`: require the .idx file length to be `sizeof(head) + count * 16`. In the loop: skip a record unless `size >= 64`, `at >= 24 + 12` and `at + size <= h.length`. On line 974 test `dksh.size() >= 4` before the `memcpy`. | Proved by reading; needs a corrupt file to happen. | Truncate or bit-flip a copy of the .idx on the PC bench (`renut.exe`) and boot. |
| D4 | low | lp3_shader_pak.cpp:65, 271, 433-436, 455-459 | `lp3_renut_shader_pak_max_loaded` (16 384) caps how many package shaders one run can ever load, and loaded entries are never released. The package has 81 969 shaders. Past the cap every new shader is dropped as missing (its draws vanish) until the game is restarted; one warning is logged once. | A long session that crosses many levels and creates more than 16 384 distinct shaders the NRO lacks. Whether one sitting reaches it is not known from the logs read. | Read the "in all N of 81969 loaded" figure of a long session first. If it gets near the cap, raise the default (about 200 bytes an entry plus its inputs and literals: all 81 969 is roughly 16-20 MB) or log the warning every 10 s in the pak line while shaders are being dropped. | Suspect (the cap is real, reaching it is unproved). | "[deko3d] shader pak ... in all N of 81969 loaded" and "with no room" in the 10 s line after several hours. |
| D5 | low | render/occlusion.cpp:1410-1413 (against 907-911) | `CollectLocked` stores `r.samples = end - begin` and sets `done` without the "not more than 0x10000000" sanity cap that `ReportCountLocked` applies (review M2). `GuestPixels` then multiplies an unchecked 64-bit value. | A report that is not a count (another layout, a counter wrap) collected before GetData asks: answered as a huge clamped count ("visible") instead of the fallback and logged as real. Same picture as the fallback; only the census differs. | Apply the same cap in `CollectLocked` (set `why = kOther` instead of `done`). | Proved by reading; cosmetic. | None needed. |
| D6 | low | render/occlusion.cpp:1210-1211 | When the record map reaches 16 384 addresses it is cleared whole, including queries between BEGIN and END or waiting for GetData. | One frame in which every pending query answers the fallback 1000 (flares flash through walls, nothing culled). UE3 pools its query objects, so the map probably never fills; not seen in the logs read. | Erase only records with `phase != kBegun` and `answered` (or older than N frames) instead of `clear()`. | Likely (the code does this; reaching 16 384 is unproved). | Log the map size in the 10 s line once. |
| D7 | low | app/thirdparty/uam/mesa-imported/codegen/nv50_ir_emit_gm107.cpp:1332-1338 | Second victim of the postFactor family, in the emitter, not in the fold: the long-immediate FMUL form (opcode 0x1e000000) emits no PDIV field, so a MUL that carries a postFactor and ends up with a 32-bit immediate operand silently loses the 2^n factor. The short-immediate, register and constant-buffer forms emit it (line 1330). | Needs a MUL that got a postFactor from `tryCollapseChainedMULs` (which only sets it when neither operand is an immediate at that time) and whose other operand becomes an immediate after the last ConstantFolding run. `ConstantFolding::opnd` folds the factor into the immediate when it sees the pair (peephole.cpp:1125-1129), so this needs a later pass to create the immediate. No shader is known to hit it. | Cheap guard: in `emitFMUL`'s long-immediate branch, `assert(!insn->postFactor)` plus a release-build log; or refuse the load in `insnCanLoad` when `i->postFactor` and the immediate is not short. | Suspect (the emitter gap is proved by reading; reachability is not). | Add the log and run the PC cache rebuild over all 81 969 shaders; zero hits closes it. |

The patch 9 fix itself (peephole.cpp:907-940) is complete for both folds it touches: case "c = mul a, b; d = mul c, imm"
now tests and stores the combined factor, and case "b = mul a, imm; d = mul b, c" adds the consumer's existing
factor. The third fold (both immediates, line 902-906) keeps mul1's own postFactor on mul1, which is correct. Other
readers of postFactor were checked: `expr` (577, 799), `opnd` (1093-1129), `tryADDToMADOrSAD` (1878, refuses), CSE
equality (4076). No other victim in the peephole file.

Checked and found sound (no finding):

- `lp3_shader_pak.cpp`: header, dictionary, index and every index entry are bounds-checked against each part's
  length before use; a truncated or foreign package is refused whole; a damaged record fails `CheckRecord`
  (`frame_at + frameSize == size`) and is remembered as failed; zstd errors are handled. `file_mutex`, `dctx_mutex`
  and `map_mutex` are never nested. The arrays handed to readers never reallocate (capacity checked before each
  append). No crash path found for a corrupt pak.
- DKSH cache locking (index_mutex / file_mutex never held together, record published after its write): as review
  t21-A left it, finding 1 of that review is closed in the current code.
- Occlusion marks: the lambdas capture values only (`query`, `issue`), no pointer to memory that can change; pool
  words are zeroed at BEGIN before the GPU can write them; `CollectLocked` runs after `WaitSlotLocked`; `g_mutex` is
  always taken after `State().mutex`, and Answer drops it before it queues or sleeps.

## Table 2: optimizations

| ID | File:line | What it costs today and why | Proposed change | Expected gain and what it rests on | Risk | How to measure on the console |
|---|---|---|---|---|---|---|
| O1 | render/occlusion.cpp:1309, 1312; backend/render_thread.cpp:145-147, 1259 | Every query queues two marks through `render_thread::Queue(std::function)`. Since ssasr-nx's L123 an item holds its closure behind a pointer, so each mark is one `make_unique<std::function>` on the game thread and one free on the render thread, both through newlib's single malloc lock. logs-t63 peaks at 66 109 queries in 10 s: about 440 malloc/free pairs a frame, 13 000 a second, crossing two cores. Draws avoid exactly this with plain items (`QueuePrefetchedPlain`). | Queue the marks as plain items (function pointer + one word). Pack `query` (32 bits) and the low 32 bits of `issue` into the argument and compare 32 bits in the marks, or keep a small ring of `{query, issue}` indexed by the argument. Needs a non-draw plain push (a public wrapper over `PushItem(item, false)`), so the wake rule of today's `Queue` is kept. | Removes about 13 000 allocations a second in the scenes with most queries. ssasr-nx's console census put `_malloc_r` at 0.16-0.26 ms a frame for far fewer (about 200 a second, larger ones), so a few tenths of a millisecond on each of the two threads is a fair expectation; not measured here. It matters in the fights, where t49b showed part of the dips are CPU. | Low: same items in the same order. The 32-bit issue compare wraps after 4 billion queries (years). | `ssasr_renut_host50_census` (alloc census line, H27) before and after in the same scene; render thread busy ms and game thread frame time in the 10 s pacing line. |
| O2 | render/occlusion.cpp:1335-1347, 1323-1332; backend/queued.cpp:2717, 2784, 2898, 2927; backend/video.cpp:1437-1563 | Early submit is on in v0.1 (D1) and is no longer inert: logs-t63 show 499-746 "lists sent early" per 10 s, about two forced list ends and GPU submits a frame, each also a queued `std::function` item that runs both fill flushes. It uses up to 3 of the slot's 10 kick lists. The technique table (banco-tecnicas/lp3 row 29) records it as "no gain", but that verdict comes from t43, when every request found the list empty. Its present effect was never measured. | Run the bench A/B that already exists for this key (`lp3_renut_occlusion_early_submit` is in the live list of lp3_bench_impl.h:113) in a fight scene. Keep it with the cvar default set to true if the occlusion wait or fps improves; otherwise remove it (S2). | Unknown sign. If it helps, the "waited N ms" figure of the occlusion line drops (2 073 ms per 10 s in the peak window); if not, removing it saves two submits and two queue items a frame on the render thread. | None for the test. | Bench step on/off: fps, "waited ... ms in ... answers", render thread busy ms. |
| O3 | banjo_renut_tuning.cpp (10 s report in `StatsGameFrame`), render/occlusion.cpp:1798-1935 | The 10 s report runs on the game thread whatever the log level: logs-t63 measures it ("the last 10 s report took 1.12-1.42 ms"). The occlusion census alone does about 90 atomic exchanges and four long format calls. | Nothing urgent. If the periodic 1.4 ms hitch is ever chased, skip the report body when the log level filters info lines. Removing the dead census lines (S1) shortens it as a side effect. | 1.1-1.4 ms once every 10 s (measured by the log's own line). | None. | The same "report took" line. |

Not proposed, because it was already tried or is already listed: shorter occlusion wait with a size gate (ESTADO
"FALTA" list), stale / box / fuzzy answers (discarded t23-t40), `empty_zero` (t41, worse). The occlusion wait
itself (0.3-2 s per 10 s) is the game thread waiting for the GPU in a GPU-bound frame; no cheaper way to get the
same real counts was found in the code.

## Table 3: dead code and simplifications

| File:line | What | Why it is safe to remove |
|---|---|---|
| render/occlusion.cpp: cvars at 95-105, 120-235; types `Box`, `Pend`, `PairBox`, `BoxCount` (273-383); `MakeBox`, `ReadFloat3`, `GuestBox`, `BoxFindLocked`, `BoxFindFuzzyLocked`, `BoxStoreLocked` (552-888); `HarvestLocked` (931-965); the box part of `EndMarkLocked` (1061-1101) and of `CollectLocked` (1379-1407, 1414-1419); `NoteQueuedBox`, `NoteQueuedBoxGuest` (1151-1190); the stale carry-over in `Issue` (1220-1264); the stale branch of `Answer` (1541-1669) and its counters (1734-1764); the "10 s boxes" and "10 s box lag" lines (1898-1917). Also backend/queued.cpp:1169-1181 (the box half of `NoteOcclusionForCapture` and the `device_va` argument threaded through `QueueCapture` / `QueueWholeOrDelta`), and the eight box/stale keys in lp3_bench_impl.h:113-123. | S1. The whole "answer a late query with a guessed count" line: `lp3_renut_occlusion_stale`, `_stale_by_box`, `_stale_max_frames`, `_stale_min`, `_box_zero_frames`, `_box_lag_frames`, `_box_lag_pixels`, `_small_unfloor_pixels`, `_box_fuzzy_pixels`, `_guest_box`. Roughly 900 of the file's 1 937 lines, 160 KB of BSS for the box table and 57 KB a frame slot for `Slot::boxes`. | Every entry point is gated by `StaleOn()` / `StaleByBoxOn()`, both latched false: `lp3_renut_occlusion_stale` is false in the cvar default and in the release toml, and it is init-only. ESTADO line 480 and banco-tecnicas/lp3 row 29 record the whole line as discarded (t23-t40: popping, objects vanishing, HUD vanishing); the faithful mode replaced it and is the shipped state. Removing it changes no shipped behaviour. Keep `prev_*`/`peak` only if the "consecutive real answers within 2x" census is still wanted. |
| render/occlusion.cpp:106-119, 249-250, 449-456, 1313-1347, 1463-1464, 1616-1621, 1678-1681, 1925-1934; render/occlusion.h:67-75; backend/queued.cpp:2717, 2784, 2898, 2927; backend/video.cpp: `g_submitted_generation` / `NoteSubmitted` (1124-1131 and its 5 call sites), `force_through` and the `kEarly*` results in `KickLocked`, `pending_generation`, `Record::list_gen` | S2. Early submit (t42), only if the A/B of O2 shows no gain. | Listed as discarded in the technique table. Not safe to remove blind: it is active today (D1, O2), so measure first. `KickLocked` returns to its base form (`void`), which also removes the class of the t42 "missing return" crash. |
| render/occlusion.cpp:130-137, 505-508, 1299-1300, 1507-1511, 1765-1768; enum value `kGameNoDraw` | S3. `lp3_renut_occlusion_empty_zero`. | Tested in t41/t42: it answered 0 to the shadow queries with no draw and the game got worse; off in the cvar default and in the release toml, init-only. Since t44 the shadow volumes are drawn through the BeginIndexedVertices hook ("game queued none 0, host drew none 0" in logs-t63), so the case it was written for no longer occurs. |
| render/occlusion.cpp:246-247, 1865-1866, 1893-1894; render/occlusion.h:59-66 | S4. The BeginIndexedVertices census (`g_begin_indexed_draws`, `g_begin_indexed_in_query`, its 10 s line). | A t41 diagnostic to prove the hook was inert; t44 fixed it. One atomic add per such draw and one log line per 10 s; no reader besides the log. |
| render/occlusion.cpp:59-64 | S5. `lp3_renut_occlusion_min` (and the `least` clamp in `GuestPixels`). | The value 1 was the first-build workaround (review H1); 0 is the default, the release value and what the faithful mode needs. Optional: it is three lines. |
| render/occlusion.cpp:969-974, 982 | (Not a removal.) Review t21-A finding 7 is still open: `NoteBurstLocked` runs at every BEGIN mark (about 220 a frame). It is a few loads when the draw log is off, so it stays a nit. | n/a |

## Coverage

Read in full:

- `render/occlusion.cpp` (all 1 937 lines) and `render/occlusion.h`.
- `lp3_shader_pak.cpp` (all 597 lines) and its callers in `render/shader_library.cpp` and `banjo_renut_deko3d.cpp`.
- `banjo_renut_deko3d.cpp`: the whole diff against the base (DKSH cache, its index file, the sync thread, the pak hook).
- `nv50_ir_peephole.cpp`: the whole diff, plus every use of `postFactor` in the codegen folder and `emitFMUL`.
- `backend/video.cpp`: the second half of the diff (submit paths, `KickLocked`, `CollectLocked` call site).
- `backend/render_thread.cpp`: the diff from the ring definitions to the end (item layout, push, submit worker).
- `sdk/src/core/cvar.cpp`: the set, reset and callback paths (for D1 only).
- ESTADO_LP3.txt lines 405-515, banco-tecnicas/lp3/tecnicas.md (occlusion rows), headings of code-review-t20 / t21-A / t21-B.

Read in part:

- `backend/queued.cpp`: the first 560 lines of the diff and the lp3-nx hunks (occlusion hooks, queue entry points).
  The rest (about 2 000 diff lines: staged captures, submit-worker finish, setter log, tile-twin merge, layout guard)
  is code merged from ssasr-nx / deadpool-nx / banjo-nx and was NOT reviewed.
- `backend/gpu_profile.cpp`: the profile marks, `BeginList` / `EndList` / `Collect` and the samples-passed pool. The
  frame-diagnostic writer (deadpool-nx, about 250 lines) was skimmed only. With `renut_gpu_profile = 0` (release toml)
  nothing in it runs per draw.
- `banjo_renut_tuning.cpp`: only the lp3-nx hunks (report calls, `OnSwap` hooks, bench totals). The other 200 changed
  lines were not read.

NOT reviewed:

- `ssasr_host50.cpp` beyond its cvars (merged switch table; `ssasr_submit_worker`, `ssasr_setter_log` and
  `ssasr_draw_runs` are off by default, so the submit ring and draw runs in `render_thread.cpp` are dormant).
- The first half of the `video.cpp` diff (ring cleaner, publish paths, S4 slot table).
- The docs box-lag-recipe.md, t36-box-miss.md, t37-box-fuzzy.md, t40-fuzzy-medium.md, shader-pak.md,
  dof-x4-binary.md, flare-halfres-t33.md and code-review-t15 / t18 / t18-fable bodies: their conclusions were taken
  from ESTADO and the technique table, not re-read. Since the stale/box code they cover is dead in the shipped
  configuration (S1), its internal logic was read but not hunted for defects.
- Lens-flare handling (flare half-res, flare cull, veil skip) is not in `occlusion.cpp`; it lives in `render/draw.cpp`,
  which is another reviewer's area.
- Nothing was run: no build, no console test. Every "proved" above means proved by reading the code or a log line.
