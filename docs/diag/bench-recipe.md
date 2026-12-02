# LP3 in-game A/B bench: recipe (Opus, 2026-11-28; to be coded by Sonnet)

R = repo root. Modelled on XMOW's bench: X = G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\X-Men Origins Wolverine\trabalho\xmow-g2 (src\xmow_bench.cpp, src\gow2_menu.cpp, xmow_bench.toml). Open only the XMOW lines named here.

## Design
- No new .cpp and no CMake change (a new .cpp reruns the 50-min code generation, app/src/lp3_diag.h). New headers app/src/lp3_bench.h (API) and app/src/lp3_bench_impl.h (engine), the impl `#include`d once at the END of app/src/renut_engine/gpu/banjo_renut_tuning.cpp (app/src is an include root).
- toml++: try `#include <toml++/toml.hpp>`; if not found use `"../../sdk/thirdparty/tomlplusplus/include/toml++/toml.hpp"` relative (no CMake edit).
- Menu: + and - together opens blur::GameMenuDialog (app/src/game_menu.cpp/.h; tabs Settings, Achievements, P1-P4). Add a 7th tab "Tests". File: config_path_.parent_path() / "lp3_bench.toml" (= /switch/lp3-nx/lp3_bench.toml).
- Engine: live-only port of xmow_bench.cpp. Dropped: captures, pause check, region, window_frames, material/play-mode, per-thread list, overlay (no AvisarSuperposicion here; <switch.h> clashes, see game_menu.cpp:37).
- Runs on the game thread from StatsGameFrame() (every D3DDevice_Swap). Steps set cvars with rex::cvar::SetFlagByName; render code reads atomic mirrors updated via rex::cvar::RegisterChangeCallback (runs inside SetFlagFromSource under the registry mutex, after the setter, sdk/src/core/cvar.cpp 300-340; also fires when lp3.toml is applied at start). Keep callbacks trivial.
- B can't abort (game owns the pad). Stop: reopen the menu, A on the Tests tab; or automatically on a frame gap > 2 s (HOME, sleep, load).
- Numbers (same sources as the 10 s "[renut] ... fps ... GPU ... ms a frame" line, banjo_renut_tuning.cpp 1423-1431, Stats 1034-1054): frame time = steady_clock deltas in StatsGameFrame (1343); GPU = StatsGpuFrame(double ms) (1792) -> new monotonic atomics (never reuse exchange(0) counters); draws = g_ab_draws (used at 1779); CPU = ProcessCpuMs() (1058).
- Hashes (docs/diag/glow-silhouette-t16.md:107-108): flare veil 2798DBD4B60CF4EE, flare E5C7F46D1B7FBDDF.

## Step A. Live switches (all default to today's behaviour)
Pattern at file scope after the cvar definition:
```cpp
std::atomic<bool> g_lp3_live_x{<default>};
static const bool g_lp3_live_x_reg = [] {
  rex::cvar::RegisterChangeCallback("<cvar>", [](std::string_view, std::string_view v) {
    g_lp3_live_x.store(v == "true", std::memory_order_relaxed); });   // ints: std::atoi(std::string(v).c_str()), clamp
  return true; }();
```
A1 render/occlusion.cpp
- 63-75: remove `.lifecycle(rex::cvar::Lifecycle::kInitOnly)` from lp3_renut_occlusion_wait_us and lp3_renut_occlusion_budget_ms (keep .range and `;`; init-only cvars are refused after FinalizeInit, cvar.cpp:313).
- atomics g_live_wait_us{2000}, g_live_budget_ms{400} (int32) with callbacks.
- AllowanceLocked (876-877): replace the two `static const` by per-call reads: depth = clamp(g_live_wait_us,0,1000000); rate = clamp(g_live_budget_ms,0,1000)/1000.0.
- new `REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_guest_box, true, "Banjo/Renut", "lp3-nx: occlusion boxes of vertex-buffer query draws read from guest memory (GuestBox, t28). Off: such queries keep the object's count, as before t28. Live")` + atomic g_live_guest_box{true}; NoteQueuedBoxGuest (911) first line `if (!g_live_guest_box.load(std::memory_order_relaxed)) return;`.
A2 render/draw.cpp
- after lp3_renut_diag_skip_ps (157-159): `REXCVAR_DEFINE_BOOL(lp3_renut_skip_flare_veil, false, "Banjo/Renut", "lp3-nx A/B: drop the lens-flare draws of pixel shaders 2798DBD4B60CF4EE (veil) and E5C7F46D1B7FBDDF. Live")` + atomic g_lp3_skip_flare{false} + callback + `std::atomic<uint64_t> g_lp3_flare_dropped{0};`.
- anonymous namespace after Lp3SkipPsListed (11527-11530):
```cpp
inline bool Lp3SkipFlare(uint64_t h) {
  return g_lp3_skip_flare.load(std::memory_order_relaxed) && (h == 0x2798DBD4B60CF4EEull || h == 0xE5C7F46D1B7FBDDFull);
}
```
- both drop points: line ~12004 `if (device_ps && (Lp3SkipPsListed(device_ps->hash) || Lp3SkipFlare(device_ps->hash))) [[unlikely]]`; line ~13879 `if (ps && (Lp3SkipPsListed(ps->hash) || Lp3SkipFlare(ps->hash))) [[unlikely]] {` and inside bump g_lp3_flare_dropped with relaxed load+store.
- export in namespace renut::gpu (outside anon): `uint64_t Lp3FlareDropped() { return g_lp3_flare_dropped.load(std::memory_order_relaxed); }`.
A3 render/ui_scale.cpp
- after lp3_renut_scene_end_ps (51-57, stays init-only): `REXCVAR_DEFINE_BOOL(lp3_renut_scene_end, true, "Banjo/Enhancements", "lp3-nx: use lp3_renut_scene_end_ps (the t29 arm-menu fix). Off: as test 28. Live")` + atomic g_lp3_scene_end{true} + callback.
- SceneEndPs (~299): after the static list initialiser (~320), before the loop: `if (!g_lp3_scene_end.load(std::memory_order_relaxed)) return false;`.

## Step B. Measurement feed (banjo_renut_tuning.cpp)
- before StatsGameFrame (1343): `namespace lp3::bench { void OnSwap(); }`; make `lp3::bench::OnSwap();` the first statement of StatsGameFrame, outside g_stats.mutex.
- file-scope `std::atomic<uint64_t> g_lp3_gpu_ns{0}, g_lp3_gpu_frames{0};` before StatsGpuFrame (1792); inside: fetch_add(uint64_t(ms*1e6)), fetch_add(1), relaxed. Never reset.
- end of file: `#include "lp3_bench_impl.h"`. Qualify namespaces of g_ab_draws (grep its definition), ProcessCpuMs, the new atomics, renut::gpu::Lp3FlareDropped (declare it in the impl).

## Step C. app/src/lp3_bench.h
```cpp
#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace lp3::bench {
struct Entry { int id = 0; std::string name, help, error; double seconds = 0; };
std::vector<Entry> List(const std::filesystem::path& file, std::string* error);
bool Start(const std::filesystem::path& file, int id, std::string* error);
void Abort(const char* why);
bool Active();
std::string LastStatus();   // "TEST 2 DONE" / "TEST 2 ABORTED: ..."
void OnSwap();              // game thread, every Swap
}
```

## Step D. app/src/lp3_bench_impl.h (port XMOW parts, English identifiers)
- Parser: xmow_bench.cpp 166-293 (ValorTexto, Numero, Leer). Keys id, name, help, live (must be true else "ONLY LIVE TESTS"), window_s (20, 1..600), settle_s (3, 0..60), repeat (1..10), end_with_control (true), steps. Steps expand ABAB...A (279-280); duplicate ids 285-291; missing file -> "NO LP3_BENCH.TOML BESIDE LP3.TOML".
- Validator: whitelist lp3_renut_skip_flare_veil, lp3_renut_occlusion_guest_box, lp3_renut_scene_end (bool, toml 'b'), lp3_renut_occlusion_budget_ms, lp3_renut_occlusion_wait_us (int, 'i'); rex::cvar::GetFlagInfo(name) must exist else "NOT IN THIS BUILD: x"; others "NOT A LIVE BENCH OPTION: x".
- Shared state: XMOW 300-311; Start = 1092-1120 minus input blocking; Abort = 1139-1154.
- Run struct: per window n, sum_ms, max_ms, std::array<uint32_t,801> histogram (0.25 ms bins), t_measure; baselines gpu_ns0, gpu_frames0, draws0, cpu_ms0, flare0; originals (GetFlagByName at start), target, results, retried.
- OnSwap: XMOW 1156-1342 simplified: dt from static previous steady_clock; take over a pending test (record originals, log START + one "original" line per cvar, 1219); abort -> Finish(false, reason); dt > 2000 ms -> Finish(false, "a gap of X s (HOME, sleep or a load)"); settle: frame > 250 ms restarts settle; at settle_s start measuring (523-543 without material/thread snapshots); measure 1303-1331: first stall restarts settle+window once, second marks window INVALID; skip first frame after the cut; end at window_s.
- EndMeasure: 545-643 without threads/material/capture: gpu_ms = dgpu_ns/1e6/max(dgpu_frames,1); draws = ddraws/n; cpu = dProcessCpuMs/n; flare = dLp3FlareDropped/n; read every target cvar back, a changed one -> INVALID (591-597).
- Helpers: ApplyValues = 474-490 without forced values; Percentile 495-504; Plus/BetaCf/PStudent/Paired = 668-735 verbatim; Summary = 852-945 without image verdict and jungle-draws warning; paired metrics fps, frame ms, GPU ms, all-threads CPU ms; drift line 940-945.
- Finish: 949-978 without overlay/input; restore originals with ApplyValues(nullptr); set LastStatus.
- Step lines carry `up {:.3f} s` (rex::lp3diag::UptimeS(), <rex/diag/lp3_diag.h>) + local time with ms. Prefix "[LP3 bench]", REXLOG_WARN.

## Step E. Menu (game_menu.h / .cpp)
- game_menu.h line 82: `enum Tab { kSettings, kAchievements, kP1, kP2, kP3, kP4, kTests, kTabCount };`; `#include "lp3_bench.h"`; members `std::vector<lp3::bench::Entry> tests_; std::string tests_error_; std::string tests_note_;`; `void DrawTests(); void ReloadTests();`.
- TabName (536): `if (i == 6) return "Tests";` before the controls return.
- ReloadTests(): `tests_ = lp3::bench::List(config_path_.parent_path() / "lp3_bench.toml", &tests_error_);` — call in Open() and whenever tab_ becomes kTests (after L/R handling 888-891 and on tab click 1026).
- RowCount (849): `if (tab_ == kTests) return std::max<int>(1, int(tests_.size()));`.
- Input block (904-913): guard `if (tab_ != kAchievements && tab_ != kTests)`; add `else if (tab_ == kTests && Pressed(confirm, ImGuiKey_Enter, ImGuiKey_None, false))` (move `confirm` out of the inner block): if Active(): Abort("stopped from the menu"), tests_note_ = "THE TEST WAS STOPPED; RESULTS IN THE LOG"; else if entry error empty and Start(file, id, &err): REXLOG_WARN("[LP3 bench] menu: test {} started", id), PopFont if pushed, BeginClose(); return; (as Start handling 882-887); else tests_note_ = "TEST <id> CANNOT RUN: " + err (or entry error).
- Draw (964-969): `else if (tab_ == kTests) DrawTests();` before the controls `else` (that else indexes controls_[tab_ - kP1] and would overrun).
- DrawTests: copy row drawing of DrawSettingsRows (1064-1096): rows "<id> <NAME> (~<N> MIN)", " !" when error; if Active() first line "A TEST IS RUNNING: A STOPS IT"; no tests -> tests_error_ or "NO TESTS IN THE FILE"; draw tests_note_ and LastStatus() under the rows.
- DrawFooter (after 1228): kTests case gives the selected test's help.

## Step F. tools/lp3_bench.toml
```toml
# lp3-nx bench: + and - together > Tests tab (L/R) > A starts the selected test; A on the tab again stops it.
# Live tests only: play normally in one spot. Each step sets its values, settles, measures; ABAB...A; all restored.
[[test]]
id = 1
name = "FLARE VEIL SKIP"
help = "LENS FLARE VEIL 2798DBD4 + E5C7F46D DRAWN / DROPPED. STAND FACING THE RIG'S LAMPS."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_skip_flare_veil = false }, { lp3_renut_skip_flare_veil = true }]

[[test]]
id = 2
name = "OCCLUSION BUDGET 400 / 50"
help = "OCCLUSION WAIT BUDGET 400 MS/S (TODAY) AGAINST 50 MS/S."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_occlusion_budget_ms = 400 }, { lp3_renut_occlusion_budget_ms = 50 }]

[[test]]
id = 3
name = "OCCLUSION BOX PATH"
help = "GUEST OCCLUSION BOXES (T28) ON / OFF."
live = true
window_s = 20
settle_s = 3
repeat = 3
steps = [{ lp3_renut_occlusion_guest_box = true }, { lp3_renut_occlusion_guest_box = false }]

[[test]]
id = 4
name = "ARM MENU SCENE END"
help = "CLOSE THIS MENU, OPEN THE ARM MENU IN THE FIRST SECONDS. T29 SCENE-END FIX ON / OFF."
live = true
window_s = 15
settle_s = 4
repeat = 3
steps = [{ lp3_renut_scene_end = true }, { lp3_renut_scene_end = false }]
```
Packaging: copy by hand to /switch/lp3-nx/lp3_bench.toml (send script put).

## Step G. Build check: queue only
powershell -NoProfile -ExecutionPolicy Bypass -File G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\fila\fila.ps1 -Nome "Lost Planet 3: build bench" -Sessao "Port Lost Planet 3" -Comando "& '<R>\tools\lp3_build_queue.ps1'"

## Result line format
[LP3 bench] test 1 'FLARE VEIL SKIP' START: 7 steps, settle 3 s, window 20 s, live
[LP3 bench] test 1 original lp3_renut_skip_flare_veil=false
[LP3 bench] test 1 step 2/7 lp3_renut_skip_flare_veil=true start (up 812.345 s, 23:41:07.120; settle 3 s, then 20 s)
[LP3 bench] test 1 step 2/7 ... end (...): 20.0 s, 512 frames, 25.60 fps, frame ms avg 39.06 p95 45.25 p99 50.00 max 61.3; GPU 36.20 ms/frame; 1834 draws/frame; CPU all threads 52.10 ms/frame; flare draws dropped 13.6/frame
[LP3 bench] test 1 result A ... (4 windows): fps 21.40 (20.9-22.0), frame 46.73 ms, p95 52.00, max 70.1, GPU 44.10 ms, 1850 draws, CPU 51.80 ms per frame
[LP3 bench] test 1 paired B ... - neighbouring A: fps +4.12 +- 0.23, t 31.40 (2 df), p ~ 0.001, signs 3/3: REAL; ...
[LP3 bench] test 1 control drift (last - first A): fps +0.30, GPU -0.20 ms
[LP3 bench] test 1 DONE: 7 steps, options restored

## Risks
- Flare skip only at FastDrawLocked and DrawStateLocked (same as skip_ps, comments ~12002/13876).
- Toggling scene_end mid-menu triggers the 30-frame resolution switch (~219 ms hitch): settle restart rule handles once.

## Review (Opus, 2026-11-28)
- Fixed: the live lp3_renut_scene_end check moved from SceneEndPs (cached per shader) to the mark in draw.cpp (SceneEndLive()).
- Known, not fixed: the atomic mirrors are only fed by SetFlagFromSource callbacks (lp3.toml, SetFlagByName); command-line / REX_* env values for these 5 cvars are ignored (PC only; the Switch uses lp3.toml).
