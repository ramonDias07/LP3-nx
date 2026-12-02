# t40: fuzzy box match medium tolerance + why-rejected census; flare run-end census

## Evidence (logs-teste39)
- t39's strict fuzzy (size 0.9-1.11x, centre <= 1/4 reach, <= 4 frames): tried 87,102, found 0. Box-miss lifts still
  14,834 in the session (lights showing for an instant while the camera turns). t37's loose match (0.67-1.5x, whole
  reach, <= 30 frames) found plenty but made a ceiling light shaft vanish (answered 0 for a visible thing).
- Flares: 5-6 half-res composites per frame in fights (`[LP3 flare half]` ends: draw ~900/10 s), ~1-1.6 ms. Which
  draws end the runs is unknown.

## A. Fuzzy, medium tolerance (occlusion.cpp BoxFindFuzzyLocked ~764)
- Age <= min(box_lag_frames, 8); reach ratio 0.8..1.25; centre distance <= 0.5 * max(reach). Keep newest-first,
  then nearest; keep peak <= cvar.
- Census of misses (only when the cvar is on): for each tried miss, scan once with LOOSE limits (age <= 30, ratio
  0.5..2, distance <= 1.0 * max reach, any peak) for the nearest-centre candidate; classify the try as:
  found (passed medium) / none even loose / nearest loose fails: peak / age / ratio / distance (first failing test in
  that order). Counters exchanged in LogCensus, appended to the `10 s box lag` line as
  `; fuzzy rejects: none loose N, peak P, age A, ratio R, distance D`.
  One extra full scan per miss is fine (misses are a few hundred per second at most); fold both scans into one loop.

## B. Flare run-end census (draw.cpp Lp3FlareHalfCheckDrawLocked ~3420)
- When a run is open and a non-flare draw ends it (kFlareEndDraw), record the ending draw's pixel shader hash (0 if
  none) in a small fixed table (16 entries, count per hash, overflow counted as "other"). Also note whether that
  draw's blend is additive ONE+ONE (read it the way the flare-half code already checks blend for its fallbacks;
  if not trivial, skip the blend part).
- In the `[LP3 flare half] 10 s` line append `; run ended by: <hash> <count> ...` for the top 5, then reset.

## Bench / scripts
- No new bench test. Scripts lp3_build/send/pull_t40.ps1 copied from t39 (package lp3-nx_teste40.nro, push tag
  teste39, pull teste40 / logs-teste40).
