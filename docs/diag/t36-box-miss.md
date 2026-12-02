# t36: lights still leaking up close (box misses floored to 1)

## Evidence (logs-teste35, 2026-11-28 06:18-06:24)
- Box lag 30 / any size works: "lagged but too big, floored" is 0 in every window; far lights no longer leak (user).
- Still leaking near the player / while turning. In the same windows the occlusion line shows
  `late answers by box: ... had none N` (box misses) of 39..2286 per 10 s and `late answers lifted by stale_min 1`
  of 25..1187 per 10 s (06:23:07: 2286 / 1187). Each lift turns a 0 (hidden) into 1, so the flare is drawn.
- Lifts come from guest vertex-buffer boxes (UE3 box VS) that are either
  - state 2: no count stored for the box yet (box just entered view, new box key while the camera moves), or
  - state 4: box count older than box_lag_frames (30),
  and then fall back to the query address's last count, floored at stale_min 1 (occlusion.cpp Answer, around 1394-1400).
- stale_min 1 must stay for meshes: t24 showed stale_min 0 makes objects vanish (ESTADO line 419).

## Fix (live cvar, A/B on the bench)
`lp3_renut_occlusion_small_unfloor_pixels` (int, default 256, range 0..1000000, live with atomic mirror + RegisterChangeCallback, same pattern as lp3_renut_occlusion_box_lag_pixels):
- 0: off (today's behaviour).
- N > 0: for a late answer of a guest box (`r.box.guest`) in box_state 2 or 4 that falls back to the address's count,
  do NOT apply the stale_min floor when the address's peak real count is <= N guest pixels (a flare-sized query;
  meshes count thousands). The address's last real count is then answered as is (0 stays 0).
- Address peak: add `u32 peak` to the per-address record, max of real answers stored when a real count arrives
  (next to `r.prev_answer = answer`), never decays. Reset with the record if records are recycled.
- Only the stale_min lift changes; waits, fallbacks, box hits, box lag are untouched.

## Census
Append to the `10 s:` occlusion line: `small unfloored (address peak <= N px) K, of them 0 Z; still lifted: box miss A, box too old B, no box C`.
(The existing `lifted` total stays.)

## Bench
tools/lp3_bench.toml test 11 "SMALL UNFLOOR 0 / 256 / 4096" pairing the cvar like test 10 does with box_lag_frames;
add the cvar to the integer whitelist in lp3_bench_impl.h.

## Expected
lifted drops by most of the box-miss part; no objects vanishing (meshes keep the floor); fps unchanged or +.
