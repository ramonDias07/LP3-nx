# t53: checkpoint restore does not re-arm the fight ("kill them all, nothing advances")

Read-only diagnosis. No source, build, save or SD was changed. Date 2026-11-30.
Scripts (scratchpad, not kept): `lzo.py` (UE3 chunk + LZO1X unpack), `strs2.py`, `objdiff.py`, `hdr.py`.

## 1. What the test really contains

| # | Fact | Proof |
|---|------|-------|
| P1 | **The port wrote no checkpoint in t53.** Neither log has a `[save] create`, and every `XamContentCreate` is mode 3 (open existing). The save taken off the SD (`logs-teste53-sd/save-sd`) is byte-identical to `trabalho/saves/save-usuario-20261129-1110`: md5 matches for both `SPCheckpoint0.sav` (63d96d13..., 217ffc4e...) and both `Description` files. | grep of both logs, md5sum |
| P2 | The two sessions used **different saves**. Session 1 (lp3_001) used the "teste 1" save (`save-testes-20261128-1930`, BishopsWake, slot sizes 172842/261600). Session 2 (lp3_002) used the **user's own save** (`save-usuario-20261129-1110`, WhiteCanyonJunction, 212351/220652). The `renut` folders were swapped on the SD between 01:12 and 01:23. The teste-1 folder as it was after session 1 was **not pulled**. | `[save] open` sizes and display names in each log |
| P3 | ESTADO line 539 says "save de teste 1". The user's own words ("the save active now, an older progress of mine") and P1/P2 point to session 2 and the user's save. Both sessions show the same symptom class. | log + report |
| P4 | Neither log has an "out of focus" line, so each session's last ~1 s (the writer flushes once a second) is lost. Session 1 ends at 01:12:51 (last print 01:12:49). Session 2 ends at 01:29:35 (last video 01:29:19). Nothing points to a longer missing stretch. | `sdk/src/core/logging.cpp` WriterFileSink, `windowed_app_context_switch.cpp` |
| P5 | Every checkpoint file is intact. After the header, the body is UE3 compressed chunks (tag 0x9E2A83C1, 128 KB blocks, LZO1X). All six files unpack to exactly the sizes the chunks declare: 0.75-1.38 MB of serialized Kismet and actor state. | `lzo.py` on bw0, bw1, us0, us1, t2l1, ic2 |

## 2. Timeline

| Time | Session | Event | Kind |
|------|---------|-------|------|
| 01:08:37 | 1 (teste 1) | open SaveSlot1 "Vigília do Bispo - Sobreviver" (cp `PodRide_Survive`), LS_NPH_West 01:08:43 | main-menu load (file read) |
| 01:09:39-01:10:09 | 1 | video: cave fight with Laroche | play |
| 01:10:43 | 1 | slots listed (pause menu) | - |
| 01:10:49 | 1 | LoadingMovie + LS_NPH_West, **no file open** | in-memory reload ("load last save" or death), same as t52 F4 |
| 01:11:50-01:12:49 | 1 | video + 3 prints: still fighting akrids in the same cave | stuck in the fight |
| 01:24:01 | 2 (user save) | open SaveSlot1 "Estreito da Garganta Branca - Proteger Laroche" (cp `PreLarDongoCheckpoint`), LS_Fuel_Depot | main-menu load |
| 01:26:29-01:26:47 | 2 | pause list, LoadingMovie, then the main-menu slot probe (SaveSlot2 none) | quit to main menu |
| 01:26:57 | 2 | open **SaveSlot0** "Vasculhar o Estreito" (checkpoint with an empty name) | main-menu load of the older slot |
| 01:27:28-01:27:39 | 2 | pause, quit to main menu (only 26 s played) | - |
| 01:27:45 | 2 | open SaveSlot1 (PreLarDongo) again | main-menu load |
| 01:28:49-01:29:19 | 2 | video: Fuel Depot at night, "shoot the akrids' orange cores" tip, fighting | stuck in the fight |

No checkpoint was written in either session (P1). The run where the user said "it advances" (older checkpoint, played straight) is **not in these logs**: the slot0 run lasted only 26 s. That claim comes from earlier play. The t52/teste-2 lineage backs it: `LarocheHuntersDead` (t2l1) was written from the same encounter with the same 46-minute playtime as the user's `PreLarDongoCheckpoint`.

The "checkpoint reachable from the main menu" is not a different kind of load. The main menu loads **either** slot, and in session 2 it loaded the newest one (slot1) twice. The one that works is the **older** slot (here slot0, unnamed / "Vasculhar"; in teste 1 slot0 `First`).

## 3. Checkpoints compared

| File | Slot / name | Map | Playtime | Fight sublevel in its streaming list | Works? |
|---|---|---|---|---|---|
| bw0 | teste1 slot0 `First` | nphw_a1_p | 5 min | nph_a1_podride_d03 **off** (streams in during play) | yes (user) |
| bw1 | teste1 slot1 `PodRide_Survive` | nphw_a1_p | 7 min | podride_d00 + **d03 loaded+visible** | **no** |
| us0 | user slot0 `` (empty name) | fd_a1_p | 43 min | fd_a1_ic2tran_d00/d01 on, larocherig_d00 on | yes (user) |
| us1 | user slot1 `PreLarDongoCheckpoint` | fd_a1_p | 46 min | fd_a1_ic2tran_d00/d01 on | **no** |
| t2l1 | teste2 slot1 `LarocheHuntersDead` | fd_a1_p | 46 min | same | yes (t52) |
| ic2 | t52 slot0 `ic2_start` | ic2_a1_p | 48 min | ic2_a1_e0x/d01 on | **no** (fall loop) |

What the bad ones have in common (proven by the unpacked Kismet):

| Checkpoint | `LPSeqEvent_CheckpointLoaded` nodes carrying that name | Where the fight lives |
|---|---|---|
| PodRide_Survive | persistent `Sequence_28.1_S2_Objectives` _5, _11, `Sequence_28` _1; **streamed** `nph_a1_podride_d00 Main_Sequence` _0, _5 | **streamed** `nph_a1_podride_d03 Main_Sequence.Sepia_Fight` (8 `LPSeqAct_AIWave`, AndGates, Death events, `LPAIWaveEndCondition_AllKilled`) |
| PreLarDongoCheckpoint | persistent `CheckPoints` _0, _2, _3; **streamed** `fd_a1_ic2tran_d00 Main_Sequence.Larouche` _1, _2, _3; **streamed** `fd_a1_ic2tran_d01` _4 | **streamed** `fd_a1_ic2tran_d00 ...Larouche` (AIWave_2/3/10/17, Gates, AISetTargets) |

So resuming these fights depends on Kismet that sits in **streamed sublevels**: the `CheckpointLoaded` nodes there re-arm the waves and the objective. A checkpoint taken before the fight (bw0, us0) does not need that. Normal Touch/RemoteEvent triggers start the fight while you play, which is why "older checkpoint, play straight, it advances after 2 mini-bosses" works.

P6 (us0 -> us1, `objdiff.py`): at the moment us1 was serialized, the Larouche encounter was already **partly run**. `LPSeqAct_Delay_3/4/8/30` hold activation times 91.8 s to 105.5 s (end 120.5 s); in us0 they are empty. `SeqVar_ObjectList_1` holds 5 entries and `_3` holds 3, all `None` (refs to spawned pawns that are not saved); us0 has 0. `AISetTargets_0/6` and `AISetDefendZone_1/3` are flipped, and `Gate_0/1` records changed. The checkpoint is therefore not a clean "before the fight" snapshot. Whether the 360 takes it at the same Kismet moment is unknown, because there is no 360 save to compare.

## 4. Port-side candidates checked

| Candidate | Finding | Verdict |
|---|---|---|
| Write corruption, truncation, partial or async write | No write at all in t53 (P1). All files unpack cleanly (P5). In t52 the write was full. | **Rejected** |
| Slot rotation / naming (SaveSlot0/1, Description) | The game picks the slot; the port only opens or creates by name. Mode 3 opens everywhere in t53. | Rejected |
| XamContentCreate emulation (`sdk/src/kernel/xam/xam_content.cpp:120-251`) | Dispositions are correct (mode 2 closes, deletes and creates; mode 3 opens). | Not involved |
| NtReadFile "complete before data" (`sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp:607`) | All reads are **synchronous** (`if (true \|\| ...)`). The data is in guest memory before status, event or APC. A read cannot be reported done early. | Rejected as "early completion". Reads are still slow, which only stretches load time (see H1). |
| Time/delta clamp | No delta or time-dilation hook in `app/src`. Delays store absolute WorldTime, which is game logic. | Not port-specific |
| Sublevel streaming race at restore | Matches the pattern in section 3 and t52 (a2). The port has no hook around checkpoint restore or streaming. | **Leading** (H1) |

## 5. Write or restore?

| Question | Answer | Status |
|---|---|---|
| Is the newest file corrupt? | No. Complete, unpacks cleanly, same structure as the good ones. | Proven |
| Does any load of it fail? | Both a main-menu load (01:24, 01:27:45) and an in-memory reload (session 1, 01:10:49) left the user stuck. | Proven by the user's report + log (we cannot see the objective in the log) |
| So where is it broken? | In what the **restore** does with a checkpoint whose resume logic lives in streamed sublevels, or in **what was snapshotted** (a fight half-run, P6). Not in the bytes on disk. | Inferred |

## 6. Hypotheses, ranked

| Rank | Hypothesis | For | Against / unknown | Confidence |
|---|---|---|---|---|
| H1 | **Restore ordering race.** The restore applies the saved streaming list and broadcasts `CheckpointLoaded` while the fight sublevels (podride_d00/d03, ic2tran_d00/d01) are not yet loaded or initialized on the port. Their CheckpointLoaded nodes never fire, so the waves, AndGates and `AdjustQuestObjectiveProgress` are never re-armed, and killing what is there completes nothing. On the 360, IO finishes inside the game's window. | Explains all three bad saves, including the t52 fall (same race, ground in sublevels). It explains why the older checkpoint works: its fight starts via Touch triggers after streaming. It fits both cold and in-memory loads, since both go through the loading movie. | Not measured: the port does not log level-visible or event-fire times. | **~55 %** |
| H2 | **Snapshot taken mid-encounter.** The checkpoint is serialized after part of the fight already ran (P6). The spawned pawns are saved as `None`, so after restore the counters (ObjectList, AIWave spawned/killed, AndGate inputs) can never be satisfied. The port could make this worse because the snapshot happens in a slow frame or IO window (t52: ic2_start was written 35 s after map entry, at 8 fps). | P6 is real data. | It could be the original design ("PreLarDongo" = after the hunters, before the Dongo). There is no 360 reference. | ~25 % |
| H3 | Original game bug (would also happen on the 360) | LP3 is known for checkpoint quirks | Not reported for these spots | ~10 % |
| H4 | File IO / codegen corruption | none | P1, P5, t52 | <5 % |

H1 and H2 can both hold. H2 only becomes fatal if the restore does not re-run the encounter from its CheckpointLoaded entry, which is H1's mechanism.

## 7. Fix recipe (after the test below separates H1/H2)

1. **Instrument first** (one log-only build, no behavior change). In `app/src` add a mid-asm or function hook (same style as the other lp3 guest hooks) on:
   - the native that fires `LPSeqEvent_CheckpointLoaded`. Find it from the `LPSeqEvent_CheckpointLoaded` / `CheckpointName` name entries and their UFunction/native table in the XEX, or from the code that reads the cp name after `SPEngine.SPCheckpoint`. Log `[cp] CheckpointLoaded '<name>' fired, levels visible: <n>/<listed>`.
   - `ULevelStreaming` visibility change (the function that sets bIsVisible / adds the level to the world). Log `[stream] <package> visible at <t>`.
   This proves H1 if any CheckpointLoaded fires before `fd_a1_ic2tran_d00` / `nph_a1_podride_d00` becomes visible.
2. **Fix for H1** (port-side, guest hook). In the checkpoint-apply path, right after the saved streaming list is applied and **before** the CheckpointLoaded broadcast, call the guest's blocking flush, the UE3 equivalent of `GWorld->FlushLevelStreaming()` / `BlockTillLevelStreamingCompleted`. Find it by the "FlushLevelStreaming" / "BlockTillLevelStreamingCompleted" strings or by its call from `UGameViewportClient`/seamless travel. That way every listed level is loaded and visible first, which is what the 360's IO speed gives for free. Fallback if the flush cannot be located: defer the broadcast (re-queue the hook) until every level in the saved list reports visible.
   A cheaper lever to try first in the toml: raise UE3's streaming budget during loads (`[Engine.Engine]`/`[Engine.StreamingMovies]` style keys such as AsyncIOBandwidthLimit and LevelStreaming time limits, if the game reads them). This is a mitigation, not a guarantee.
3. **For H2** (only if the test says the restore re-arms correctly yet the fight still freezes): delay nothing in the save path; instead make the snapshot happen in the same frame as the `LPSeqAct_Checkpoint` activation. That means checking whether the port defers `SPCheckpoint` serialization (async save task or completion through `CompleteOverlappedDeferred`). Today the content create runs deferred (`xam_content.cpp:248`). If the game waits on that overlapped before serializing, Kismet keeps ticking during the wait. A test build could complete XamContentCreate immediately (`CompleteOverlappedImmediate`) for save content to shrink that window.
4. Do not touch `content_manager.cpp` or the NtReadFile path: they are not the cause.

User workaround now: load the **older** slot from the main menu and play through the fight without dying. Once it advances, the game writes a fresh checkpoint.

## 8. Console test (3 steps, user's save, logs on)

1. Main menu, load **Proteger Laroche** (slot1). Kill the first group. Stuck? (Expected: yes.)
2. Without leaving the map, die on purpose or use pause > "Carregar último jogo salvo". This is an in-memory restore with the fight sublevels already resident. Kill the group again. **It advances -> H1** (cold-restore race). **Still stuck -> H2/H3** (snapshot content).
3. Main menu, load **Vasculhar** (slot0), play straight through to the next checkpoint (the log should show `[save] create`). Pull that new save: a port-written PreLarDongo/LarocheHuntersDead from a clean run, to diff against us1 with `objdiff.py`.

Also pull the renamed teste-1 folder from the SD (the `renut` used in session 1) to see whether session 1 wrote anything.

## t53b: new console test (02:36-02:45, same NRO, user's save)

Correction to section 8 step 2: the in-memory reload is **not** "sublevels already resident" (see below).

### Timeline (logs-teste53b/logs/lp3_001.log)

| Time | Event | Kind |
|------|-------|------|
| 02:36:48 | open SaveSlot1 (PreLarDongoCheckpoint), LS_Fuel_Depot 02:36:54 | main-menu load -> stuck (user) |
| 02:38:19-02:38:28 | slots listed, LoadingMovie, LS_Fuel_Depot, **no file open** | in-memory reload of slot1 |
| 02:39:54-02:40:03 | quit to main menu (SaveSlot2 probe) | - |
| 02:40:10 | open **SaveSlot0** (unnamed / "Vasculhar"), LS_Fuel_Depot 02:40:14 | main-menu load, older slot |
| 02:42:30.603-.724 | `create 'SaveSlot0'` mode 2, header written, closed: SPCheckpoint0.sav 221357 B | **new checkpoint written**, 136 s into fresh play |
| 02:43:38 | LoadingMovie, cooked packages reopened (`[LP3 io]` 58-77 opened), 16 host threads released, LS_Fuel_Depot 02:43:44 | **death reload = full map reload** |
| 02:45:33 | album video | stuck again (user) |

The death reload plays the loading movie, reopens the cooked packages and plays the map's loading movie: the same full-load path as a main-menu load. So t53b does **not** weaken the "restore races streaming" mechanism, because every restore goes through it.

### The new checkpoint (n0 = logs-teste53b SaveSlot0)

| Check | Result |
|---|---|
| Name / map | `PreLarDongoCheckpoint`, fd_a1_p, Description "Proteger Laroche", 45 min |
| Player transform in the header | **bit-identical** to us1 (46A3FDAB 47EDB3D9 45CB6642): a fixed spawn point |
| Streaming list | identical to us1 (ic2tran_d00/d01, e00-e02 loaded+visible, larocherig_d00 off) |
| Unpacks cleanly (LZO chunks) | yes |
| Kismet diff n0 vs us1 (`objdiff.py`, 22 keys) | **Same shape.** Only absolute world times differ: Larouche Delay_3/4/8/30/22, d01 Delay_0/4, s01 Delay_3/40, ForceGarbageCollection, CameraFade, plus small AIWave_17/AIWave_3 fields and the dup-attached Death/TakeDamage events. In both, Delay_22 started 1.0 s before the save (us1 175.2 s, n0 120.85 s). |
| n0 vs old slot0 (us0) | same as us0 -> us1 in section 3: the Larouche fight has already run its intro (Delays, ObjectLists, AISetTargets) |

**Proven:** the port writes this checkpoint at the **same Kismet moment** every time, whether from fresh play (n0) or from the user's older play (us1). Its content is deterministic and, apart from timestamps, the same as the earlier one. This rejects "the port snapshots late or at a random moment" (H2 as a port timing bug) and "the file is bad".

### Re-ranked

| Rank | Hypothesis | Change vs t53 | Confidence |
|---|---|---|---|
| H1 | **Restore path, port-side timing.** Every restore (menu or death) is a full map load. During it, `USPEngine::LoadCheckpoint` applies the records, and the `CheckpointLoaded` Kismet events fire while fd_a1_ic2tran_d00/d01 are not yet loaded or initialized. Those sublevels hold the Larouche waves and their CheckpointLoaded nodes, so the waves are never re-armed and the objective never completes. Fresh play from the older slot works because the fight starts from Touch triggers after streaming. | up: the save is shown to be deterministic and correct, which leaves the restore | **~65 %** |
| H1b | The restored Kismet keeps **absolute WorldTime** values (Delay ends ~120-175 s) and compares them with a new world clock that restarts near 0, so the fight's latent Delays hang until the clock catches up. | new, untested; weak, because the user waited more than 2 min | ~10 % |
| H3 | Original game bug (same on the 360) | slightly down: a death at Laroche would be a very common report | ~15 % |
| H2 | Port snapshots at the wrong moment | **rejected** by n0 == us1 | <5 % |
| H4 | File/IO corruption | rejected | <2 % |

H1 is still **not proven**: no log line orders "events fired" against "sublevel loaded". The next build must be the log-only one below.

### Guest anchors (`out/renut_image.bin`, UnrealScript native tables around 0x836AA0B0 / 0x8369D860)

| Native (name string address) | Function | Use |
|---|---|---|
| `USPEngineexecLoadCheckpoint` (0x821623A4) | **sub_82CB1F30** | start/end of the checkpoint restore |
| `USPEngineexecSaveCheckpoint` (0x82162388) | sub_82CA6778 | save time (for comparison) |
| `USPEngineexecFindCheckpointData` (0x82162368) | sub_82CB1E10 | - |
| `APlayerControllerexecClientFlushLevelStreaming` (0x8209B688) | **sub_82714930** | the guest's own blocking "flush level streaming" (fix candidate) |
| UTF-16 names in the same system: `PreLoadCheckpoint`, `PostLoadCheckpoint`, `ApplyCheckpointRecord`, `CreateCheckpointRecord`, `ClientSetBlockOnAsyncLoading`, `AsyncIOBandwidthLimit` | - | script events / config keys |

The table pairs are {name ptr, function ptr}. sub_82CB1F30 and sub_82714930 are declared in `app/generated/renut_funcs.h` (lines 37343, 15368), so they can be hooked with the pattern in `app/src/native/banjo_d3d_hooks.cpp:165-190`: `REX_EXTERN(__imp__sub_X); REX_HOOK_RAW(sub_X) { ...; __imp__sub_X(ctx, base); ... }`.

### Step 1: log-only instrumentation build (Sonnet, small)

New file `app/src/native/lp3_checkpoint_trace.cpp`, added to the app sources in `app/CMakeLists.txt` next to `banjo_d3d_hooks.cpp`. Gate it with a new bool cvar `lp3_checkpoint_trace` (default **false**; turned on only in the test toml, and off again after the test):

1. `REX_HOOK_RAW(sub_82CB1F30)` (execLoadCheckpoint): log `[cp] LoadCheckpoint enter t=<ms> thread=<id>`, call `__imp__sub_82CB1F30(ctx, base)`, log `[cp] LoadCheckpoint leave t=<ms> (<dur> ms)`.
2. `REX_HOOK_RAW(sub_82CA6778)` (execSaveCheckpoint): the same enter/leave lines.
3. `REX_HOOK_RAW(sub_82714930)` (execClientFlushLevelStreaming): enter/leave lines, to see whether the game ever calls its own flush during a restore.
4. `sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp`, at the `rex::lp3diag::NoteOpened(target_path)` call (~line 540): while a flag is set (from hook 1 enter until 60 s after leave), log every opened path ending in `.xxx` as `[cp] open <package> t=<ms>`. Also log the last read time per package from `NoteRead` (~line 369) for names containing `ic2tran`. The log then shows whether `fd_a1_ic2tran_d00.xxx` and `_d01.xxx` are opened and read before or after LoadCheckpoint returns.
5. Log only: no behavior change, info level.

Console run: menu -> load slot1, wait 30 s, die once, wait 30 s. Reading:

| Log order | Means |
|---|---|
| `LoadCheckpoint leave` **before** the ic2tran_d00/d01 opens or final reads | H1 proven: records and events are applied before the fight sublevels exist |
| ic2tran_d00/d01 fully read **before** `LoadCheckpoint enter` | H1 false; go to H1b/H3 (next step: hook the Delay/AIWave natives) |
| `ClientFlushLevelStreaming` inside the restore | the game does block; check whether the flush returns early |

### Step 2: fix (only after step 1 shows H1)

In the same file, behind a cvar `lp3_checkpoint_flush` (default **true** once proven):
- Before the records and events are applied, wait until every streaming level in the checkpoint's list has finished loading. Two ways, in order:
  1. **Guest flush.** sub_82714930 is a script-native thunk `(this, FFrame&, Result)` that ends in a call to the world's flush (UE3 `UWorld::FlushLevelStreaming`). Read its recompiled body in `app/generated` (the renut_recomp*.cpp that defines `sub_82714930`) and take the inner callee and how it loads GWorld. Call that callee with GWorld as r3 from a hook. The right moment is inside sub_82CB1F30 after the streaming list is applied and before the records and events; if that point is inside the function, use a midasm hook at the call right after the streaming-list apply (address from the same disassembly). The simplest first try is to call the flush at **leave** of sub_82CB1F30, if step 1 shows that the events fire later (PostLoadCheckpoint) rather than inside it.
  2. **Port-side wait.** If the flush can't be isolated, delay the restore (keep the game loop running) until the step-1 IO tracking shows no pending `.xxx` reads for the listed packages. More work; only if (1) fails.
- Do not touch `content_manager.cpp`, `xam_content.cpp` or the NtReadFile path.

Console test after the fix (2 steps): (1) menu -> load Proteger Laroche (slot1) and kill the first group. It must advance and write the next checkpoint (`[save] create`). (2) Die once after that and replay; it must advance again.

## t55: the trace hooks never fired

Build t55 (commit 099b3b15; the log stamp reads `8a2a5a1a1c+changes`, i.e. a dirty tree on the parent, the same pattern as t53) hooked sub_82CB1F30, sub_82CA6778 and sub_82714930 in `app/src/renut_engine/guest_fibers.cpp`. `logs-teste55/logs/lp3_001.log` has 0 `[LP3 checkpoint]` lines. Slot0 (now the n0 PreLarDongo from t53b, "Proteger Laroche") was loaded from the menu at 04:18:42-45 (LS_Fuel_Depot 04:18:48). A second load followed at 04:22:21-35. No `[save] create` and no death.

### (1) Why the hooks did not fire

| Check | Result | Status |
|---|---|---|
| Native table pairing (name, function) | Dumped around 0x836AA088: every name pointer is followed by a code pointer (`7d8802a6` mflr prologues): `execCheckpointExists`->82CB1F40, **`execLoadCheckpoint`->82CB1F30**, `execSaveCheckpoint`->82CA6778, `execFindCheckpointData`->82CB1E10. Not off by one. | Proven |
| What sub_82CB1F30 is | A 4-instruction exec thunk: `lwz r11,24(r4); addi; stw` (Stack.Code++) then **`b 0x82CAF910`** (`renut_recomp.106.cpp:17454`). The real native **USPEngine::LoadCheckpoint is sub_82CAF910**. | Proven |
| Who calls sub_82CAF910 | Only two sites: the thunk above and **sub_82CB0708** (`renut_recomp.226.cpp:18916`, `bl 0x82caf910`), a native C++ caller in the USPEngine code range. | Proven (Grep of the generated tree) |
| Was the exec thunk reached? | Script natives are called indirectly, and the dispatch table (`renut_init.cpp:37361 { 0x82CB1F30, sub_82CB1F30 }`) points to the weak `sub_` symbol that the hook replaces. Zero lines therefore means **script never called execLoadCheckpoint**: the menu load goes through native code (sub_82CB0708 -> sub_82CAF910). The death reload, which reads no file, very likely does too. | Strongly inferred |
| Why hooking sub_82CAF910 needs one more step | Codegen calls `sub_X`, but `tools/direct_calls.py` (post-codegen) rewrites every call to a function **not named in app/sdk sources** into `__imp__sub_X(ctx, base)`, and those calls bypass `REX_HOOK_RAW(sub_X)`. Today `renut_recomp.226.cpp:18916` reads `__imp__sub_82CAF910(...)`. The Switch cross build does **not** re-run that step by itself (`app/CMakeLists.txt:174-183`: only when a generator target exists). | Proven |
| sub_82CA6778 (SaveCheckpoint) | No save happened in t55, so it says nothing. | n/a |

So the t55 hooks were on the right addresses but in the wrong layer: the script exec thunks, which this game does not use for the restore.

### (2) A reliable anchor

| Anchor | How | Covers |
|---|---|---|
| **sub_82CAF910** (native USPEngine::LoadCheckpoint) | `REX_HOOK_RAW(sub_82CAF910)` in the same `guest_fibers.cpp` block, then run `python tools/direct_calls.py --redo` (or `tools/post_codegen.py`) **by hand before the build**, so that `renut_recomp.226.cpp` calls `sub_82CAF910` again. Check with `direct_calls.py --check` and a Grep that line 18916 no longer reads `__imp__sub_82CAF910`. | menu load and (very likely) death reload |
| **sub_82CB0708** (its native caller) | same procedure | the outer step (map load or travel), for enter/leave timing |
| Guest call chain at the file open | Exists already: `RexGuestCallChains` (`sdk/src/system/xthread.cpp:1680`) walks every guest thread's back-chain (saved LR at back-8) for the stall dumps. Add a sibling `RexGuestCallChainCurrent(char*, size_t)` in the **same file** that walks only `XThread::GetCurrentThread()`. Call it at the `[save] open` log line and in the sub_82CAF910 hook. The chain shows the real caller layer. | menu loads only (the death reload reads no file) |

### (3) Passive enemies

The t55 video (04:21:58, 12 frames) shows large akrids standing around the player without attacking. In us1/n0 the Larouche sequence had already run `LPSeqAct_AISetTargets_0/6`, `AISetDefendZone_1/3` and `MakeAiAwareOf` before the save (section 3). The spawned pawns are not in the save (ObjectLists = `None`). The setup chain that gives the AI targets and zones is re-entered only through the `CheckpointLoaded` nodes in fd_a1_ic2tran_d00/d01. If those don't run after a restore, the AI has no target, does no damage, and the kill counters never complete. That is the **same failure seen from another side**: the fight's Kismet entry after a restore does not run. It fits H1 (or any cause that skips those CheckpointLoaded nodes). It does not fit a damage/AI codegen bug, which would also show in fresh play, and fresh play from the older slot works.

| Behaviour | t53/t53b | t55 |
|---|---|---|
| Objective after kills | never advances | not tested (no death) |
| Enemy AI after restore | not reported | passive, no damage |
| Common reading | the fight's restore entry (CheckpointLoaded -> AISetTargets/AIWave/objective) is skipped | same |

Ranking: H1 ~65 % (unchanged). H3, the original game's bug, ~15 % and weaker now, because passive AI after any reload would be an obvious 360 bug. H1b ~10 %.

### Revised recipe for t56 (Sonnet; no new .cpp files; logs in English; cvars default off)

1. In the t55 block of `app/src/renut_engine/guest_fibers.cpp`:
   - Add `REX_EXTERN(__imp__sub_82CAF910); REX_HOOK_RAW(sub_82CAF910)`. Give it the same enter/leave logging (`[LP3 checkpoint] LoadCheckpoint(native) enter/leave`) and `rex::lp3diag::CheckpointBegin/End` + `CheckpointPrintFiles`.
   - Move the optional `lp3_checkpoint_flush` block from the sub_82CB1F30 hook into this one, after the original returns.
   - Add the same enter/leave hook on `sub_82CB0708` (label `LoadCheckpoint caller`).
   - Keep the three t55 hooks; they are harmless.
   - With trace on, also log `RexGuestCallChainCurrent` once per new hook call.
2. `sdk/src/system/xthread.cpp`: add `extern "C" size_t RexGuestCallChainCurrent(char* out, size_t cap)`, a copy of `RexGuestCallChains` limited to `rex::system::XThread::GetCurrentThread()`. Declare it next to the existing extern (`app/src/lp3_diag.h:47` / `sdk/include/rex/diag/lp3_diag.h`).
3. `sdk/src/system/xam/content_manager.cpp`, at the `[save] open` log (log-only, no behavior change): when `lp3_checkpoint_trace` is on, print `[LP3 checkpoint] open chain:` + `RexGuestCallChainCurrent`.
4. **Before building:** `python tools/direct_calls.py --redo` (REXSDK_DIR = sdk). Then `--check` must exit 0, and a narrow Grep of `app/generated/renut_recomp.226.cpp` must show `sub_82CAF910(ctx, base)` without `__imp__` (same for the call sites of `sub_82CB0708`). Without this step the new hooks are dead code, as in t55. Put it in `tools/lp3_build_t56.ps1` before `lp3_build_queue.ps1`.
5. Test toml: `lp3_checkpoint_trace = true`, `lp3_checkpoint_flush = false`. Console: (a) menu -> Proteger Laroche, wait 30 s; (b) pause -> "Carregar último jogo salvo", wait 30 s. Two steps; no dying needed.
6. Reading:

| Log | Means | Next |
|---|---|---|
| `LoadCheckpoint(native) leave` comes before the fd_a1_ic2tran_d00/d01 `.xxx` opens/reads finish | H1 proven | t57: the same build with `lp3_checkpoint_flush = true`; check that the AI attacks and the objective advances |
| sub_82CAF910 fires, but the ic2tran packages were read before it | H1 false | hook the CheckpointLoaded activation (find the `LPSeqEvent_CheckpointLoaded` code from its name string) |
| sub_82CAF910 never fires either | the restore is elsewhere | the open-chain line at `[save] open` gives the real callers; hook those (again followed by direct_calls) |

After the test: set `lp3_checkpoint_trace` back to false in the user's toml (logs off by default).

## t56: the native restore is blocking and reads the fight sublevels inside itself

Build t56 (commit f6d34a30), trace on, flush off. `logs-teste56/logs/lp3_001.log`. The user loaded Proteger Laroche from the menu, waited 30 s, then used pause > "Carregar último jogo salvo" and waited 30 s.

### Restore timeline (times = s since start, as the trace prints them)

| Event | Menu load (04:42) | In-game reload (04:44) |
|---|---|---|
| `[save] open SaveSlot0` before the load | 04:42:56.018 | 04:44:02.298 (pause-menu list) |
| LoadingMovie | 04:42:56.124 | 04:44:05.331 |
| `LoadCheckpoint(native) enter` (sub_82CAF910) | 04:42:58.874 (t ~56.6 s) | 04:44:11.263 (t ~129 s) |
| file read inside it | `[save] open SaveSlot0` 04:42:58.886 | **none** (in-memory data) |
| FD_A1_IC2Tran_D00.xxx | opened 62.17 s, **last read 63.38 s** (422 reads, 13.2 MB) | re-read to **135.19 s** |
| FD_A1_IC2Tran_D01.xxx | opened 65.55 s, **last read 66.49 s** | re-read to **138.21 s** |
| ic2tran E00/E01/E02 | last reads 68.09 / 68.47 / 68.68 s | 139.81 / 140.18 / 140.37 s |
| other opens inside | FD_A1_P, GlobalLights, S01, Global_D00, IC2_CT_E00, LPPersistentVS_SF, pistol/shotgun content | - |
| `LoadCheckpoint(native) leave` | 04:43:14.208, **15334 ms** (t ~71.9 s) | 04:44:26.428, **15165 ms** (t ~144.3 s) |

### Findings

| # | Finding | Status |
|---|---|---|
| F1 | The native LoadCheckpoint (sub_82CAF910) is a **blocking** load of about 15 s. It loads the map and every listed streaming package itself. | Proven |
| F2 | The fight sublevels fd_a1_ic2tran_d00/d01 (and e00-e02) are **fully read 3-8 s before LoadCheckpoint returns**: the last read is 63.4/66.5 s against a return at ~71.9 s. The same holds for the reload: last reads 135-140 s, return ~144 s. By the table in step 6 of t55, **H1 as "the sublevel packages are not loaded before the restore finishes" is false** at the file level. | Proven |
| F3 | The in-game reload ("Carregar último jogo salvo") goes through **the same path**: same function, same 15 s blocking load, same packages re-read. The only difference is that no save file is read (it restores from memory). The menu load and the reload cannot differ in timing for this bug. | Proven |
| F4 | sub_82CB0708 is **not** a one-shot caller. It runs every frame (3561 enter/leave pairs, about every 33 ms) and is the engine tick that calls LoadCheckpoint when a load is pending. Its two long calls (15389/15221 ms) are the two restores. | Proven |
| F5 | Still open: **read** is not **added to the world / visible / Kismet initialized**. UE3 makes a loaded level visible (AddToWorld, sequence BeginPlay) in a later step, which can be time-sliced across frames. The trace cannot see when the ic2tran sequences become live, or when the CheckpointLoaded events fire relative to that. | Unknown |

### Why the guest call chains are useless

`RexGuestCallChainCurrent` walks from `XThread::thread_state()->context()->r1`. That is **not the live stack pointer** at the hook:
- LP3 runs its game code on XDK fibers that the port turns into host fibers (`guest_fibers.cpp`, sub_8330FE30). The XThread's saved context belongs to whatever was last switched out, not the running fiber. Every line shows the same few r1 values (7010F5B0, 7013F720, 7010AD00) whatever the caller is.
- The optimized codegen keeps r1 in a host local (`REX_R1_LOCAL`/`REX_R1_SYNC`), so the context copy can be stale even without fibers.
- The words read there are 00000000 and BEBEBEBE (unused stack fill), never 0x82xxxxxx return addresses.

To fix it, walk from the **hook's own** `ctx.r1` (the PPCContext passed to the `REX_HOOK_RAW` body) and read back-chain/LR from guest memory as `RexGuestCallChains` does. It is not needed for the next step.

### Re-ranked

| Rank | Hypothesis | Confidence |
|---|---|---|
| H1' | **Late make-visible.** The sublevels are read inside LoadCheckpoint, but they are made visible and their Kismet initialized after the CheckpointLoaded events have fired (port load timing stretches this). | ~40 % |
| H1b | Restored latent Delays keep absolute WorldTime ends (~120-175 s) and the fight chain hangs until the new world clock passes them | ~15 % |
| H5 | The CheckpointLoaded events fire but their name match fails (FString/FName compare), so **no** CheckpointLoaded node ever runs after any restore. That fits all three broken checkpoints and the passive AI. One lead to check: the port replaces some guest CRT string routines with host versions (`sdk/src/kernel/crt/string.cpp`; e.g. `native_wcscmp` compares big-endian UTF-16 values as host shorts, so equality is right but the order sign is not). No `rexcrt_` mapping was found in `app/renut_config.toml`, so they may be inactive for LP3. | ~15 % |
| H3 | Original game bug | ~15 % |
| H1 (packages not read before the restore ends) | **rejected** (F2) | <5 % |

### Next step: t57 = same NRO, toml only

Set `lp3_checkpoint_flush = true` (keep `lp3_checkpoint_trace = true`). After each native LoadCheckpoint returns, the guest's own streaming update runs with block-on-load. That makes every loaded level visible before the next game tick, i.e. before any script-side PostLoadCheckpoint / CheckpointLoaded that fires on a later tick. It costs nothing and directly tests H1'.

Console (2 steps):
1. Menu -> Proteger Laroche. Fight. Watch whether the akrids attack and whether killing the group advances (the log should show `[save] create` for the next checkpoint).
2. If still passive or stuck: stand still for 3 minutes, then fight again. This tests H1b: the saved Delay ends of ~175 s get passed.

| Log / behaviour | Means |
|---|---|
| `[LP3 checkpoint] flush after LoadCheckpoint: N ms (world XXXXXXXX, worldinfo XXXXXXXX)` once per restore | the flush ran |
| `... flush after LoadCheckpoint skipped: GWorld ..., worldinfo ...` | GWorld/WorldInfo pointer path wrong; fix the address (0x8375A274) before reading anything else |
| flush ran, enemies attack, `[save] create` after the kills | **H1' proven and fixed**: make `lp3_checkpoint_flush` default true (proven optimization rule) and do a release build |
| flush ran, still passive, but attacks start after the 3-minute wait | H1b: restored Delay times vs the new world clock |
| flush ran, still passive after 3 min | H1' and H1b out. Next build (t58): hook the CheckpointLoaded activation. Find the `LPSeqEvent_CheckpointLoaded` / `CheckpointName` code from the name strings in `out/renut_image.bin` and log whether it runs and with which names compared. That separates H5 from H3. |

After the test: `lp3_checkpoint_trace = false` again in the user's toml.

## t57: the flush is a no-op, still stuck

Same NRO as t56, `lp3_checkpoint_flush = true`. Log `logs-teste57/logs/lp3_001.log`. The user: "didn't fix it, same thing".

| Line | Evidence |
|---|---|
| 1419 / 1690 | `LoadCheckpoint(native) enter` 05:16:59.189, `leave (16265.2 ms)` 05:17:15.455 |
| 1691 | `flush after LoadCheckpoint: 0.0 ms (world 442D6600, worldinfo 441E8C40)`: pointers valid, nothing left to load or make visible |
| 1692-1696 | ic2tran D00/D01/E00-E02 last reads 55.1-60.3 s, all before the leave (~70 s) |
| 9843 / 9944 / 9945 | in-game reload: enter 05:18:32.267, leave 14493.5 ms, flush 0.0 ms again (world 473C3000) |
| end of log | ~05:19:01. The 3-minute wait (H1b) was **not** done: the longest stretch after any restore in t53-t57 is about 2.4 min. |

Also checked: the port's host CRT string replacements (`sdk/src/kernel/crt/string.cpp`) are **not active in LP3**. `app/config/renut_crt.toml` has an empty `[rexcrt]` table ("the SDK's native CRT is not used"), so the guest's own string compares run. The "port string compare" lead for H5 is dead.

### Re-ranked

| Rank | Hypothesis | Evidence | Confidence |
|---|---|---|---|
| H1b | **World-time.** Restored latent Kismet (Delays in the Larouche chain, e.g. Delay_22 start 175.2 s / n0 120.85 s, Delay_30 end 120.5 s) keeps absolute WorldTime. After a restore the world clock restarts. If WorldInfo TimeSeconds is not restored to the saved value, the AI-setup chain (AISetTargets, MakeAiAwareOf) waits until the new clock passes ~120-176 s, i.e. **2-3 min of play**. No test so far lasted that long. Fresh play needs no wait. | t53-t57 sessions all stopped <2.5 min after the restore; passive AI and objective both sit behind that chain | **~30 %** |
| H5 | The CheckpointLoaded events are checked but do not activate (name mismatch, bTest path, or a recompiler bug in the guest compare) | Fits all three broken checkpoints; no direct evidence | ~25 % |
| H3 | Original game bug | No public reports (coordinator's web search) | ~20 % |
| H1' | Levels made visible after the events fire | Weakened: the load is blocking and the flush found nothing pending (0.0 ms) | ~15 % |
| H1 | Packages unread | Rejected (t56) | <5 % |

### Cheapest tests first

| Test | Cost | Separates |
|---|---|---|
| **t58a (no build, same t56 NRO, flush back to false):** menu -> Proteger Laroche, **stand still 4 minutes** (no shooting), then fight | console only | If enemies start attacking or kills advance after the wait: **H1b**. Fix = restore TimeSeconds / rebase latent Delay times (see below). |
| H3 on a PC emulator: Xenia Canary with the same game files and the user's save (`renut/...` -> Xenia's `content/<profile>/43430830/00000001/SaveSlot0`, same layout and header). Load Proteger Laroche and fight | download Xenia (not in `usogeral`; **ask the user first**), ~30 min | Works on Xenia -> the bug is in the port (H1b/H5/H1'). Fails on Xenia too -> H3 or a game/console-level quirk. Xenia has its own bugs, so a failure there is weaker evidence than a success. |

### t58 build (only if t58a stays passive): trace the Kismet activations

Anchors (from `out/renut_image.bin`, native tables, {name ptr, function ptr} pairs; all declared in `app/generated/renut_funcs.h`):

| Native (name string) | Table entry | Function | Notes |
|---|---|---|---|
| `USequenceEventexecCheckActivate` (0x820982B4) | 0x8369E410 | **sub_8287DE68** | `renut_recomp.208.cpp:9932`. r3 = the event (this), r4 = FFrame, r5 = result (UBOOL). Inside: `lwz r10,432(r11); bctrl` with r3 = event, i.e. the **native virtual CheckActivate = vtable slot 432/4 = 108** |
| `USequenceexecFindSeqObjectsByClass` (0x82098430) | 0x8369E388 | **sub_828B1D18** | how script finds all CheckpointLoaded events (Gears pattern) |
| `ASPPlayerControllerexecAddToWorld` (0x8215C9AC) | 0x836AB508 | sub_82C968A0 | game-side "add level to world" request |
| `ASPPlayerControllerexecRemoveFromWorld` (0x8215C9D0) | 0x836AB500 | sub_82C96918 | |
| `(A/ASP)PlayerControllerexecClientUpdateLevelStreamingStatus` (0x8209B61C / 0x8215C7C8) | 0x8369D870 / 0x836AB550 | sub_827147E8 | level visibility status updates |
| `LPSeqEvent_CheckpointLoaded` | - | **no native** | the name is not in the XEX (pure UnrealScript class), so its activation goes through CheckActivate (script: exec thunk; C++: vtable slot 108) |

Implementation (Sonnet; in the t55/t56 block of `app/src/renut_engine/guest_fibers.cpp`; no new .cpp; English logs; gated by the existing `lp3_checkpoint_trace`, default false):

1. Keep a window: from `LoadCheckpoint(native) enter` until 180 s after its leave. Store `leave_time` and log every hit below with `dt=<ms since leave>` (negative = inside LoadCheckpoint). Cap at 600 lines per restore.
2. `REX_HOOK_RAW(sub_8287DE68)`: save `this = ctx.r3.u32` and `res = ctx.r5.u32`, call `__imp__sub_8287DE68(ctx, base)`, then log:
   `[LP3 checkpoint] CheckActivate obj=%08X vt108=%08X result=%u dt=%d strings: ...`
   - `vt108 = LoadU32(base, LoadU32(base, this) + 432)`: the native virtual, for a later hook. Print it once per distinct vtable.
   - `result = LoadU32(base, res)` if res is a valid pointer.
   - `strings`: a generic FString scan of the object. For `off` in 0x30..0x300 step 4, read `p = U32(this+off)`, `n = S32(this+off+4)`, `m = S32(this+off+8)`. If `CpPtr(p)`, `1 < n <= 128` and `n <= m <= 512`, read `n-1` big-endian UTF-16 chars at `p`. If all are 0x20-0x7E, print `+off:"text"`. Up to 4 strings. For a CheckpointLoaded event this prints its `ObjComment` ("Checkpoint Loaded (LP)") and its CheckpointName ("PreLarDongoCheckpoint").
3. `REX_HOOK_RAW(sub_828B1D18)`: enter/leave with dt, and the same FString scan on `ctx.r3` (the sequence).
4. `REX_HOOK_RAW(sub_82C968A0)`, `REX_HOOK_RAW(sub_82C96918)`, `REX_HOOK_RAW(sub_827147E8)`: one line each with dt, plus the FString scan of r3 (the PlayerController). For the level, print `r4`/`r5` raw (FName args) for now.
5. **Before the build:** `python tools/direct_calls.py --redo`, then `--check` exits 0. These five natives are reached through the script dispatch table, so the hooks would work anyway; run the step so no generated direct call bypasses them.
6. Console (2 steps): menu -> Proteger Laroche, wait 30 s, fight 30 s. Then pause -> "Carregar último jogo salvo", wait 30 s.

Reading:

| Log | Means | Next |
|---|---|---|
| `CheckActivate` lines with `"Checkpoint Loaded (LP)"` + `"PreLarDongoCheckpoint"`, `result=1` | the events fire and activate. H5 out. If they come at negative dt **before** any AddToWorld/streaming-status lines for ic2tran -> H1' | H1' fix: delay those activations (re-run CheckActivate for CheckpointLoaded events after the levels are visible) |
| same lines, `result=0` | the events are checked but refuse to activate: **H5** | t59: hook the native `vt108` function printed in the log and log its compare inputs |
| no CheckpointLoaded lines at all, other CheckActivate lines present | activation is native (C++ calls vtable 108 directly) | t59: hook the `vt108` address printed by this build (same direct_calls procedure) |
| no CheckActivate lines at all after a restore | Kismet events are not checked through this path | t59: hook the vt108 function directly |

### Fix sketch for H1b (if t58a shows the delayed wake-up)

Hook sub_82CAF910 (already hooked). After it returns, read the restored WorldInfo TimeSeconds and compare it with the latent Delay times. The cleanest fix is to restore `WorldInfo.TimeSeconds` / `RealTimeSeconds` to the saved value, which is what the original apparently relies on. Find the offsets from the WorldInfo record in the checkpoint and the WorldInfo pointer the flush code already reads (`*(*(*(GWorld+72)+52)+0)`). The cvar would be `lp3_checkpoint_time_restore`, default off until proven. The details depend on t58a.

After any test: `lp3_checkpoint_trace = false` and `lp3_checkpoint_flush = false` in the user's toml.

## Closed (2026-11-30): original game bug

The same broken save fails the same way on Xenia Canary 02d2cb5, and console players report it: after dying or reloading in the Save Laroche fight the akrids no longer land hits and the mission does not advance; it only passes when the fight is done in one go from the previous checkpoint. The t58 trace agreed (all six Checkpoint Loaded events for PreLarDongoCheckpoint activate after every AddToWorld). The t55-t58 hooks, cvars and scripts were reverted; nothing is fixed in the port. Lesson: search the web for the symptom in the original game before instrumenting.
