# Box lag recipe: why flares still leak through bodies and walls in test 30

Diagnosis only (Opus), for a Sonnet coder. Base: dc036913 (test 30).
All line numbers are in `app/src/renut_engine/gpu/render/occlusion.cpp`, re-checked against the file on 2026-11-28.

## 1. Why the "own box count, not floored" answer almost never fires

The premise needs one correction. The own-box answer does fire, but only when the game is not GPU-bound.
I tabulated the 10 s lines of `diagnostico/logs-teste30/logs/lp3_001.1.log` and `lp3_001.log`:

- **When it works (for example 01:17:10 and 01:20:10-01:22:00):** "own" is 4.8k-6.6k per 10 s and the no-wait stale
  answers ("st1") are 8-11k.
- **When it fails (01:22:10 onward, including the 8442 / 8109 / 333 line):** the census looks like this every window:
  - 0 real answers and 0 no-wait stale answers.
  - About 9300 stale answers that came only after the wait ran out.
  - About 2.8 s spent waiting per 10 s window (roughly 280 ms per second).
  - About 4900 answers lifted to stale_min.
  - About 440 answers judged too old.
  - 0 own-box answers.

The answer path in `Answer()` for a query with a guest box goes like this:

1. **The box is found.** `BoxFindLocked(r.box)` (line 1264) hits (the 8109 "box hits").
2. **The box's count is too old for the own-box rule (lines 1269-1277).**
   - `box_age = g_frames - e->frame` (line 1270), where `e->frame` is the frame of the counted issue's BEGIN.
   - It must be at most `BoxZeroFrames()` (line 404), which is 2 and is clamped to `kStaleFrames = 2` (line 311).
   - When GPU-bound it is 3 or more, so `box_state = 4`. This is still counted as a "hit", which is why the hits look
     healthy.
3. **The address's count is used instead.** `have` and `last` fall back to the address's `prev_*`, which UE3 hands to
   other primitives. That count is also 3 or more frames old.
4. **The query waits for nothing.** At line 1294 the age is above `kStaleFrames`, so the query waits. The GPU is a frame
   or more behind, so the 2 ms allowance (`AllowanceLocked`, line 905) runs out every time (the "ran out" waits, about
   2.8 s per 10 s).
5. **The late answer is floored.** It becomes stale=2 (line 1307) with `box_own` false (line 1318), so
   `answer = max(last, 1)` (line 1319). That 1 lights up hidden flares: 1 pixel is 6-25% of a small flare box (t24).

Why the age is always 3 or more:

- **Pipeline depth.** `g_frames` advances once per render Swap, in `CollectLocked` (line 1095; called from
  `backend/video.cpp:1136`, after `WaitSlotLocked` on the other slot, with `kFramesInFlight = 2`, `video.h:28`). The game
  thread runs about one frame ahead of the render thread, and the GPU is one to two frames behind. So the newest
  finished count of a box is always from an issue begun three frames earlier.
- **Burst lines confirm it.** In `lp3_001.log`: 167 answers were "own, not floored", all at age 1-2. 336 were "its count
  too old", mostly at age 3, with a tail at 4-6; 108 of those were answered exactly 1 (a 0 lifted to 1, which is the
  visible leak).
- **Counts get thrown away (makes it worse).** A record keeps only one pending issue (`Pend`, line 209). In `Issue()`,
  at the BEGIN of issue k+2, lines 1004-1034 replace the pending issue k with issue k+1 whenever k's report is not
  written yet. Issue k's count then never reaches its box: `CollectLocked` (lines 1115-1144) only matches `r.issue` or
  `r.pend.issue`. With two or more issues in flight, many counts are lost. The counts that survive are older still,
  which produces the age 4-6 tail and many of the ~440 "too old" answers.

The query->box mapping itself is fine. 95% of lookups hit, and misses run 3-5%. Misses are the first sighting of a box,
extents crossing a 7-bit quantisation step, more than 4 same-shape instances evicting each other in a 4-way set
(`kBoxSets 256 x kBoxWays 4`, line 291), and the dropped counts above. A miss keeps the floored address count.

**Why bench test 3 showed no difference:** when GPU-bound, guest box on and guest box off both end up wait -> timeout ->
address count -> max(..., 1). The answers and the waits are the same either way.

## 2. What a hidden flare should be answered when the GPU lags

On the 360 the game asks for the previous frame's results and `GetData` waits for them, so each query gets its own
count, one to two frames old. The port cannot wait: the GPU is behind and every wait runs out.

The closest equivalent is the newest completed real count of the same box, used unfloored and answered at once, up to
about 4 frames old. It must also be stored for every issue, not only one pending issue per address.

This does not repeat the t23 popping. That popping came from zeros borrowed from another primitive at the same pooled
address, plus too-old answers forced to 0. Here the count is the same primitive's, and the address path and the
too-old path keep stale_min = 1.

The remaining risk is a mesh that was hidden and comes into view staying hidden for up to 4 frames. To keep that away
from meshes, the 3-4-frame lag only applies to boxes whose largest count ever seen is small. Flare source boxes count
about 4-16 pixels (t24); mesh boxes count far more. Ages up to 2 stay unfloored for any size, as today. Side effect:
the roughly 280 ms per second of useless waiting mostly disappears.

## 3. Fix recipe (Sonnet)

### A. Store every issue's count in its box at collection

This removes the one-pending-issue loss.

1. Add a per-pair entry to `struct Slot` (line 250), after `issue`:
   ```cpp
   struct PairBox { bool on = false; Box box; uint64_t frame = 0; u32 numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1; };
   std::array<PairBox, kPairs> boxes{};
   ```
   (Declare `PairBox` before `Slot`; `Box` is at line 196.)
2. In `BeginMarkLocked`, where `pair = slot->used++;` (line 816), add `slot->boxes[pair].on = false;`.
3. In `EndMarkLocked`, after `Record &r = it->second;` (line 859) and before the `if (r.issue != issue)` branch
   (line 860), add:
   ```cpp
   if (same && ended.draws && StaleByBoxOn()) {
     const Box *b = nullptr; uint64_t f = 0;
     if (r.issue == issue) { b = &r.box; f = r.frame; }
     else if (r.pend.on && r.pend.issue == issue) { b = &r.pend.box; f = r.pend.frame; }
     if (b && b->on && b->guest) {
       PairBox &pb = slot.boxes[ended.pair];
       pb.on = true; pb.box = *b; pb.frame = f;
       pb.numerator = ended.numerator; pb.denominator = ended.denominator;
       pb.guest_samples = ended.guest_samples; pb.host_samples = ended.host_samples;
     }
   }
   ```
   `slot` is the `Slot &` already there (line 850); `g_mutex` is held (line 855).
4. In `CollectLocked`, inside the locked `for (pair...)` loop (line 1115), as the first statements (before the
   `g_records.find` at line 1116):
   ```cpp
   PairBox &pb = slot.boxes[pair];
   if (pb.on) {
     pb.on = false;
     const uint64_t b0 = slot.words[4 * pair], b1 = slot.words[4 * pair + 2];
     if (slot.words[4 * pair + 3] != 0 && b1 >= b0 && b1 - b0 <= 0x10000000ull) {
       const uint64_t host = b1 - b0;
       if (host) g_proven.store(true, std::memory_order_relaxed);
       if (host || g_proven.load(std::memory_order_relaxed)) {
         BoxStoreLocked(pb.box, GuestPixels(host, pb.numerator, pb.denominator, pb.guest_samples, pb.host_samples), pb.frame);
         g_box_slot_stored.fetch_add(1, std::memory_order_relaxed);
       }
     }
   }
   ```
   This duplicates the existing record-based stores harmlessly: `BoxStoreLocked` keeps the newest frame.

### B. Track the largest count of each box

1. Add `u32 peak = 0;` to `struct BoxCount` (line 283).
2. In `BoxStoreLocked`, in the early return `if (e && e->frame > frame)` (line 668), set
   `e->peak = std::max(e->peak, answer);` before returning.
3. On the found-way path, `e->peak = std::max(e->peak, answer)`.
4. On a free or replaced way, `e->peak = answer`.

### C. New cvars, with defaults that improve things without touching the user's toml

Place them after `lp3_renut_occlusion_box_zero_frames` (line 155-164):

```cpp
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_lag_frames, 4, "Banjo/Renut",
  "lp3_renut_occlusion_box_zero_frames: a late query whose own (vertex-buffer) box has a real count older than "
  "box_zero_frames but at most this many frames old is answered that count at once, unfloored, with no wait, when the "
  "box never counted more than lp3_renut_occlusion_box_lag_pixels (a flare source, not a mesh). 0: off, as test 30. Live")
  .range(0, 8);
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_lag_pixels, 64, "Banjo/Renut",
  "lp3_renut_occlusion_box_lag_frames: the largest count (guest pixels) a box may ever have had to be answered a lagged "
  "count unfloored; bigger boxes (meshes) keep the stale_min floor. 0: any size")
  .range(0, 1000000).lifecycle(rex::cvar::Lifecycle::kInitOnly);
```

- Give `box_lag_frames` a live mirror, `std::atomic<int32_t> g_live_box_lag{4}`, with the same
  `RegisterChangeCallback` pattern as `g_live_wait_us` (lines 79-86). Read it with a `BoxLagFrames()` helper
  (clamp 0..8).
- Add a `BoxLagPixels()` static helper (like `StaleMin()`, line 386).
- Add a bench step `[{ lp3_renut_occlusion_box_lag_frames = 4 }, { lp3_renut_occlusion_box_lag_frames = 0 }]` to
  `tools/lp3_bench.toml`.
- `BoxZeroFrames()` keeps its default of 2 and its clamp to `kStaleFrames`.

### D. Changes in `Answer()`

1. Before the `for (;;)` loop (next to `bool box_own` at line 1194), declare
   `bool box_lagged = false, lag_big = false;` and `uint64_t box_age_seen = ~0ull;`.
   Inside the `for (;;)` body, just before `if (stale_on && StaleByBoxOn()) {` (line 1261), declare
   `bool box_lag = false;`.
2. Replace the found-box block (lines 1269-1277) with:
   ```cpp
   const uint64_t now_frames = g_frames.load(std::memory_order_relaxed);
   const uint64_t box_age = now_frames > e->frame ? now_frames - e->frame : 0;
   box_age_seen = box_age;
   const bool recent = BoxZeroFrames() && box_age <= BoxZeroFrames();
   const uint64_t lag = uint64_t(BoxLagFrames());
   const u32 px = BoxLagPixels();
   const bool lagged = r.box.guest && BoxZeroFrames() && !recent && lag && box_age <= lag && (!px || e->peak <= px);
   if (r.box.guest && !recent && lag && box_age <= lag && !lagged) lag_big = true;  // too big: floored
   if (!r.box.guest || recent || lagged) {
     have = true; last = e->answer; last_frame = e->frame;
     box_lag = r.box.guest && (recent || lagged);
     box_lagged = lagged;
   } else {
     box_state = 4;
   }
   ```
3. Line 1294 becomes:
   `if (stale_on && have && (young || box_lag) && (age <= kStaleFrames || box_lag)) {`
4. Line 1306 (`if (young)`, inside `if (stale_on && have)` at line 1305) becomes `if (young || box_lag)`, so
   `stale = 2` (line 1307) is also taken when `box_lag`.
5. Line 1318 becomes:
   `box_own = box_state == 1 && box_lag;`
6. After the loop, with the other 10 s counters (near lines 1396-1405):
   ```cpp
   if (box_state == 1 || box_state == 4)
     g_box_age_hist[std::min<uint64_t>(box_age_seen, 8)].fetch_add(1, std::memory_order_relaxed);
   if (box_own && box_lagged) {
     g_box_lag.fetch_add(1);
     if (answer == 0) g_box_lag_zero.fetch_add(1);
   }
   if (lag_big && !box_own) g_box_lag_big.fetch_add(1);
   ```
   Declare the new atomics next to `g_box_own` (line 323): `g_box_lag`, `g_box_lag_zero`, `g_box_lag_big`,
   `g_box_slot_stored`, and `g_box_age_hist[9]`.

### E. Optional, to cut the misses

Raise `kBoxSets` to 512 and `kBoxWays` to 8 (line 291; about 150 KB).

### F. New log line in `LogCensus`

Add a new line after the "10 s boxes" line (line 1496-1504) and leave the existing lines unchanged, because they have
parsers:

```cpp
if (StaleByBoxOn())
  RGPU_INFO("[LP3 occlusion] 10 s box lag: box counts stored at collection {}; box count age at lookup 0..7,8+: {} {} {} {} {} {} {} {} {}; "
            "answered a lagged own-box count at once (lp3_renut_occlusion_box_lag_frames {}, peak <= {} px) {}, of them 0 {}; "
            "lagged but too big, floored {}", slot_stored, h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8],
            BoxLagFrames(), BoxLagPixels(), lag, lag_zero, lag_big);
```

Exchange each counter with 0, as the other counters do.

## What proves it on the console

Look at the same scenes that were GPU-bound in test 30 (the 01:22-01:35 type of window):

- **"10 s" line:**
  - The no-wait stale count rises from 0 to roughly 8-9k.
  - The "after the wait ran out" count falls from about 9300 to hundreds.
  - Waited time falls from about 2800 ms to a few hundred.
  - "lifted by stale_min" falls from about 4900.
  - The too-old count falls, thanks to the collection-time store.
- **"10 s boxes" line:** the own-box (unfloored) count rises from 0 to most of the hits.
- **New "10 s box lag" line:**
  - The age histogram peaks at 3. This proves the diagnosis.
  - The lagged answers are in the thousands, with a large share answered 0.
- **Burst lines:** "box its count; own, not floored" at age 3-4.
- **Visually:** flares should stay dark behind the robot, bodies and walls. Also check for meshes popping in late when
  they come into view. If that happens, A/B with the bench (`box_lag_frames` 4 against 0), or lower `box_lag_pixels`.

Do not re-propose, as `ESTADO_LP3.txt` ("Já tentado e descartado") asks: `occlusion_min=0` alone, `stale_min=0`, or
`empty_zero`. stale_min stays 1 for the address path and the too-old path.
