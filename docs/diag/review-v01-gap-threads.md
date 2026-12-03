# v0.1 review, gap "threads and cores" (read-only, 2026-12-03)

Scope: how lp3-nx's host threads are spread over the Switch's cores (0-2 for the app, 3 shared with the system).
Sources: the code on branch renut-wip; `diagnostico\logs-teste61` (73 ten-second blocks) and
`diagnostico\logs-t61-boost` (23 blocks + 10 in `.prev`). Effective settings: REXCVAR default, then
`app/katamari_switch_defaults.toml` (compiled in), then `release-v0.1\lp3.toml`. The release toml sets no thread, core or
priority key, so the layout comes from the cvar defaults and the compiled-in toml.

Labels: **M** = measured on the console (log line quoted), **C** = read from code, **E** = estimate from M + C.
Horizon: a lower number runs first; only 0x3B is time-sliced (10 ms), other levels are cooperative.

## Table 1. Thread map

"low-fps" = blocks under 28.5 fps in teste61 (16 blocks). Loads are % of one core, from `rex_profile.log` thread lines.

| Thread | Created at (file:line) | Core / mask | Priority | Decided by | Measured load |
|---|---|---|---|---|---|
| main (UI), input poll | process main; placed by `RexSwitchInitSystemCore` sdk/src/core/threading_switch.cpp:604-635 | mask 0x7 (M) | 0x2C (M) | constant REX_SWITCH_PRIO_PRESENT; banjo_system_core=1 (default) strips core 3 | 0.8-0.9 % (M) |
| Main XThread (guest main) | XThread body sdk/src/system/xthread.cpp:536-563 (priority at :539) | 0x7, floating (M) | 0x3B (M) | `SwitchPriorityFor` xthread.cpp:413-425 (all guest = 0x3B); ignore_thread_affinities=true, ignore_thread_priorities=true (defaults); banjo_renut_core_layout=false | mean 56.8 %, max 94.9 %, low-fps 45.7 % (M, teste61); mean 47.7 %, max 83.9 % (M, t61-boost) |
| Guest workers XT@824B24E8#*, XT@830A2200#*, XT@824B2338#*, BinkAsy2, AK::EventManager, AK IO, TimerQueue | same as above (names from ssasr_thread_start_names, xthread.cpp:602-613) | 0x7 (M) | 0x3B (M) | same as above | XT@824B24E8 30.6 % (max 61.5), XT@830A2200 18.0 % (max 33.1), XT@824B2338 5.3 %, BinkAsy2 3.2 % (max 21.6), AK::EventManager 2.8 % (M, teste61) |
| XMA Decoder | XThread, xthread.cpp:543-546 moves it to core 3 only with banjo_system_core_xma | 0x7, floating (M) | 0x2B (M) | banjo_system_core_xma=false (default and compiled toml); name rule in SwitchPriorityFor | mean 6.3 %, max 17.9 % (M) |
| Audio Worker | XThread, xthread.cpp:543-546 | core 3, mask 0x8 (M) | 0x2B (M) | name rule; banjo_system_core=1 | 1.5-2.2 % (M) |
| Audio output (audout) | sdk/src/audio/switch/switch_audio_system.cpp:316; moved at :492 | core 3, mask 0x8 (M) | 0x2A (M) | constant kOutputThreadPriority 0x2B (:83) minus 1 | 0.9-1.3 % (M). It is also the only sampler of core 3's idle time (:499, every 100 ms) |
| Render thread | app/src/renut_engine/gpu/backend/render_thread.cpp:605; placed by `OnRenderThreadStart` banjo_renut_tuning.cpp:2703-2721 | core 1, mask 0x2 (M) | 0x2C (M) | kRenderThreadPriority (tuning.cpp:1049); banjo_ring_core=1 (me_native_system.cpp:417) | mean 15.4 %, max 66.3 %, low-fps 19.8 % (M, teste61); 22.8 %, max 35.1 % (M, t61-boost) |
| deko3d command stage | `Worker()` banjo_renut_record.cpp:219-225 | core 3, mask 0x8 (M) | 0x2E (M) | banjo_deko3d_command_stage=true (Switch default), _priority 0x2E (:52), polls every 200 us (:63) | 1.4-5.7 % (M, t61-boost) |
| uam shader compile thread | app/thirdparty/plume/plume_deko3d.cpp:1300; placed at :2178-2206 | core 2, mask 0x4 (M) | 0x3B (M; 0x3E asked, refused) | sasrt_compile_threads_core=2 (tuning.cpp:89); banjo_deko3d_compile_priority 0x3E (:585); release toml banjo_deko3d_background_compile_share=100 (no rest) | see next row |
| Pipeline prebuild worker (1) | app/src/renut_engine/gpu/.../pipeline.cpp:1333 via `OnPrebuildWorkerStart` tuning.cpp:2766 | core 2 (M, log) | 0x3B (M, log) | sasrt_compile_threads_core=2; banjo_prewarm_threads=1 | the busiest core-2 0x3B thread (uam or prebuild; the profile does not name it): mean 1.7 %, max 27.5 % (M) |
| Image heap spare-chunk thread | plume_deko3d.cpp:1681; placed at :1694-1711 | core 2 (M, deko3d.log) | 0x3B (M) | same as uam | not separable (C) |
| Variant log writer, DKSH cache sync, pipeline list writer, pipeline cache saver | banjo_renut_deko3d.cpp:813, :1041 (and :471); tuning.cpp:2943-2951 | core 2 (M, log) | 0x3B (M, log) | sasrt_compile_threads_core=2 | near 0 % (M) |
| Ring cleaner (upload ring) | started via `OnBackgroundThreadStart`, priority set at backend/video.cpp:814 | core 2, mask 0x4 (M) | 0x2D (M; logged first at 0x3B) | banjo_deko3d_ring_cleaner=true; blur_renut_ring_cleaner_priority 0x2D (tuning.cpp:3094) | 0.1-0.4 % (M) |
| Untile helpers 0 and 1 | placed by `OnCopyHelperStart` tuning.cpp:2773-2784 | core 0 (mask 0x1) and core 2 (mask 0x4) (M) | 0x2C (M) | constants | 0.2-0.7 % (M) |
| AsyncPresent | sdk/.../switch_perf.cpp:1992-1993 | preferred 2, mask 0x5 (M) | 0x2C (M) | constants | 0.1 % (M) |
| Deferred recording worker | app/src/me/masseffect/masseffect_deferred_recording.cpp:624 | core 0 (C) | not read | masseffect_native_deferred_recording=true, banjo_deferred_core=0 (release toml) | not seen as a separate busy thread (M) |
| Stall watch | sdk/.../stall_watch_switch.cpp:531-534 | mask 0x7 (M) | 0x1E (M) | banjo_stall_watch_seconds: 10 compiled, **0 in release toml** (thread off in v0.1) | 0.0 % (M, test builds) |
| CPU sampler / profiler | cpu_profiler_switch.cpp:753-756; switch_perf.cpp:1638 (moves at :1607-1611) | 0x7 / core 3 | 0x1E / 0x2A | diagnostic cvars | diagnostic only |
| Log writer | sdk/.../logging.cpp:290 | process default | 0x3B | log_file_writer=true; log_level="off" in release | idle in release (C) |
| RumbleSender | sdk/src/input/.../switch_input_driver.cpp:534 | -2 (process default) | 0x3B | constant | not in profile top (M) |
| LP3 clock boost worker | app/src/lp3_bench_impl.h:1725-1735 (pthread) | not read | not read | lp3_cpu_boost_mhz=1785, lp3_gpu_boost_mhz=614 | not separable (M) |
| System's own threads on core 3 | Horizon | core 3 | system | banjo_system_core=1 | core 3 idle mean 59.0 % (min 48.4 %) in teste61; **0.3-0.4 % for the first 6 blocks of t61-boost**, then 47-62 % (M) |

Quoted lines (M):

- teste61 `rex_profile.log:10407-10432`, the busiest block: `game 34.8 fps | CPU total 212%`, `system core 3: idle 52.5%`,
  `"Main XThread (F": CPU 70.2% | priority 0x3B, preferred core -1, mask 0x7`, render `"?": CPU 28.3% | priority 0x2C,
  preferred core 1, mask 0x2`, `"?": CPU 27.5% | priority 0x3B, preferred core 2, mask 0x4`,
  `"XMA Decoder (F8": CPU 12.7% | priority 0x2B, preferred core -1, mask 0x7`.
- teste61 `rex_profile.log:4591-4616`, a low block: `game 21.6 fps | CPU total 115%`, `CPU 1428.0 MHz, GPU 460.8 MHz`,
  `system core 3: idle 63.7%`, Main XThread 58.5 %, render thread 10.5 %.
- teste61 `rex_profile.log:6896`: `"XMA Decoder (F8": CPU 17.0% | priority 0x2B, preferred core -1, mask 0x7`.
- `deko3d.log:10`: `uam thread: core 2, priority 0x3B (0x3E asked, 0x3B given ...); background compiles use at most 100% of the core`.
- `lp3_001.log:60,85,86,161`: `pipeline prebuild worker at priority 0x3B, pinned to core 2 (sasrt_compile_threads_core)`;
  `render thread at priority 0x2C, pinned to core 1 (banjo_ring_core)`; `system core: process cores 0xF, system core 3
  (banjo_system_core 1; game threads on 0x7)`; `ring cleaner at priority 0x3B, pinned to core 2`.
- `lp3_001.log:74`: `deko3d command stage: thread on the system core 3 at priority 0x2E`.
- t61-boost `rex_profile.log:15-19`: `game 30.1 fps | CPU total 138%`, `system core 3: idle 0.4%`; `:46`: the 0x2E thread
  at 1.4 % with `sleeps up to 1 ms 1154 (0.30 ms each)`; `:16`: `0 requests without data` (no audio underrun).

## What the map says

1. **The CPU is not the limit in any measured block (M).** teste61 averages 151 % of 400 %. Low-fps blocks average less
   (128 %). Even the busiest block (212 %, core 3 idle 52.5 %) puts about 165 % on cores 0-2 (E), which is 55 % of their
   300 %. This matches t51-fight-dips.md (the dips follow GPU ms per draw) and stalls-t20.md (GPU-bound). A better
   thread layout cannot raise the average fps much. It can shorten Main XThread's frame on CPU-heavy frames and soften
   compile bursts.
2. **Main XThread is the critical CPU thread (M).** It reaches 94.9 % of one core. It floats on cores 0-2 at 0x3B. On each
   core something can push it aside (C + M):
   - core 1: the render thread (0x2C);
   - cores 0 and 2: the untile helpers (0x2C);
   - core 2: the ring cleaner (0x2D), and the uam and prebuild threads, which share 10 ms slices with it at the same 0x3B;
   - any core: the XMA Decoder (0x2B).
   Horizon moves a ready thread only to an idle core, so some of this preemption reaches Main XThread. The amount was
   not measured.
3. **No busy thread is pinned to core 3 (M).** The command stage, Audio Worker and audout together use 4-9 % of it.
4. **Audio is not starved (M + C).** The audio threads sit on core 3 at 0x2A and 0x2B, above everything else there
   (command stage 0x2E). The profiler reports `0 requests without data`. Input is polled on the UI thread at 0x2C, which
   only the render, audio and untile threads outrank. No input stall shows in the logs.
5. **Leftovers from other ports (C):**
   - The compiled toml is the Katamari/Banjo one, but its thread keys are reasonable for LP3: render thread on core 1,
     compiles on core 2, audio on core 3.
   - `banjo_system_core_mixer_priority` (0x2D) has no effect here. No XAudio mixer host thread appears; LP3's audio is
     Wwise guest threads plus XMA.
   - The 0x2E thread on core 3 is the deko3d command stage, not the mixer. This corrects an earlier guess.
   - The warm helper (0x2F on core 3, banjo_renut_warm_helper=true) is neither logged nor in the profile. It is probably
     inactive on the deko3d path; this was not confirmed.

## Table 2. Problems and proposals

| ID | What | Evidence | Proposed change | Expected effect | Risk | How to measure on the console |
|---|---|---|---|---|---|---|
| T1 | The XMA Decoder floats on cores 0-2 at 0x2B and preempts the game threads, Main XThread included, while core 3 has about 50 % idle | M: mean 6.3 %, max 17.9 %, mask 0x7 (teste61 :6896); core 3 idle 47-62 % after the first minute | `banjo_system_core_xma = true` (init-only) | Gives back up to 6-17 % of a core on cores 0-2. Fight fps barely change (GPU-bound) (E); the main gain is fewer preemptions of Main XThread | Medium. banjo-nx turned it off on 2026-10-27 because audio stuttered with core 3 at 1-2 % idle (threading_switch.cpp:62-64). LP3's core 3 did sit at 0.3 % idle for a minute in t61-boost (T3) | rex_profile: XMA line shows `mask 0x8`; `system core 3: idle` stays above 25 %; `requests without data` stays 0 in every block; no audible crackle in the first 2 minutes; compare Main XThread % and fight-block fps with t61 at a fixed GPU clock |
| T2 | Compile bursts: the uam thread (and the prebuild worker) at 0x3B on core 2 share 10 ms slices with game threads, with no rest (share 100) | M: busiest core-2 0x3B thread up to 27.5 % (teste61 :10426); deko3d.log:10. C: plume_deko3d.cpp:2178-2206 | A/B only: `banjo_system_core_uam = true` (only the uam thread goes to core 3, at 0x3B, below audio and the command stage). Keep `banjo_deko3d_background_compile_share = 100` (shader-cost-t14.md:140 asks for it) | Less core-2 contention for Main XThread during a new area's first frames (E). Compiles may finish later, because core 3 is shared with the system | Medium-high. The user chose "compiles on core 2" on 2026-11-22 (tuning.cpp:99, katamari toml). banjo_system_core_compiles is off because "core 3 was full with them and audio stuttered" (tuning.cpp:76-79). Compiles cluster at area start, when core 3 was full in t61-boost | deko3d.log `uam thread: core 3`; count of run-time variant lines and "background rests"; hitch frames >100 ms in the first minute of a new area; core-3 idle; `requests without data` = 0 |
| T3 | Core 3 at 0.3-0.4 % idle for the first ~60 s of t61-boost while our core-3 threads add up to about 4 % | M: t61-boost rex_profile :19, :131, :276, :415, :563, :711, all `idle 0.3%`/`0.4%`; later 47-62 %. Not tied to the boost (CPU 1020 and 1785 both appear in those blocks) | Diagnostic only, before T1/T2: log core 3's idle every 1 s for the first 90 s, plus which thread sampled it. Sampling happens only when audout runs on core 3 (switch_audio_system.cpp:499) | Tells whether that minute is a real full core 3 (system work: loading, the FS, sysmodules) or a sampling artifact | None (logging) | The new line in rex_profile / lp3 log during a cold boot and a checkpoint load |
| T4 | Main XThread shares 0x3B with all other guest threads and the core-2 compile threads | C: SwitchPriorityFor; M: Main up to 94.9 % | **Not recommended now**: `switch_thread_priorities = "Main XThread=0x3A"` (or asura_guest_main_priority_30) | A raised thread is no longer time-sliced, so the frame start gets steadier (E) | High. Above 0x3B scheduling is cooperative: a spinning Main (84 yields/s, 234 short sleeps/s, t61-boost :25) can starve its own 0x3B workers on the same core. No gain in blur-nx (banco-tecnicas/xmowu/off-by-default.md:146) | Only after T1-T3: Main %, worst frame time, fight fps at a fixed GPU clock |
| T5 | Core 3's slack is closed to the game threads (banjo_system_core=1) | M: 47-62 % idle after the first minute | **Not recommended**: `banjo_system_core = 2` | Little, since cores 0-2 are 55 % busy at most (E) | Medium: a game thread that lands on core 3 waits behind system threads, which causes spikes | Not proposed for a test |
| T6 | Guest core layout off (banjo_renut_core_layout=false) | C | **Not recommended**: no console trial; hung Ryujinx before port 103; its gain (sa2-nx) came from a CPU-bound game | none expected | Medium | none |

Order if anything is tried: T3 (diagnostic), then T1 alone, then T2 alone. Each needs a short test, the GPU clock held
fixed (t51-fight-dips.md section 3), and the release toml otherwise unchanged.

## Already tried (checked)

- **LP3:** ESTADO_LP3.txt "Já tentado e descartado" (line 405 onward) and `banco-tecnicas\lp3\tecnicas.md` have no entry
  on cores, affinities or thread priorities.
- **Other ports:**
  - The four-core forwarder and the command stage come from XMOW and banjo-nx: `banco-tecnicas\xmowu\pesquisa-fps-picos.md:98,102`
    ("affinity alone gave 0 in test 27") and `pesquisa-alternativas-0.1.30.md:114`.
  - Name-based priorities gave no gain in blur-nx (`xmowu\off-by-default.md:146`).
  - The core layout is off for the reasons in `off-by-default.md:167`.
  - XMA and compiles on core 3 are off for the banjo-nx reasons quoted in T1 and T2.
- **The user's own choice:** compiles on core 2 (2026-11-22). T2 goes against it and needs his OK.

## Could not be determined

- Which core-2 0x3B thread is the 27.5 % one (uam vs prebuild worker); the profile does not name them.
- What fills core 3 in t61-boost's first minute, and whether that reading is real (T3).
- How often Main XThread is actually preempted, and by which thread. The profile has CPU % per thread but no
  preemption or wait-for-core count, and stack sampling was disabled (`Stack sampling: disabled`).
- The deferred-recording worker's priority, the LP3 clock worker's core and priority, and the warm helper's state
  (none of them were read or seen as a separate thread).
- Whether any of T1/T2 changes fps. Every effect above is an estimate until a console run.

## Measured vs read from code

- **Measured:** every core, mask and priority in Table 1 marked M; all loads; core-3 idle; audio underruns (0); clocks;
  the "not CPU-bound" totals.
- **Read from code:** creation sites; which cvar decides each placement and its default; the preemption order (Horizon
  rules + priorities); the reasons other ports turned keys off; T4-T6 risks.
- **Estimated:** the expected effects in Table 2 and the ~165 % load on cores 0-2.
