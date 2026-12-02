# t52: broken checkpoint "ic2_start" (death-reload loop)

Diagnosis only. No code, saves or SD were changed. Date 2026-11-29.

## Facts established

| # | Fact | Source |
|---|------|--------|
| F1 | Only one checkpoint written in t52: `create 'SaveSlot0'` 20:57:46.893, closed 20:57:47.064, SPCheckpoint0.sav 346496 B. Mode 2 wiped the old SaveSlot0 ("Proteger Laroche") first: mount shows 0 entries, then the full file was written. | lp3_001.log l.2332-2338 |
| F2 | The file on the SD is complete. Header v14, cp `ic2_start`, map `ic2_a1_p`, player location (29536.0, 60843.5, 7091.1), 10 streaming entries (ic2_a1_e01..e04, d01, s01, fx01, fx02, fx_endstorm loaded+visible, ic2_a2_d01 off), 436 actor records, and the same end-of-file trailer as the good slot. Actors from the streamed sublevels are present (280 LPDestructibleNesting in e03, 33 in e04, triggers and Main_Sequence in d01, s01, fx01). | parser scripts in scratchpad (parse_cp.py, ctrl.py) |
| F3 | Structurally it matches the good saves. The controller record holds 2 LPPlayerPawnContent blocks in every save: current pawn + stored pawn, with the stored one's Base set to nph_a1_podride_d00.LPSkeletalMeshActor_0 in ALL saves. In ic2_start both blocks sit at the same spot (z 7091.1 / 7094.6). That is the same pattern as the good map-start save "First" (nphw: 7462.1 / 7462.0), so the player location is the map entry point, not a garbage value. | ctrl.py output |
| F4 | The death reloads do NOT read the save file. Loops at 21:03:51, 21:04:20, 21:04:56, 21:05:23, 21:05:55 (LoadingMovie.bik + LS_IceCave_2.bik each time) have no `[save] open`/mount. They restore the in-memory checkpoint. Slots are opened only for the pause-menu list (21:05:17) and for the user's manual load of SaveSlot1 (21:06:4x, which worked: LS_Fuel_Depot). | log grep |
| F5 | Map entry: LS_IceCave_2.bik opened 20:57:11; the checkpoint was serialized 35 s later in the 8 fps window. The game then ran ~6 min in ic2 (20:58-21:03:50) with no reload, so the first entry from that same point played normally. | log |
| F6 | Video 21:05:17-47: pause, "Carregar ultimo jogo salvo", loading screen. Then the camera tumbles past cave rock faces with big flat polygons; subtitle "Ahh-!!"; the objective-marker distance changes 771 -> 1062 -> 634; "OBJETIVO ATIVADO: Encontrar o posto de Energia T"; then black and the next reload. The player falls through or out of the cave right after spawning. | frames in scratchpad\frames (tail.png, death.png) |
| F7 | Earlier builds (t50, t51b) wrote 9 checkpoints. Those were in nph/hangar/fd hub maps, where the floor is in the persistent level, and they loaded fine. t52 is the first checkpoint in a map whose walkable geometry lives in streamed sublevels (ic2_a1_e0x). | log grep `[save] create`, saves/ |

## Hypotheses

| Hyp. | Evidence for | Evidence against | Verdict |
|---|---|---|---|
| (b) FS bug truncates/corrupts the write (dispositions, offsets, async completion, 0xc0000035) | none specific | Sizes match, the trailer is intact and the structure parses (F1, F2). The loop restores from MEMORY, not from the file (F4), so the bytes on disk cannot cause it. The `NtCreateFile 'SaveSlot0:\' -> 0xc0000035` is opening the root dir with a create disposition (OBJECT_NAME_COLLISION, harmless). It also happens for `D:\` and in older sessions whose saves loaded. ContentManager::CreateContent (sdk/src/system/xam/content_manager.cpp:464) is fine. | Rejected |
| (c) Recompiler/codegen bug in the serializer | none | The data is well-formed, floats are sane and identical in layout to good saves; the same serializer wrote 9 good checkpoints | Unlikely |
| (a1) Save-time: checkpoint captured mid-streaming, so actors or kismet state are missing | It was written during the 8 fps load window (F5) | The sublevel actors and kismet Main_Sequence ARE in the save (F2). The streaming flags are set. The pawn is at the entry point (F3). | Unlikely as the main cause. A partial form is possible: kismet state captured ahead of or behind the pawn (see a3). |
| (a2) Load-time race: on checkpoint restore the pawn is placed and simulated before the ic2_a1_e0x collision sublevels finish streaming in (port IO/decompression much slower than the 360), so he falls through the cave and dies, and the in-memory reload repeats it | F4+F6: the fall happens right after every restore. F7: first checkpoint whose floor is in streamed sublevels. On the first entry the transition load (blocking, behind the Bink loading movie) worked (F5). The view of flat backfaced cave polygons fits a camera below/outside the geometry. It also explains the earlier "kill N creatures" bug: if the restore runs before sublevel actors (spawners, counters in d0x kismet) exist, their saved state is not applied or is applied out of order, so the objective can never complete. Restarting the mission (no checkpoint restore) works. | Not proven: the log does not record package/sublevel load times, and we have no 360 timing reference | **Most likely** |
| (a3) Checkpoint snapshot taken late (deferred until loading is idle), so world/kismet state is "after intro" while the pawn is at the start | Would also explain the mission bug | Pawn location equals the entry point (F3). No evidence of a deferral. | Possible, secondary. The test below separates it from a2. |
| (d) The original game's own bug | LP3 does have checkpoint quirks (2 slots) | No public report of an ic2 loop found; console players would hit it at a chapter start | Unlikely. Treat as port timing until the test says otherwise |
| Port gameplay changes: occlusion answers, GSystemSettings cuts | Occlusion `real`, min 0, makes the game cull on a real 0 | UE3 occlusion and LastRenderTime only drive rendering, anim and particle ticking, not collision or kismet saves. DetailMode is left at the game's value (`lp3_ue3_detail_mode -1`), so no collision primitive is removed. ParticleLODBias, SkeletalMeshLODBias and decals are visual. | Rejected for this bug |

## Most likely cause

The checkpoint is correct. The bug is in RESTORING it on a map whose ground is in streaming sublevels. LP3's checkpoint load re-applies the saved streaming list and places the pawn without waiting until those levels are loaded and visible. On the 360, IO finishes inside the time the game allows. On the port it does not: async reads are slower and the game runs at 8 fps during the load. So the pawn spawns over empty space and dies, and the death reload restores the same in-memory checkpoint again. The older slot works because the fd hub keeps its terrain in the persistent level.

## Proposed fix (after the test confirms)

1. Find where the port answers the guest's async package reads and streaming status: the NtReadFile/XOVERLAPPED path in the SDK and the lp3 IO layer in app/src. The game uses its `IsAsyncLoading`/streaming-pending check to decide when the restore may proceed. Make sure an async read is never reported complete before its data is in guest memory, and that streaming requests stay "pending" until they are done.
2. If the IO already reports honestly, add a port hook at the SPCheckpoint restore, around the guest function that applies the saved pawn transform (find it by the `SPEngine.SPCheckpoint` class strings and the code that reads the location after the streaming list). Before the pawn is placed, run the engine's FlushLevelStreaming / block until the levels in the saved list are loaded and visible. This makes it a blocking load, as the 360 timing effectively gives.
3. Do not touch the content manager/FS code. It is not the cause.

## Console test (2-3 steps)

1. Load SaveSlot1 (LarocheHuntersDead) and walk into the ice cave until "ic2_start" is saved (the log shows `create`). Play 20-30 s.
2. Pause, then "Carregar ultimo jogo salvo". After the loading screen, do not touch the stick for 10 s.
   - Falls/loops again: the restore is bad every time. If it falls before the cave geometry appears (flat or missing walls in the first second), that is a2.
   - Loads fine: the first checkpoint is fine and the t52 one was a one-off (a3/d). Then repeat after dying normally.
3. (Optional, separates a2 from a3) Same as step 2 but from the main menu: Continue after a full restart, which is a cold load. If the cold load works and the in-game reload loops, the restore races streaming (a2).

Logs: keep log on for this test; capture a video of the first 10 s after the load.

## Minor: one old frame when pressing START

No obvious lead was found in this pass. It is likely the pause-menu scene capture or resolve showing the previously resolved surface for one frame (renut resolve memo / "texture slots answered by the slot's last"). Check that separately in the resolve-copy logic.
