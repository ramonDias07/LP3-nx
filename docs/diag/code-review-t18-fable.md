# Code review t18, second pass: do c154adcd / e987d232 / 297d4729 attack a proven cause, and can test 18 prove it?

Read-only (no source edited, nothing built, no background task, console not touched). Paths are relative to the repo
root (`trabalho/lp3-nx`) unless they start with `diagnostico/`. Guest references are `sub_<address>` with
`app/generated/<file>:<line>`. "Measured" = read in a log, a capture or the code. "Inferred" = deduced. "Unconfirmed" =
not checked, or checked only by reasoning. The first review (`docs/diag/code-review-t18.md`) was read after sections
1-3 were formed; section 5 says where I disagree.

## Verdict

**(b) Test build 18, but not with the keys as they are.** No defect found that makes the build unsafe to run (nothing
is culled, every wait is bounded). The problem is that the test as configured is unlikely to prove or refute anything:

- Symptom A: with `lp3_renut_occlusion_wait_us = 2000` most answers will probably be "not ready" = 1000 = test 17's
  behaviour (finding F2), and the one census number that would show a hidden source ("N of them 0 = occluded") is
  always 0 with `lp3_renut_occlusion_min = 1` (finding F1).
- Symptom B: nothing in the three commits addresses a proven or even a likely cause (section 2). The run should at
  least be set up so that a second freeze leaves evidence.

Keys for the run (lp3.toml, no rebuild):

| Run | Keys | What it answers |
|---|---|---|
| 1 | `lp3_renut_occlusion_wait_us = 50000`, `lp3_renut_occlusion_budget_ms = 1000`, `banjo_stall_watch_seconds = 3` (leave `lp3_renut_occlusion_real` and `lp3_renut_occlusion_min` at their defaults) | The fix itself, with real answers actually arriving. Expect a lower frame rate (the game's render thread waits for the GPU's previous frame); this is a diagnostic run. |
| 2, only if the glow is unchanged in run 1 | `lp3_renut_occlusion_real = false`, `lp3_renut_query_samples = 1` | The hypothesis alone, with no new code involved: every query answers 1, so every query-driven flare must fade everywhere and nothing is culled. Glow still there = hypothesis refuted. |

Three questions to the user cost nothing and split the freeze hypotheses (section 2): how long the console was left
frozen before the power button was held, whether sound continued / looped / stopped, and whether HOME or the power
menu reacted. Also: look for Atmosphère reports of *any* title around 01:34-01:36, not only this port's title id.

## 1. Symptom A: glow drawn over everything

### 1.1 What draws the glow (measured, test 17)

The test 17 draw log covers 01:30:15-01:31:25 (frames 2556-4506, every 30th); capture 141 (01:31:18) is inside it,
captures 142-147 (the wrist lantern) are after it. For those the GPU profile's per-shader lines were used.

Frame 4326 (capture 141's second), in draw order after the base pass:
- translucency, depth test on: `dc 00700762`, draws 459-508;
- two fog volumes: draws 480-482 and 499-501 (`ps 8EE9EA10` twice into 640x360 with no depth, then
  `ps 03FE0A68` with stencil on 1280x720, 1584 indices each);
- light shafts: 509-511 (`ps 27295814`, `A04ED5E6`, apply `07DEB2C3`, `dc 00700770`, blend `00010601`);
- **one** lens-flare quad: draw 512, `vs 073F81F1 ps E5C7F46D`, 4 vertices, `dc 00700770` (no depth test), additive
  `01000101`;
- soft glow: draw 476, `vs 26BDAB60 ps A46E23D8`, 9 quads, `dc 00700762` (depth test on), additive.

Per-window figures (GPU profile, 960x540 target = 0.518 M pixels; "d" = draws a frame):

| Window | E5C7F46D (flare) | A582464A (flare) | 2798DBD4 (flare) | A46E23D8 (soft glow) | 03FE0A68 (fog volume) | 07DEB2C3 (shafts) |
|---|---|---|---|---|---|---|
| 01:31:24 (capture 141) | 1.0 d, 0.050 M | - | - | 1.0 d, 0.061 M | 1.5 d, 0.435 M | 1.0 d, 0.518 M |
| 01:31:44 (capture 142) | 3.9 d, 0.497 M | 1.0 d, **0.518 M** | 1.0 d, 0.405 M | 1.0 d, 1.351 M | - | 1.2 d, 0.648 M |
| 01:32:45-55 (143, 144) | 4.0 d, 0.63-0.66 M | 1.0 d, **0.518 M** | 1.0 d, 0.40-0.42 M | 1.0 d, 1.2-1.5 M | 1.0 d, 0.08 M | 2.0 d, 1.037 M |
| 01:34:48 (capture 147) | 1.0 d, 0.360 M | - | - | 1.0 d, 1.495 M | 2.0 d, 0.096 M | 1.0 d, 0.518 M |

Every draw of `vs 073F81F1` in the draw log has `dc 00700770` and blend `01000101` (frames 2556, 3066, 4326 checked).

### 1.2 The user's new observation (the wrist "lantern" glows through everything; the other suit lights do not)

This is evidence **for** the lens-flare class, and it is the strongest evidence in the material:
- Exactly in the windows where the lantern is on, the lens-flare vertex factory draws 5-6 quads a frame with the
  depth test off, one of them (`A582464A`) covering the whole screen every frame and another (`2798DBD4`) about 78 %
  of it. An additive full-screen quad with no depth test is "drawn over everything" by construction; only the
  flare's occlusion value can remove it. The character's body looking like a pale haze in captures 142-144 fits a
  full-screen additive element at full strength.
- "Only the lantern among the character's lights" fits too: the orange suit lights are part of the mesh material
  (inferred: no flare draw correlates with them), the lantern carries a flare.
- The lantern's large halo is partly a different thing: `A46E23D8`, 9 soft-particle quads, 1.0-2.1 M pixels a frame,
  depth test **on** plus the soft fade against the scene depth. An occlusion-query fade does not apply to it unless
  its material reads the particle system's occlusion percentage (`sub_82AE12D0` -> `sub_825B3838` exists for
  particle systems; whether this emitter uses it is unconfirmed). If run 2 removes the star and the full-screen wash
  but a halo stays around the lantern's position, that halo is this draw and it is behaving as depth-tested.

The "hole that looks like the cave exit" (captures 134, 141) is less clear:
- For a flare: in both captures the disc and the small bright spot lie close to the line from the character's
  hand through the screen centre (141: hand about (370,530), disc centre about (760,300), the line gives y = 285 at
  x = 760; 134: bright spot (580,400), the line gives y = 403). Flare reflections sit on exactly that line, and
  frame 4326 has one flare quad of about the disc's size (0.05 M pixels).
- Against: in capture 134 the character's arm and the foreground rock stay dark in front of the dome; an additive
  quad with no depth test would tint them. So at least part of that dome is lit scenery, or the quad is faint there.
- Positions were read off 640x360 thumbnails by eye: unconfirmed.

Alternatives that the frames do not rule out for the dome: the two fog volumes (they clip against the scene by
sampling the resolved depth in `ps 8EE9EA10`; a wrong depth read would also show through walls), and the light
shafts apply pass. Neither is touched by these commits.

My reading: lens flare for the lantern about 80 %; for the dome about 55 %. The diagnosis's 70 % was for "the glow"
as one thing; the user's report makes it two things with different odds.

### 1.3 What an answer of 1 does in the guest, against 0 (measured in app/generated)

1. `sub_82C0F760` (RHIGetOcclusionQueryResult) has three callers. All three test the count with `cntlzw` (== 0):
   `sub_82A3E558` (`renut_recomp.158.cpp:13885`, occluded = count == 0), its second copy `sub_82890B10`
   (`renut_recomp.110.cpp:9857`) and `sub_82A39AA8` IsShadowOccluded (`renut_recomp.204.cpp:13943`).
   **An answer of 1 therefore prevents all culling: confirmed.** There is no threshold test anywhere.
2. Not occluded: `history+16 = count * [View+4252]` (one over the view's pixel count), `renut_recomp.158.cpp`
   :13900-13921. Occluded: `history+16 = 0`.
3. `sub_825B3838` (`renut_recomp.132.cpp:4355`), the coverage tracker:
   - skipped when the view state's time equals the last sample time (once per frame);
   - projects the 8 corners of the bounds (`sub_82A14070`), takes the screen rectangle,
     `bounds = trunc(width) * trunc(height) / (View.SizeX * View.SizeY)`;
   - `bounds == 0` -> coverage 0; else `coverage = clamp(history+16 / bounds, 0, 1)`
     = clamp(count / (width * height in view pixels), 0, 1);
   - rate limit: when `|new - old|` is above `[GEngine+1668]` the value moves by `[GEngine+1672]` a frame, so a
     change is a ramp, not a step (the two constants were not read: unconfirmed how many frames);
   - returns 1 on every path except "no view state".
4. `sub_82B08218` (`renut_recomp.220.cpp:14821`): stores the coverage at proxy+240, maps it through the flare's
   ScreenPercentageMap curve (proxy+324, `sub_8241A680`) when there is one, stores the result at proxy+240 and in the
   per-view map. It returns what the tracker returned.
5. `sub_82B08808` (`renut_recomp.8.cpp:14061`): the flare is not drawn only when step 4 returns 0 (no view state) or
   `sub_82AF3880` (cone / radius check, writes the cone strength at proxy+312) returns 0. **Coverage 0 does not skip
   the draw.**
6. The vertex data does not carry the coverage. Both fill functions (`sub_82B02CE8`, `renut_recomp.24.cpp:15156`,
   and `sub_82B031C0`, `renut_recomp.95.cpp:15493`) write, per 80-byte vertex: position, size, radial distance,
   source distance, ray distance (element+0), cone strength (proxy+312), rotation, texcoord, colour (times the
   source colour proxy+328..340 with the element's flag). Neither reads proxy+240. No function in 82AF0000-82B1FFFF
   other than `sub_82B08218` reads proxy+240 as a float.
7. The only other reader is `sub_82B07590` (`renut_recomp.199.cpp:15312`): returns the per-view map's value, or 1.0
   with no entry. It has no direct caller, so it is a virtual. In Unreal Engine 3 that is the proxy's
   GetOcclusionPercentage, which the material's pixel shader gets as a constant (the OcclusionPercentage /
   LensFlareOcclusion material node). **This last link was not traced in the guest: unconfirmed.** The four flare
   pixel shaders (`out/deko3d_shaders/glsl/ps_E5C7F46D*.glsl`, `A582464A`, `FA748389`, `2798DBD4`) all multiply the
   colour by the scalar `g_UboPixel.v[0].x`, which is a candidate for it; they also use `1 - TEXCOORD2.y`,
   `1 - TEXCOORD2.z` (source and ray distance) or `TEXCOORD2.w` (cone strength).

Consequences:
- With 0: nothing is drawn of the *primitive* (it is culled), and a flare gets coverage 0.
- With 1: nothing is culled; a flare gets `1 / (width * height)` of its bounds on screen. That is below 1 % for
  bounds of 10x10 pixels or more, 4 % at 5x5, 11 % at 3x3, 25 % at 2x2 and **100 % at 1x1**. So a hidden flare
  fades to nothing when its source is near, and stays partly or fully visible when the source is a few pixels wide
  (far lights). `bounds == 0` (under 1 pixel on an axis) gives 0.
- The fade exists only if the flare's material uses the occlusion constant (step 7). If a material does not, real
  queries change nothing for it, on the Xbox 360 as well.
- A side effect nobody listed: with the constant 1000, coverage was `min(1, 1000 / bounds area)`, so a flare whose
  bounds are larger than about 32x32 pixels was *dimmed* in tests 16 and 17 (to 25 % at 64x64). With real counts a
  visible source gets its true coverage (about 0.5-1). **Visible flares with large bounds will be brighter in test 18
  than in test 17.** That is the correct picture, but it can be read as "more glow".

### 1.4 Expected picture in test 18

With the keys as on the console now (inferred): little or no change in the cave. Reason in F2: the previous frame's
results reach the CPU about one GPU frame later than the game asks for them, and the wait is 2 ms. Where an answer
does arrive in time, flares ramp between the real coverage and `1000 / area`, which can look like pulsing.

With run 1's keys: the lantern's star and full-screen wash fade within some frames when the body or a wall hides the
lantern's bounds, and come back when it is in view; nothing disappears from the scene; no frame-rate gain (nothing is
culled), a loss from the waits. The soft halo (`A46E23D8`), fog volumes and light shafts do not change.

### 1.5 Can the test-18 log prove or refute the hypothesis? Not as instrumented

What the build logs: one line saying real counting is on; the first 4 real answers (host samples, draws, guest
pixels, scale, wait); the 10 s census (issued, real, "0 = occluded", fallback by reason, waits); "the GPU wrote no
report" once if the counter is dead. The toml also has the draw log at 100-170 s.

| Question | Does the log answer it? |
|---|---|
| Does the samples-passed counter work on this deko3d? | Yes: "real answer" lines with plausible host samples, or "the GPU wrote no report", or `0 before the counter counted anything`. |
| Do answers arrive in time? | Yes: `not ready within the budget N` against `answered real N`. |
| Are the query boxes drawn? | Yes: `no host draw N`; in the draw log `vs 4491C400 ps 00000000 dc 00700762` appear as draws instead of "skipped inert draw". |
| Was any query really hidden (count 0)? | **No.** `g_occluded` counts `answer == 0` after the clamp to 1 (F1). |
| Are the boxes tested against the right depth? | No. Only indirectly: plausible counts for things in view. |
| Does the flare's coverage fall when its source is hidden? | **No.** The flare is drawn either way (1.3, step 5), with the same vertex data (step 6); the draw log shows neither constants nor vertices. Only the picture shows it. |
| Was the glow a flare at all? | Only by the picture, and only if the answers were real; otherwise run 2. |

So a failure in run 1 has five possible meanings (hypothesis wrong; counter dead; answers late; boxes against the
wrong depth; material ignores the constant) and the census separates only two of them. Run 2 separates "hypothesis
wrong / material ignores it" from the three implementation causes.

Instrumentation the next build needs for A (all switchable, cheap):
1. Count zeros before the clamp, and a small histogram of host samples per 10 s (0, 1-15, 16-255, 256-4095, more).
2. The four raw words of the first few reports (the first review's M2 asked for this; not done).
3. A guest-side probe after `sub_82B08218` (raw hook, key e.g. `lp3_diag_flare_coverage`): per 10 s the number of
   flares updated and the minimum / maximum of proxy+240. This is the one number that shows the fade without a
   picture, and it also tells a material that ignores the value from a value that never falls.
4. In draw-log frames, for `vs 073F81F1` draws: pixel constant 0 and the first vertex's TEXCOORD2.

## 2. Symptom B: whole-console freeze in test 17

### 2.1 What the files say (measured)

- Last log line 01:34:51.279 (uptime 380.1 s, the audio thread's `[xma]` 10 s line); the line before is the
  `[LP3 estado]` heartbeat at 01:34:50.848. The file ends on a whole line.
- Capture 147: requested 01:34:39.689, "done" 01:34:50.748 (11 s, a 2.7 MB BMP and three text files on the card). A
  second L3+R3 at 01:34:47.025 was ignored. The other seven captures of the run ended without trouble.
- Last complete 10 s report (01:34:48): 29.35 fps, render thread 9.8 ms, GPU 33.6 ms a frame, 192107 draws, one
  118 ms frame at 369.1 s (the capture). Memory at 01:34:38: heap 1427 of 3061 MB taken, GPU region 469 MB of 816,
  1066 pipelines, 373 shaders. No "DRAWS NOT DRAWN" line in the last two windows; 626 and 464 in the two before.
- `rex_profile.log`, last four reports (from about 340 s): CPU total 343 / 231 / 248 / 243 % against 116-150 % before;
  thread 3829 (priority 0x3B, core 2) at 85-111 % (4.8 % before); mapped guest memory 955 -> 1119 MB. In the same
  period uam compiles went 66 -> 72 -> 78 -> 88, the last ten averaging about 1.4 s each (544 ms * 78 -> 642 ms * 88).
  Thread 3829 is probably the run-time shader compiler (unconfirmed). Threads of the port run on core 3 too
  (priorities 0x2A, 0x2B, 0x2E), where the system's own threads run.
- Missing, all of which would have been written by threads that do not touch the GPU:
  the next heartbeat (due 01:35:00.8), the next `[xma]` line (01:35:01.3), the stall watchdog's dump (10 s without
  a frame; its thread has priority 0x1E and writes `banjo_profiler.log` itself with `fflush`,
  `app/src/profiler/cpu_profiler_switch.cpp:950-967`), and plume's "a fence has not signalled after 2 s"
  (`thirdparty/plume/plume_deko3d_commands.cpp:2418-2424`; `deko3d.log` has no error, fail or timeout line).
- No `rex_crash.log`, no Atmosphère report for the title (as reported).

Inference: unless the power button was held within about 10 s, **every thread of the process stopped running, or
writes stopped reaching the card, within seconds**. A render-thread deadlock, a draw the GPU never finishes, or a
shader compile that never returns would each leave the audio thread, the heartbeat and the watchdog alive and
writing. That points at the system (kernel, nvservices, the SD file system, power or temperature) or at starvation
of every core, not at one bad draw.

### 2.2 Competing hypotheses

| # | Hypothesis | For | Against | What separates it |
|---|---|---|---|---|
| B1 | A bad DrawIndexedVerticesUP draw (the commits' premise) | Timing: an explosion draws new things. The entry was hooked two tests earlier. | Vertices and indices are copied at hook time and the render side bounds its uploads (first review). A wild read ends in an MMU fault with a report, not a silent stop. Tests 16 and 17 ran for minutes through this hook. The watchdog and audio would have kept logging. | A "left out" warning near the freeze (written at once: warnings wake the log writer). `lp3_renut_indexed_up = false` as an A/B if it recurs at the same place. |
| B2 | nvservices died or locked up (GPU job, or its own memory: 1066 pipelines, the GPU region grown 94 times, new variants compiled at the explosion) | A dead display server freezes the picture and HOME for the whole console; the fatal screen cannot draw. | The port's CPU-only threads would still log for a while (unless B5 as well). | An Atmosphère report under nvservices' title id, not the port's. Sound continuing after the picture froze. |
| B3 | SD file system stalled (11 s of capture writes ended 0.5 s before the last line; shader captures; log; audio streaming) | The log, the watchdog's dump and the heartbeat all go through the card, and all are missing. | Seven earlier captures were fine. HOME normally still works with the card stuck. | HOME / power menu reacting; sound looping; a breadcrumb written with flush (below) stopping while a RAM counter would go on. |
| B4 | Starvation: a spinning thread of the port on core 3, or a high-priority spin while the lock's owner sits at 0x3B | The port uses core 3 at 0x2A-0x2E and CPU doubled in the last 40 s. Log writer, heartbeat and game threads are all 0x3B. | The watchdog (0x1E) would still run and dump after 10 s. | The watchdog's dump at 3 s; per-core load in the breadcrumb. |
| B5 | Power, temperature or clocks (GPU at 460.8 MHz handheld, GPU about 100 % busy, CPU 240-340 %, a compiler pinned for 40 s) | A stop with no report, no fatal screen and no log is the usual face of this. | Nothing measured: the log has no temperature, battery or clock line. | Temperature and battery current in the 10 s report; whether it recurs only after minutes of load. Any clock tool on the console (unconfirmed). |
| B6 | Run-time compile of a new variant (uam) hangs or exhausts memory | Compiles were heavy at that moment; new shaders at the explosion. | A hang there stops one thread; an abort leaves a report. | The breadcrumb's "compiling <hash>" state. |
| B7 | The power button was held early, and the cause is an ordinary in-process stall | Explains the missing dump with no system fault. | The user describes the whole console frozen. | The user's answer; `banjo_stall_watch_seconds = 3`. |

None is proven. B1 is the least supported of the seven, and it is the only one the commits address. e987d232 is
harmless and worth keeping as hygiene, but it should not be reported as "the freeze's guard".

### 2.3 What exists already, and what was on in test 17

| Facility | Where | On in test 17? |
|---|---|---|
| Stall watchdog, thread dumps after N s without a game frame, hitch count | `app/src/profiler/switch_stall_watch.h`, `stall_watch_switch.cpp`; key `banjo_stall_watch_seconds` | Yes, 10 s (`app/katamari_switch_defaults.toml:27`; `banjo_profiler.log` line 1). It did not fire. |
| Guest waits in the dumps | `banjo_stall_watch_waits` | Yes |
| Quiet trigger, on-demand dump file | `banjo_stall_watch_quiet_seconds`, `logs/rex/stall_dump` | Off (0) |
| Host thread dump with each capture | `lp3_diag_stall_dump` (`app/src/lp3_diag.h:49`) | Off |
| `[LP3 estado]` heartbeat | `app/src/lp3_diag.h:289` (10 s for five minutes, then every minute) | Yes; it goes through the normal log |
| Log writer thread, 1 s batches, `fflush` | `sdk/src/core/logging.cpp` (`log_file_writer`, `log_flush_interval` 1) | Yes. Up to 1 s of lines is lost in a stop; `fflush` only, no file-system flush (whether an appended tail survives a power cut on Horizon is unconfirmed) |
| Fence wait warnings at 2, 4, 8 s | `thirdparty/plume/plume_deko3d_commands.cpp:2418` | Always on; none logged |
| CPU profiler, stack sampling | `banjo_cpu_profiler`, `switch_profile_stacks` | Off |
| Temperature, battery, clocks | none | - |
| A record written synchronously each frame or each half second | none | - |
| Render-thread or GPU heartbeat of its own (the watchdog only counts game frames) | none | - |

### 2.4 Permanent, switchable instrumentation for the next build

One key, e.g. `lp3_diag_blackbox` (default on while the port is in development), so that one more freeze names the
class of cause:

1. **Black-box record.** A thread at the watchdog's priority rewrites one fixed 512-byte record in a pre-sized file
   (`logs/rex/blackbox.bin`) twice a second, with the file system's flush on the write (libnx `fsFileWrite` with
   `FsWriteOption_Flush`, not `fwrite`). Fields, all read from atomics the other threads already keep or can keep
   for free: uptime; game frame count; render-thread frame count and state (idle, recording draw N of frame F,
   submitting, waiting for a fence since T, compiling shader `<hash>` since T, writing a shader capture); last hook
   entered on the game's render thread (an id) and its draw kind; last submission serial and last completed serial;
   queued render-thread items; per-thread "ran since the last record" bits for audio, log writer, render and game
   threads; heap taken; GPU region used; pipelines and shaders alive; uam compiles started / finished.
   A second copy of the previous record in the same file (two slots, alternating) so a torn write costs one sample.
   Reading it after a freeze says which threads were alive last and what the renderer was doing within 0.5 s.
2. **Temperature and power in the same record and in the 10 s report**: SoC / PCB temperature (ts), battery
   percentage and current (psm), CPU / GPU / memory clocks (the port already reads apm at start). Without these, B5
   can never be told from the rest.
3. **Watchdog**: a second trigger on "no render-thread frame" and "oldest unfinished submission older than N s", and
   the dump written with the same flushing write. For a hunt, `banjo_stall_watch_seconds = 2-3` (toml today).
4. **Log tail durability**: a file-system flush after each batch of the log writer (`fsync` on the descriptor after
   `fflush`, `sdk/src/core/logging.cpp` WriteBatch), and a key for a shorter batch period (250 ms) in hunts.
5. **Shader events as warnings** (they wake the writer at once): "compile started <hash>" before a blocking or
   background compile and before a shader capture file is written, so the line exists if the compile never returns.
6. **Capture path**: the capture thread logs "writing <file>" before each file, not only "done" after all of them.

## 3. Defects in the three commits

### F1 (medium, instrumentation; 297d4729) The census's "0 = occluded" is always 0 with the default floor
`app/src/renut_engine/gpu/render/occlusion.cpp:476-477` and `:526-527`.
`answer = std::max(answer, least)` runs before `if (!answer) g_occluded.fetch_add(1)`. With
`lp3_renut_occlusion_min = 1` (default) the census prints "N answered real (0 of them 0 = occluded)" for the whole
run, whatever the GPU counted. Scenario: the lantern is behind the body, its query counts 0, the flare fades or does
not, and the log cannot say which side failed. Fix: count on `host == 0` (before the scaling and the clamp), keep the
text.

### F2 (medium, efficacy; 297d4729; inferred, unconfirmed on the console) 2 ms is shorter than the delay it has to cover
`occlusion.cpp:50` (default), `:270-271`, `:493-503`.
- The reports become visible to the CPU at the flushing fence of the frame's final submission (first review, M1).
- Test 17, last windows: GPU 30.8-33.6 ms a frame against a 33.3 ms cap; swap -> present 14.3 and 45.9 ms on average;
  present -> display 39-42 ms; two frames in flight. The GPU finishes frame N-1 roughly 30-50 ms after the game's
  Swap of N-1. The game asks for N-1's results at the start of frame N, about 16 ms after that Swap (the frame
  limiter's 467 ms a second).
- So the result is typically 15-30 ms away when it is asked for, and the wait gives up after 2 ms: `kNotReady`, the
  answer latched as 1000 for that query (`:497-501`).
- All the queries of a frame become ready at the same instant (one submission), so after the first one fails the
  rest fail at once (the allowance is spent; it refills 0.4 us per us). One 2 ms gamble a frame.
- Also: with a 2 ms depth the bucket can never spend `lp3_renut_occlusion_budget_ms` (at 30 fps it spends at most
  about 60 ms a second), so that key does nothing at this default.

Scenario: test 18 as configured, GPU-bound cave: census "answered real" near 0, "not ready within the budget" near
all; the picture is test 17's. Fix for the test: run 1's keys. Fix in code: none that is small. The honest choices
are a wait that covers the measured delay (and its frame-rate cost), or shortening the path (submit the list that
holds the END reports early, with a flushing fence, so the answer exists within a few ms). Decide after the census of
run 1 shows the real waits ("waited X ms in N answers, longest Y").

### F3 (low; 297d4729) The implausible-count check covers one of two paths
`occlusion.cpp:455-458` checks `host > 0x10000000` only where the words are read live (`r.marked`). When the slot
was collected first, `CollectLocked` stores `end - begin` unchecked (`:388`) and `Answer` takes it as it is
(`:439-441`). The multiply at `:473` can then wrap. Scenario: another report layout (the reason for the check) and a
GetData that comes after the slot was reused: a real answer from a wrapped product. With the floor of 1 the worst
case is a flare wrongly faded or wrongly shown; nothing is culled. Fix: do the check once, on `host`, just before the
scaling (it then covers both paths), and saturate the product.

Where the check does fire, the record is left consistent: `ready = false; why = kOther` falls into
`if (ready || why != kReal)`, the answer is the fallback, `r.answered / r.real / r.answer` are latched, and it is
counted under "other". `g_proven` is not set by it. No defect there.

### F4 (low; 297d4729) `least` is not clamped
`occlusion.cpp:476`: `static const u32 least = u32(REXCVAR_GET(lp3_renut_occlusion_min))`. The initialisation itself
is sound (a function-local static, first reached with `g_mutex` held). `FallbackSamples` clamps its key explicitly
(`:281`), this one relies on `.range(0, 1000)`. If a toml value outside the range is not clamped by the cvar layer
(unconfirmed), a negative value becomes about 4 billion pixels: every real answer says "fully visible". Fail-safe
direction. Fix: `std::clamp<int32_t>(..., 0, 1000)` as its neighbour does.

### F5 (low; 297d4729) The restart-index exception is unconditional
`app/src/renut_engine/gpu/d3d/hooks/draw.cpp:220`. The first review asked for it on strips only (L4); the commit
skips 0xFFFF / 0xFFFFFFFF for every primitive type, and without looking at whether the device has the reset index
enabled. Scenario: a triangle list whose indices are all 0xFFFF with fewer than 65536 vertices: `highest` stays 0,
the draw passes, and its indices point past the vertices that were copied, which is the case the guard was written
for. The render side clamps streams to the source's vertex count (first review), so the effect is probably wrong
triangles, not a fault: low. Fix: skip the marker only for strip primitives.

### F6 (note) e987d232 and the freeze
The guard validates one entry point's arguments. Section 2 gives the reasons it is unlikely to be the freeze's cause.
The commit text ("the console froze ... this entry point takes its sizes and pointers from the game as they come")
reads as a diagnosis; it is a precaution.

### Not defects
- The static `least` and the two statics of `AllowanceLocked` are each initialised under `g_mutex`: no race.
- An answer of 1 is written into the first block only for real answers (`d3d/hooks/state.cpp:367-370`); GetData adds
  the blocks, so the guest sees 1, not `blocks`.
- With `lp3_renut_occlusion_real = false` the path is the old one plus the key (checked: `Issue` returns first,
  `Answer` returns `FallbackSamples()`), so run 2 exercises no new code.

## 4. Proven cause or symptom?

| Commit | Attacks | Status of the cause |
|---|---|---|
| c154adcd + 297d4729 (real queries, floor 1, 2 ms) | Symptom A through its supposed cause | The cause is supported, not proven. Supported: flare draws with the depth test off, full-screen ones exactly when the lantern is on; every query answered 1000; the guest's chain from count to coverage. Not proven: that the flare materials read the coverage; that the dome of captures 134 / 141 is a flare; that the counter, the timing and the depth binding work on the console (c154adcd's own text: "Not built or run yet"). |
| e987d232 + 297d4729 (argument validation) | Symptom B through a guess | No evidence for the cause; the log's shape argues against it. |

Run 2 of the verdict is the cheapest proof step available for A and uses no new code. It should have been test 17.5.

## 5. Where I disagree with the first review

- **H1's fix ("a floor of 1 still fixes the flares").** True only for sources whose bounds are many pixels wide and
  whose material reads the value (1.3). And the floor silently disables the census's occluded count (F1), which the
  review did not notice.
- **M1's fix (a) "make the wait 2-5 ms".** The same finding says results exist only after the GPU has finished the
  previous frame's submission. A wait shorter than that delay does not make the feature cheaper, it makes it inert
  where the GPU is the bottleneck, which is the cave under test (F2). The review's option (c), measure first, was the
  right one; (a) was applied instead.
- **L4.** The review said strips only; the commit did all primitives (F5).
- **"Ship c154adcd only with the key off by default."** I would keep it on for this test build, because the floor
  removes the risk the review named (vanishing meshes), but only with run 1's keys; with the keys as shipped the
  default-on build mostly measures nothing.
- **The freeze.** I agree with the review's opinion that this path does not explain it, and go further: the absence
  of every CPU-side message (2.1) is evidence about the class of cause, which the review did not use.

I agree with its locking, pool reuse, off-path and hook analysis; nothing I read contradicts them.

## Scratch files

Summaries used here (draw log frames as runs, per-window shader table, crops of the captures) were made in the
session's scratch folder with small scripts; none is kept in the repo.
