# t37: moving lights miss their box (fuzzy box match by the box's own size)

## Evidence (logs-teste36)
- Prints 08:01:25-08:01:31: the robot's centre light streak drawn over the player's head/back (source behind him).
  Windows 08:01:24 / 08:01:34: lifted 566 / 219, of them box miss 393 / 90, box too old 173 / 129; t36's
  small_unfloor fired 0 times (address peaks are big: query addresses are reused by many primitives).
- Box identity (occlusion.cpp MakeBox ~497-534): `shape` = FNV of the top 16 bits of each AABB extent (about 1 %),
  and BoxFindLocked (~720) looks only in the set `shape & (kBoxSets-1)` for the same shape within `reach`.
  A light on a moving / turning mesh (the robot) changes its world AABB extents by more than 1 % from frame to frame,
  so its box gets a new shape -> no stored count (state 2) -> address count floored at stale_min 1 -> the flare shows.

## Fix: fuzzy lookup on a miss (live cvar)
`lp3_renut_occlusion_box_fuzzy_pixels` (int, default 256, range 0..1000000, live: atomic mirror + RegisterChangeCallback,
same pattern as lp3_renut_occlusion_box_lag_pixels). 0 = off.
- In Answer(), box_state 2 branch (guest box, `BoxFindLocked` returned null), when the cvar is > 0: call a new
  `BoxFindFuzzyLocked(r.box, max_age_frames = BoxLagFrames())` that scans ALL g_box_counts (512 x 8) for a used entry with
  - age `g_frames - e.frame <= max_age` ,
  - reach ratio within [0.67, 1.5] (`e.reach / box.reach`),
  - centre distance <= max(e.reach, box.reach),
  - `e.peak <= cvar` (the box's OWN largest count: flare-sized; meshes keep today's behaviour),
  and returns the nearest centre.
- If found: treat exactly like a lagged own-box hit (have = true, last = e->answer, last_frame = e->frame,
  box_lag = true, box_state = 5 "fuzzy hit"), so the answer is unfloored, no wait. Count it in the box hits for the
  existing census, plus new counters below.
- Nothing else changes (state 4, waits, fallbacks, stores). Stores keep using the exact shape, so the next frame's box
  gets its own entry from its real count.
- Cost: at most ~1000 misses / 10 s x 4096 entries: negligible; keep the scan simple.

## Census
Append to the `10 s box lag` line: `; fuzzy (lp3_renut_occlusion_box_fuzzy_pixels N) tried T, found F, of them 0 Z`.
Count `lifted` for box_state 5 nowhere (it is unfloored by construction).

## Bench
tools/lp3_bench.toml test 12 "BOX FUZZY 0 / 256 / ANY" (steps 0, 256, 1000000), shape of test 11; add the cvar to the
integer whitelist in lp3_bench_impl.h next to the t36 one.

## Expected
`still lifted: box miss` drops a lot (it was 40-990 per 10 s); streaks over the player from the robot's lights gone;
no objects vanishing (meshes, peak > 256, excluded); fps same.
