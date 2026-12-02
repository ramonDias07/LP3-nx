# t41: draw what the game sends through D3DDevice_BeginIndexedVertices (the last invented occlusion answers)

## Evidence (logs-teste40fiel, faithful occlusion: stale off, wait 1 s, min 0, fuzzy 0)
- 92-97 % of answers real; every 10 s 144-784 answered `by the fallback: no host draw` = 1000 (invented VISIBLE).
- occlusion.cpp: kNoDraw at Issue(END) (~1269, g_queued == 0 and empty_zero off on the SD) or EndMarkLocked (~1090,
  ended.draws == 0). Host-side drops are all 0 in the log (flare fallback occlusion 0, cull-both 0, inert 0, no
  "DRAWS NOT DRAWN").
- Most likely: UE3 shadow-frustum queries (sub_82A42058, gen renut_recomp.145.cpp ~14265) draw via sub_82C14D88, which
  calls `__imp__sub_823E2548` = D3DDevice_BeginIndexedVertices (renut_recomp.89.cpp:16077, :16182). It is NOT hooked
  (only its End, sub_823E2A88, is: d3d/hooks/state.cpp:545), so the packet goes to the guest ring nobody reads: the
  host never draws it. Docs glow-silhouette-t16.md:171-175, gfx-images-t15.md:84 already note it.
  The 360 rasterises those volumes: real count, or 0 when hidden.

## Change
1. Hook sub_823E2548 (BeginIndexedVertices) the way `D3DDevice_BeginVertices_hook` (d3d/hooks/draw.cpp ~255) hooks
   BeginVertices: hand the guest scratch memory for vertices and indices (the same arena/approach BeginVertices uses),
   remember prim type, counts, index format, stride; at the matching End (sub_823E2A88 hook, state.cpp:545; or wherever
   BeginVertices' pending draw is flushed) queue the draw like `DrawIndexedVerticesUP_hook` (draw.cpp ~199-248:
   up_vertices / up_indices) so it reaches QueueCapture (NoteQueuedDraw + Lp3NoteQueryDrawLocked count it).
   Read the guest signature from the recompiled body of sub_823E2548 (find it with Grep in the generated folder) and
   mirror what BeginVertices does with its out-pointer(s). If the existing End hook already serves BeginVertices,
   extend it with an "indexed pending" branch instead of a second hook.
   Kill switch: cvar `lp3_renut_begin_indexed_vertices` (bool, default true; read at the hook; off = old behaviour,
   call the original).
2. occlusion.cpp: split kNoDraw into "game queued none" (Issue END, g_queued == 0) and "host recorded none"
   (EndMarkLocked); show both in the `10 s:` line (`no host draw` -> `game queued none A, host drew none B`).
3. A 10 s count of BeginIndexedVertices draws: total and inside an open query (in the occlusion 10 s line or the renut
   10 s line).
4. Keep lp3_renut_occlusion_empty_zero default (true). The SD toml will be set to true too: a query the game really
   sent nothing for answers 0 like the console.

## Bench / scripts
No bench test. Scripts lp3_build/send/pull_t41.ps1 from t40 (push tag teste40).

## Expected
`game queued none` and `host drew none` near 0; BeginIndexedVertices draws > 0 inside queries; shadows unchanged or
right; no crash in the shadow pass; fps same or better (hidden shadow volumes now culled by the game).
