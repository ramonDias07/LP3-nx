# Code review t18: c154adcd (real occlusion queries) and e987d232 (DrawIndexedVerticesUP validation)

Read-only review, from the code only (no build, no run). Paths are relative to the repo root
(`trabalho/lp3-nx`). The commit message of c154adcd itself says "Not built or run yet".

## Verdict

- **e987d232: ship it.** It is correct as far as it goes. It does not cap the total copy size (M3), and that
  should be fixed in the same build.
- **c154adcd: ship it only with `lp3_renut_occlusion_real = false` as the default**, and run one dedicated console
  test with it on. When the key is off the code path is exactly the old one (verified below). I found no hang,
  deadlock or GPU-corruption path in the on path. Two things remain unproven, and either can break the game
  without freezing it:
  1. A real count of 0 makes UE3 stop drawing a mesh, and nothing on the host proves the counts are right (H1).
  2. The wait design makes the UE3 render thread wait for the GPU to finish the previous frame (M1).

  The default in the source is `true` (`render/occlusion.cpp:35`).

## Findings, most severe first

### H1 (high, functional; not a freeze): a wrong real 0 culls visible geometry, and nothing guards it
`render/occlusion.cpp:449-463`, `render/occlusion.cpp:250-252`, `render/draw.cpp:2216-2221`

The only safeguards against a bad 0 are these:
- "no host draw between the marks" (`kNoDraw`);
- "the counter has counted something once in the run" (`g_proven`).

Neither one checks that the query's draws were tested against the scene depth the game expects. A 0 is believed
whenever at least one draw was recorded, and several things can produce a 0 that the console would not:
- the host depth surface bound for the query boxes does not hold the scene depth at that point. Causes include
  the EDRAM aliasing restore, the depth hand-over (`DepthHandOverBeforeBindLocked`), and the `depth_dropped` /
  DropSmallerDepth cases (that last one fails towards "visible", which is safe);
- a scale or sample mismatch;
- the report-layout question in M2.

UE3 (`sub_82A3E558`, "occluded = NumPixels == 0") then stops drawing the primitive. It keeps issuing the query
for its bounds, so a systematic error stays, and meshes, walls or enemies vanish or pop.

The opposite error (over-counting) is harmless: the helper blits or restores recorded between the marks (L2) and
the fallback both go towards "visible".

Minimal fix for the first console build: a floor on real answers, a key with the default 1 (answer =
max(answer, 1)).
- With the floor, UE3 culls nothing (it culls only on 0).
- The coverage path (`sub_82A37ED0` pixels / bounds area) still gets near-0 for hidden flares, so the flares
  through walls, which were the reason for the change, are still fixed.
- Allow 0 only after a console run whose census shows plausible counts and no missing geometry.

### M1 (medium, performance and visual stability; bounded, no hang): GetData waits for the end of the previous GPU frame
`render/occlusion.cpp:475-497`, `thirdparty/plume/plume_deko3d_commands.cpp:2392-2400`, `backend/video.cpp:1131-1136`

The pool is `GpuCached`. The GPU's reports reach memory the CPU reads only when the L2 is written back, and that
happens at a fence signalled with `flush = true`, i.e. at a submission (`executeCommandLists`).

Polling the END timestamp in `Answer` therefore normally succeeds only after the GPU has run that submission:
- the kick list, only when latency-trim or eager kicks submit it;
- otherwise the frame's final submit.

UE3 asks for the previous frame's results at the start of the next frame (`renut_recomp.158.cpp:13884`).
- The host can run up to `kMaxFramesAhead = 2` frames behind on the render thread, plus the GPU's frame in flight.
- So the first query of each frame typically waits until the GPU has finished frame N-1: the game's render thread
  is serialised with the GPU.

The bucket bounds it:
- `deadline = now + allowance`, computed once per call; the allowance is clamped to 0..50 ms and refills at
  0.4 ms per ms;
- the sleep loop drops `g_mutex` every 100 us;
- I verified there is no overflow, no negative value and no endless wait.

The cost and side effects:
- the cost can still reach 400 ms of waiting per second;
- once the bucket is empty, answers alternate between real and the fallback (1000) from frame to frame. Flares
  have smoothed coverage, but primitive culling will pop.

`Answer` also does not see GetData's flags, so a non-blocking GetData becomes a blocking one (up to the
allowance). On the console it returns S_FALSE at once.

Fix options, cheapest first:
- (a) Make the default wait much shorter (for example 2-5 ms).
- (b) When the result is not there, return "not answered", so the guest's GetData says not ready. Answer the
  fallback only after the deadline, so a non-blocking caller keeps its previous result as on the console.
- (c) Measure with the 10 s census line (waited ms, not-ready count) before keeping 50 ms / 400 ms.

### M2 (medium, unconfirmed): report layout of `DkCounter_SamplesPassed`, and an unchecked multiply
`render/occlusion.cpp:441-445`, `:378-380`, `:460-462`

`DkCounter_SamplesPassed = 2` is right (`usogeral/devkitpro/libnx/include/deko3d.h:228`). The code reads the value
as a u64 at word 0 of the 16-byte report, which matches plume's comment and the way gpu_profile reads counters 10
and 3. Counter 2 has not been exercised in this tree, and the deko3d source is not in the tree.

My recollection of the nouveau driver is that it reads the Maxwell ZPASS_PIXEL_CNT long report as a 32-bit count
in word 1, with the sequence payload in word 0; I could not check this here.
- If deko3d's report for counter 2 has that layout, the u64 read gives `count << 32`, and every visible query
  answers the 0x7FFFFFFF clamp.
- In that case `host * den^2 * guest_samples` (`:460`) can wrap modulo 2^64 for large deltas, and a wrap to 0 or
  near 0 is a false "occluded".
- A 32-bit counter would also wrap every few seconds at this game's sample rates. The `end >= begin` test turns
  that into a full-deadline wait followed by the fallback, which is safe but spends the bucket.

Fix:
- Saturate the products (`__builtin_mul_overflow`, then clamp to 0x7FFFFFFF).
- In the first-answers log, print the four raw words of the first few reports. One console run then settles the
  layout.

### M3 (medium): e987d232 does not bound the total vertex bytes, and copies bytes the guest never reads
`d3d/hooks/draw.cpp:209-222`, `:240`, `backend/queued.cpp:1134`

The limits allow `vertices <= 0x100000` and `stride <= 1024`. `vertex_bytes = (min_vertex + num_vertices) * stride`
can therefore reach 1 GiB.
- That much is copied on the game thread into a pooled `DrawCapture::vertices`, and a pooled capture keeps its
  capacity.
- The result is heap exhaustion or an abort (this build has no exceptions), a crash rather than a GPU hang.

The host also copies from vertex 0. The guest copies only `[data + min*stride, data + (min+num)*stride)`
(`renut_recomp.100.cpp`: `r4 = min*stride + vertex_data`, `r5 = num*stride`, with base vertex `-min` passed to
BeginIndexedVertices). So the host reads `min*stride` bytes before the range the game guarantees.

Fix:
- Reject `uint64_t(vertices) * stride` above a real-use bound (for example `kMaxFetchCopyBytes`, 32 MiB, or a few
  MiB).
- Optionally copy only `[min, min+num)` and offset `up_vertices` back by `min*stride` on the render thread. The
  renderer's stream path already reads only `[lo, hi]`.

### L1 (low): no acquire ordering when `Answer` polls GPU-written words
`render/occlusion.cpp:438-447`

The words live in Normal non-cacheable memory, and the CPU may reorder the loads of `words[0]` and `words[2]`
before the load of `words[3]`. An END value read stale while its timestamp reads as written gives
`end (zeroed) < begin`, which keeps the query waiting. Two other guards make a false 0 practically impossible:
- the counter is cumulative;
- zeros are believed only once `g_proven` is set, and from then on `begin > 0`.

Fix: put `std::atomic_thread_fence(std::memory_order_acquire)` (dmb ishld) between the timestamp check and the
value loads.

### L2 (low, over-counts): helper GPU work between the marks is counted
Anything the render thread records between BEGIN and END is counted, because the counter is queue-wide. That
includes depth restores, hand-over blits, resolves recorded as draws, and the SMAA / UI-scale passes. The error is
towards "visible", so it is safe; it only means less culling.

### L3 (low): a BEGIN with no END keeps `g_drawing` and `g_counting` on until the next BEGIN
`render/occlusion.cpp:155-209`, `:280-331`

While it stays on, every inert draw is drawn (the skip is bypassed), and every queued draw does a relaxed
`fetch_add`. The cost is only performance; the next BEGIN fails the stale query as `kOther` and resets the state.
Fix, if wanted: clear the open state at the Swap mark.

### L4 (low): e987d232 drops valid strip draws that use the restart index
`d3d/hooks/draw.cpp:213-221`

For triangle and line strips, an index of 0xFFFF (16-bit) or 0xFFFFFFFF (32-bit) is the guest's restart marker.
The renderer supports markers (`render/draw.cpp:5571-5590`, `rr6_strip_markers`), but the validator makes them the
highest index, and the draw is rejected and logged. Scaleform uses lists, but UE3 trails and beams could use
strips.

Fix: for `primitive` 3 or 6, skip the marker value when computing `highest`.

### L5 (low): the cost of the scan
The validator reads every index once, the capture copies them, and the render thread reads them again: three
passes. That is fine for Scaleform-sized draws. With up to 1M indices allowed, a very large draw costs about 4 MB
of extra reads on the game thread. Folding the max-scan into the copy would remove one pass.

## Checked and found sound

**Locking, deadlocks and races**

Lock order:
- `g_mutex` is taken only inside `State().mutex` on the render thread (BeginMark, EndMark, Collect).
- `Issue` and `Answer` take `g_mutex` alone. `Answer` never takes `State().mutex` and drops `g_mutex` while it
  sleeps.
- `Issue` queues its mark after releasing `g_mutex`.
- When the render thread has stopped, `Execute` runs the mark on the calling thread with only `State().mutex`
  held.
- So there is no lock-order inversion and no deadlock. `Answer` re-finds the record after every re-lock, so a
  rehash or a `clear()` cannot leave it with a dangling reference.

Fields and their guards:

| Data | Guard |
|---|---|
| `Record` | `g_mutex` |
| `g_open`, `g_drawing`, `g_reports_missing`, `Slot::used` (writes) | render thread under `State().mutex` (`used` written under both locks) |
| `Slot::epoch` | changed under `g_mutex` (Collect's lock scope runs to the end of the function); `Answer` reads it under `g_mutex` |
| `Slot::words` | published before any record that points at it, under `g_mutex` |

**Pool reuse and frame slots**
- A slot's pairs are reused only after `WaitSlotLocked` (its fence, signalled with flush) and `CollectLocked`,
  which bumps the epoch.
- `Answer` checks the epoch before it reads the words.
- END recorded in another slot or epoch makes the query `kOther`.
- Pool overflow (1024 pairs per slot) gives `kNoSlot`.
- Report indices stay below `2 * kPairs`; the layout is 2 x 16 bytes per pair, so the indices are words
  `4p .. 4p+3`.

**Off path (`lp3_renut_occlusion_real = false`)**
- `Issue` returns at once.
- `Answer` returns `lp3_renut_query_samples` (default 1000).
- `AnswerOcclusionQuery` writes that value into every block, as before.
- `g_counting` and `g_drawing` stay false, so the inert skip and the census behave as before.
- `CollectLocked` returns because `used` is 0.
- The only addition is one log line.

**RAW hook of `sub_823DCEC8`**
- r3 and r4 are read before the original runs.
- `Issue` does not touch `ctx`, so the return value is preserved.
- Both hand-edited tail calls (`renut_recomp.6.cpp:17473`, `renut_recomp.101.cpp:17673`) call the weak, hooked
  `sub_823DCEC8`, and the dispatch table (`renut_init.cpp:403`) uses the hooked symbol as well.
- When `Active()` is false, only the original runs.

**Wait loop**
- It is bounded: one deadline per call, clamped by the allowance, which never goes negative or overflows.
- Concurrent waiters can briefly over-spend, and the allowance is then clamped to 0.

**Order of the marks**
- `FlushDeferredVertices` runs before both marks, so a pending Begin*Vertices draw lands on the correct side.
- The held tile runs go in first (`BeforePush`).
- Counter reports go through the command stage in stream order (`record::ReportCounter`).
- Recording devices: a BEGIN while recording makes the query `kDisabled` and no marks are recorded. An END while
  recording finds `g_queued == 0`, which gives `kNoDraw`. Both answer the fallback.

**Safety rule: a query with no host draw**
- Every early return in `DrawStateLocked` (missing shader, cull-both, fur, exports experiment and the rest) happens
  before `Lp3NoteQueryDrawLocked`.
- After the note, the draw call is always emitted.
- So all draws dropped gives `draws == 0`, which gives the fallback.

**Shutdown**
- The app ends with `std::_Exit` (`sdk/src/ui/rex_app.cpp:665`), so the static query pools are never destroyed after
  the device.

**e987d232's decoding and semantics**
- The indices are big-endian, and the renderer uses endian 1/2 for UP indices.
- `index_format & 4` selects 32-bit, matching the guest (`rlwinm r26 & 4`).
- `index_count` is an index count: the guest copies `count * size` index bytes.
- Indices are absolute from vertex 0, since the guest passes base vertex `-min` and copies from `min`. So
  `highest >= min_vertex + num_vertices` is the right test, and it is independent of the primitive type.
- `min + num` overflow is caught.

## DrawIndexedVerticesUP and the console freeze (opinion, from the code only)

**Guest memory lifetime is not the cause.** Both the vertex and the index bytes are copied at hook time:
- `QueueDraw`: `capture->vertices` and `capture->indices`, at `backend/queued.cpp:1133-1136`;
- `RecordDraw`: `CopyIn`, at `guest/command_buffers.cpp:3959-3962`.

The render thread then reads only those copies, so a freed or reused game buffer cannot reach the GPU.

**The render side bounds what it uploads:**
- streams are clamped to the source's vertex count (`render/draw.cpp:7311-7314`);
- fetch-by-address copies are capped at 32 MiB (`:7534`, `kMaxFetchCopyBytes`);
- `PrepareGeometry` rejects index ranges of `kMaxDrawVertices` or more;
- unknown primitive types are drawn as triangle lists (`:2176-2190`);
- fans and quad lists are expanded on the CPU;
- rect lists become triangle lists or use the GS;
- a failed upload allocation drops the draw;
- index count 0 is now rejected.

I found no path where unusual explosion data would make the GPU read outside a bound buffer. The one exception is
an out-of-range vfetch in a translated shader against the fetch-data binding. Whether deko3d's compiled shaders
bounds-check those reads is **unconfirmed**, and an unchecked out-of-range read would more likely end in an MMU
fault with a crash report than in a silent hang.

**What garbage arguments did before e987d232:** huge `(min+num)*stride` copies on the game thread (still possible
up to 1 GiB, see M3) and full-range index scans. These cause CPU-heap exhaustion, which normally crashes the game
with a report rather than freezing the whole system.

My view is that the freeze is not explained by this path's pointer handling. To narrow it down:
- On the next console test, check whether any of the 16 "DrawIndexedVerticesUP left out" lines appears near an
  explosion.
- Keep `lp3_renut_indexed_up` as the A/B switch for that scene.

reviewed and found sound
