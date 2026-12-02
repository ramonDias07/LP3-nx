# Overlay recipe: FPS counter + bench progress (lp3-nx, after dc036913)

Written for the coder (Sonnet). Opus investigated; nothing here is built or tested yet. No new .cpp, no CMake change, no
toml defaults file change (`app/katamari_switch_defaults.toml` / `katamari_switch.toml` stay as they are). One new
header, included from one place.

## 0. What exists today (findings)

- **An FPS dialog already exists**: `FpsOverlayDialog` in `app/src/renut_engine/Fps.h` (the copy in
  `renut_engine/overlays/fps_overlay_dialog.h` is all commented out). `renut_app.h:124-128` creates it in
  `OnCreateDialogs` and sets `fpsManager.showFPS = REXCVAR_GET(banjo_show_fps)` **once, at start**. Its WantsFrame/OnDraw
  read `fpsManager->showFPS`, never the cvar again. The cvar is `banjo_show_fps` (`profiler/profiler.cpp:25`, default
  true, category "Nuts&Bolts/Profiler", help says "Read at start"); the built-in defaults set it false
  (`app/katamari_switch_defaults.toml:23`). Its only toggle is the `F1` bind (keyboard, PC only). It shows the "Shown"
  counter (display_sync, images shown) plus `cpuMS`/`gpuMS` globals that nothing sets in LP3 (0, so hidden).
- **L + R + Right is not an LP3 feature**: `sdk/src/input/switch/switch_input_driver.cpp:997-1026` sends the key `F4`
  = the SDK's `bind_settings` (`sdk/src/ui/rex_app.cpp:518`), which toggles the SDK `SettingsDialog`
  (`sdk/src/ui/overlay/settings_overlay.cpp`, every cvar by category, sets them live and `SaveConfig`s). The chord hook
  only logs `[LP3 menu] chord L + R + Right (advanced menu) detected` (`lp3_diag.h:308`). Test 30's log
  (`trabalho/diagnostico/logs-teste30/logs/lp3_001.log:61704-61711`) shows four F4 presses in 4 s (open/close/open/close).
- **Why the user saw nothing**: flipping `banjo_show_fps` in that SDK settings window changes the cvar, but the FPS
  dialog only looks at its own copy taken at start, so nothing appears live (and every F4 press toggles the settings
  window itself). Not fixed here; the new overlay below replaces it for LP3. Leave `banjo_show_fps` and the old dialog
  alone (both off by default; turning both on would put two counters in the top-left corner).
- **How an ImGui window draws while the port menu is closed** (the mechanism the old FPS dialog already uses):
  - Every `rex::ui::ImGuiDialog` registers itself with the SDK's single `ImGuiDrawer` in its constructor
    (`sdk/src/ui/imgui_dialog.cpp:58`).
  - Renut's `OverlayPump` (`app/src/renut_engine/gpu/overlay/app_integration.cpp:46-79`) queues
    `RecordSdkMenus -> ImGuiDrawer::Draw` on the UI thread every ~16 ms; Present draws the last recording
    (`Video::SetOverlayHook`). No game thread involvement.
  - `ImGuiDrawer::Draw` (`sdk/src/ui/imgui_drawer.cpp:471-488`, `ui_skip_hidden_dialogs`) builds **no** ImGui frame
    unless some dialog's `WantsFrame()` is true; then `RecordSdkMenus` clears the last recording, so a dialog that
    stops wanting frames disappears from the screen. A frame costs ~0.2 ms of UI thread (comment at imgui_dialog.h:49).
  - Game input is gated only by `rex::ui::GameInputBlocked()` (the game menu) and the SDK's own four overlays
    (`rex_app.cpp:338-351`). An app dialog with `ImGuiWindowFlags_NoInputs | NoNav` never takes the pads.
- **Data sources (all already in the build)**:
  - Game frames: `lp3::bench::OnSwap()` runs on the game thread at every `D3DDevice_Swap`
    (`banjo_renut_tuning.cpp:1344-1345`, via `frame_stats::OnGameFrame`). Same "fps" the bench measures.
  - GPU time: `banjo::renut_gpu::g_lp3_gpu_ns` / `g_lp3_gpu_frames` (`banjo_renut_tuning.cpp:1795`, external linkage,
    monotonic, fed by timestamp queries that are always on: `video.cpp:841-855`). Cheap: two relaxed loads.
  - Bench state: `lp3_bench_impl.h` (game thread owns `g_run`; `g_mutex` guards `g_status`/`g_pending`).
- XMOW's overlay (`xmow_bench.cpp:468`, `rex::ui::AvisarSuperposicion`) is an SDK of its own that LP3 does not have;
  not used. Only its idea is kept: a step line, and DONE / ABORTED shown for a while after the end.

## 1. Design

- New cvars (defined in `game_menu.cpp`, next to `menu_color`):
  - `lp3_show_fps` bool, default `false`, live. Settings tab row "FPS counter", written to `lp3.toml` like the others.
  - `lp3_overlay_corner` int32, default `0` (0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right), live, toml only
    (no menu row).
- New header `app/src/lp3_overlay.h`: class `lp3::overlay::OverlayDialog : rex::ui::ImGuiDialog`, created in
  `RenutApp::OnCreateDialogs`. UI thread only.
  - `WantsFrame()` = `lp3_show_fps || bench::Active() || bench::StatusAgeS() < 5`.
  - Hidden while the game menu is open (a `std::function<bool()>` from renut_app.h: `game_menu_->WantsFrame()`).
  - Samples twice a second: FPS = Swaps / s, GPU ms = GPU ns / GPU frames over the same 0.5 s.
  - Bench line, shown whenever a test is active (even with `lp3_show_fps` off):
    `TEST n  step k/N  settle|measure  mm:ss left` and a thin bar under it; after the end `LastStatus()`
    ("TEST n DONE" / "TEST n ABORTED: REASON") for 5 s.
- Game thread -> UI thread: the bench publishes a seqlock of atomics at each Swap while a test runs (`Publish`), the
  UI thread reads a consistent copy with `GetProgress()`. FPS/GPU come from monotonic atomic counters
  (`FrameTotals`). `LastStatus()` (mutex) is read only at the 2 Hz sample, never per frame. Nothing new on the game
  thread when no test runs except one `fetch_add` per Swap.

## 2. Edits

### 2.1 `app/src/lp3_bench.h` (API)

Add `#include <cstdint>` to the includes and, inside `namespace lp3::bench`, after `void OnSwap();`:

```cpp
// lp3-nx (2026-11-28, overlay): what the corner overlay (lp3_overlay.h) shows; any thread.
struct Progress {
  bool running = false;    // a test has taken its first Swap (Active() is already true before that)
  bool measuring = false;  // false: settling
  int id = 0, step = 0, steps = 0;  // step counts from 1
  double left_s = 0;       // estimated seconds to the end (settle + window per step left)
  double fraction = 0;     // 0..1 of the whole test
};
Progress GetProgress();
double StatusAgeS();  // seconds since LastStatus() was last set (DONE / ABORTED); 1e9 when never
void FrameTotals(uint64_t* swaps, uint64_t* gpu_ns, uint64_t* gpu_frames);  // monotonic counters since the start
```

### 2.2 `app/src/lp3_bench_impl.h` (engine)

a) In the block `// ---- Shared between the menu (any thread) and the game thread ----` (after
`std::atomic<bool> g_abort{false};`, ~line 206) add:

```cpp
// lp3-nx (2026-11-28, overlay): the running test's progress for lp3_overlay.h. A seqlock of atomics: the game thread
// writes it at each Swap while a test runs (Publish), any thread reads a consistent copy (GetProgress).
std::atomic<uint32_t> g_p_seq{0};
std::atomic<bool> g_p_running{false}, g_p_measuring{false};
std::atomic<int32_t> g_p_id{0}, g_p_step{0}, g_p_steps{0}, g_p_left_ms{0}, g_p_frac{0};  // g_p_frac: 0..10000
std::atomic<uint64_t> g_swaps{0};     // every Swap since the start (the overlay's FPS)
std::atomic<int64_t> g_status_ms{0};  // SteadyMs() when g_status was last set; 0 = never
int64_t SteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
```

b) Right after `Run* g_run = nullptr;` (~line 239), still inside the anonymous namespace:

```cpp
// lp3-nx (2026-11-28, overlay): game thread, after each Swap's step while a test runs (and once after it ends).
void Publish(Clock::time_point now) {
  const Run* c = g_run;
  const uint32_t s = g_p_seq.load(std::memory_order_relaxed);
  g_p_seq.store(s + 1, std::memory_order_relaxed);  // odd: being written
  std::atomic_thread_fence(std::memory_order_release);
  if (!c || c->p.steps.empty()) {
    g_p_running.store(false, std::memory_order_relaxed);
  } else {
    const double per = c->p.settle_s + c->p.window_s;
    const double total = std::max(0.001, per * double(c->p.steps.size()));
    const double in_phase = std::max(0.0, std::chrono::duration<double>(now - c->t_phase).count());
    double done = per * double(std::min(c->step, c->p.steps.size()));
    done += c->phase == Phase::kSettle ? std::min(in_phase, c->p.settle_s)
                                       : c->p.settle_s + std::min(in_phase, c->p.window_s);
    done = std::clamp(done, 0.0, total);
    g_p_id.store(c->p.id, std::memory_order_relaxed);
    g_p_step.store(int32_t(std::min(c->step + 1, c->p.steps.size())), std::memory_order_relaxed);
    g_p_steps.store(int32_t(c->p.steps.size()), std::memory_order_relaxed);
    g_p_measuring.store(c->phase == Phase::kMeasure, std::memory_order_relaxed);
    g_p_left_ms.store(int32_t((total - done) * 1000.0), std::memory_order_relaxed);
    g_p_frac.store(int32_t(done / total * 10000.0), std::memory_order_relaxed);
    g_p_running.store(true, std::memory_order_relaxed);
  }
  g_p_seq.store(s + 2, std::memory_order_release);  // even: done
}
```

(A settle restarted by a stall moves the bar back a little: that is the truth, leave it.)

c) In `Finish(...)`, inside the existing lock, right after `g_status = status;`:

```cpp
    g_status_ms.store(SteadyMs(), std::memory_order_release);  // lp3-nx (overlay): shown for 5 s
```

d) In `Abort(...)`, in the `if (g_pending)` branch, right after the `g_status = fmt::format(...)` line: the same line.

e) Rename the current `void OnSwap() {` (~line 628) to `static void OnSwapStep() {` (body unchanged) and add after it:

```cpp
void OnSwap() {
  g_swaps.fetch_add(1, std::memory_order_relaxed);  // lp3-nx (overlay): the FPS counter's frames
  OnSwapStep();
  // lp3-nx (overlay): the progress while a test runs, and once more after it ends (running = false).
  if (g_run || g_p_running.load(std::memory_order_relaxed)) Publish(Clock::now());
}
```

f) After `std::string LastStatus() {...}` add the three public functions:

```cpp
Progress GetProgress() {
  Progress p;
  for (int tries = 0; tries < 8; ++tries) {
    const uint32_t s1 = g_p_seq.load(std::memory_order_acquire);
    if (s1 & 1u) continue;
    p.running = g_p_running.load(std::memory_order_relaxed);
    p.measuring = g_p_measuring.load(std::memory_order_relaxed);
    p.id = g_p_id.load(std::memory_order_relaxed);
    p.step = g_p_step.load(std::memory_order_relaxed);
    p.steps = g_p_steps.load(std::memory_order_relaxed);
    p.left_s = double(g_p_left_ms.load(std::memory_order_relaxed)) / 1000.0;
    p.fraction = double(g_p_frac.load(std::memory_order_relaxed)) / 10000.0;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (g_p_seq.load(std::memory_order_relaxed) == s1) break;  // a consistent copy
  }
  return p;  // after 8 torn reads: the last one (the next sample, 0.5 s later, gets a clean one)
}

double StatusAgeS() {
  const int64_t t = g_status_ms.load(std::memory_order_acquire);
  return t ? double(SteadyMs() - t) / 1000.0 : 1e9;
}

void FrameTotals(uint64_t* swaps, uint64_t* gpu_ns, uint64_t* gpu_frames) {
  *swaps = g_swaps.load(std::memory_order_relaxed);
  *gpu_ns = banjo::renut_gpu::g_lp3_gpu_ns.load(std::memory_order_relaxed);  // banjo_renut_tuning.cpp:1795
  *gpu_frames = banjo::renut_gpu::g_lp3_gpu_frames.load(std::memory_order_relaxed);
}
```

`Clock`, `SteadyMs`, `g_*` are in the anonymous namespace of the same TU (this file is included once, at the end of
`banjo_renut_tuning.cpp`, after `g_lp3_gpu_ns` is defined), so all of this is visible here and nowhere else.

### 2.3 `app/src/game_menu.cpp` (cvars + Settings row)

a) After the `REXCVAR_DEFINE_INT32(menu_background_opacity, ...)` definition (~line 59):

```cpp
// lp3-nx (2026-11-28, the user: an FPS counter turned on and off from the quick menu; lp3_overlay.h draws it).
REXCVAR_DEFINE_BOOL(lp3_show_fps, false, "LP3/Overlay",
                    "A small counter in a corner while playing: the game's frames per second and the GPU's time per "
                    "frame, updated twice a second. The quick menu's Settings tab turns it on and off");
REXCVAR_DEFINE_INT32(lp3_overlay_corner, 0, "LP3/Overlay",
                     "The corner of the FPS counter and of the bench's progress: 0 top-left, 1 top-right, 2 bottom-left, "
                     "3 bottom-right")
    .range(0, 3);
```

b) In `MakeSettings`, after the `menu_background_opacity` block (the `{ ... add(T_MENUOPACITY ...); }` ending ~line 446)
and **before** `if (g_game_rows)`:

```cpp
  // lp3-nx (2026-11-28): the FPS counter (lp3_overlay.h). English only, as the Tests tab (no id in game_menu_text.h).
  if (rex::cvar::GetFlagInfo("lp3_show_fps")) {
    Setting x;
    x.label = "FPS counter";
    x.key = "lp3_show_fps";
    x.choices = on_off();  // 0 On, 1 Off
    x.default_choice = 1;  // Off
    x.help = "Frames per second and the GPU's time per frame in a corner while playing (lp3_overlay_corner in the "
             "config file picks the corner)";
    s.push_back(std::move(x));
  }
```

`restart` stays false (applied at once through `Apply -> SetFlagByName`), `always_in_file` stays true (the close writes
`lp3_show_fps = true|false` into lp3.toml through `UpdateConfigFile`, top-level key, no comments). `CurrentRaw` reads
"true"/"false", which match the choices' raw values, so `LoadValues` finds the row's value with no special case.

### 2.4 New `app/src/lp3_overlay.h`

```cpp
// lp3-nx (2026-11-28, the user: an FPS counter from the quick menu, and the bench's progress on screen): a small ImGui
// window in a corner while the game menu is closed. Header only, included once by renut_app.h (no new .cpp: a CMake
// change would run the 50-minute code generation again). Drawn by the SDK's ImGuiDrawer on the UI thread (Renut's
// OverlayPump, ~60 Hz); it takes no input (NoInputs, NoNav) and the game's pads are gated only by GameInputBlocked() and
// the SDK's own overlays (rex_app.cpp, SetActiveCallback), so it never holds the game's buttons. Its numbers are sampled
// twice a second from atomics the game thread keeps (lp3::bench::FrameTotals, GetProgress; lp3_bench_impl.h).
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

#include "imgui.h"
#include "lp3_bench.h"
#include "renut_engine/overlays/app_imgui.h"  // AppImGuiReady (port 66)

REXCVAR_DECLARE(bool, lp3_show_fps);           // game_menu.cpp
REXCVAR_DECLARE(int32_t, lp3_overlay_corner);  // game_menu.cpp

namespace lp3::overlay {

class OverlayDialog final : public rex::ui::ImGuiDialog {
 public:
  static constexpr double kStatusS = 5.0;  // DONE / ABORTED stays this long

  OverlayDialog(rex::ui::ImGuiDrawer* drawer, std::function<bool()> menu_open)
      : rex::ui::ImGuiDialog(drawer), menu_open_(std::move(menu_open)) {}

  // Cheap: called by the drawer at every pump tick. While false the drawer builds no ImGui frame at all.
  bool WantsFrame() const override {
    return REXCVAR_GET(lp3_show_fps) || lp3::bench::Active() || lp3::bench::StatusAgeS() < kStatusS;
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    const bool fps_on = REXCVAR_GET(lp3_show_fps);
    const bool bench = lp3::bench::Active();
    const bool status = !bench && lp3::bench::StatusAgeS() < kStatusS;
    if (!fps_on && !bench && !status) {
      have_ = false;  // a new baseline next time
      return;
    }
    if (!AppImGuiReady()) return;
    if (menu_open_ && menu_open_()) return;  // the game menu is up (or closing): nothing in the corner
    Sample(bench, status);
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("[LP3 overlay] first drawn: fps counter {}, bench {}, corner {}", fps_on ? "on" : "off",
                  bench ? "running" : "idle", int(REXCVAR_GET(lp3_overlay_corner)));
    }

    const float scale = std::max(1.0f, io.DisplaySize.y / 720.0f);
    const float margin = 8.0f * scale;
    const int corner = std::clamp(int(REXCVAR_GET(lp3_overlay_corner)), 0, 3);
    const bool right = (corner & 1) != 0, bottom = (corner & 2) != 0;
    ImGui::SetNextWindowPos(ImVec2(right ? io.DisplaySize.x - margin : margin,
                                   bottom ? io.DisplaySize.y - margin : margin),
                            ImGuiCond_Always, ImVec2(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f));
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::PushFont(nullptr, 17.0f * scale);  // ImGui 1.92.5: nullptr keeps the current font, changes the size
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f * scale, 3.0f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f * scale));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##lp3_overlay", nullptr, flags)) {
      if (fps_on) {
        if (!valid_) {
          ImGui::TextUnformatted("-- FPS");
        } else {
          const ImVec4 col = fps_ >= 29.0   ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f)
                             : fps_ >= 20.0 ? ImVec4(1.0f, 0.9f, 0.2f, 1.0f)
                                            : ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
          if (gpu_ms_ >= 0.0)
            ImGui::TextColored(col, "%.0f FPS  GPU %.1f ms", fps_, gpu_ms_);
          else
            ImGui::TextColored(col, "%.0f FPS", fps_);
        }
      }
      if (bench) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s", bench_line_);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float w = std::max(ImGui::CalcTextSize(bench_line_).x, 120.0f * scale);
        const float h = std::max(2.0f, 3.0f * scale);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(255, 255, 255, 60));
        dl->AddRectFilled(p0, ImVec2(p0.x + w * frac_, p0.y + h), IM_COL32(255, 215, 50, 230));
        ImGui::Dummy(ImVec2(w, h));
      } else if (status) {
        const bool done = status_.find("DONE") != std::string::npos;
        ImGui::TextColored(done ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "%s",
                           status_.c_str());
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
  }

 private:
  using Clock = std::chrono::steady_clock;

  // Twice a second: the figures and the texts (LastStatus takes the bench's mutex: never per frame).
  void Sample(bool bench, bool status) {
    const Clock::time_point now = Clock::now();
    const double since = have_ ? std::chrono::duration<double>(now - last_).count() : 1e9;
    if (have_ && since < 0.5) return;
    uint64_t swaps = 0, gpu_ns = 0, gpu_frames = 0;
    lp3::bench::FrameTotals(&swaps, &gpu_ns, &gpu_frames);
    if (have_ && since < 1.5) {
      fps_ = double(swaps - swaps0_) / since;
      const uint64_t frames = gpu_frames - gpu_frames0_;
      gpu_ms_ = frames ? double(gpu_ns - gpu_ns0_) / 1e6 / double(frames) : -1.0;
      valid_ = true;
    } else {
      valid_ = false;  // the first sample, or not drawn for a while (menu open, HOME): a new baseline
    }
    have_ = true;
    last_ = now;
    swaps0_ = swaps;
    gpu_ns0_ = gpu_ns;
    gpu_frames0_ = gpu_frames;
    if (bench) {
      const lp3::bench::Progress p = lp3::bench::GetProgress();
      if (!p.running) {
        std::snprintf(bench_line_, sizeof(bench_line_), "TEST starting");
        frac_ = 0.0f;
      } else {
        const int left = std::max(0, int(p.left_s + 0.5));
        std::snprintf(bench_line_, sizeof(bench_line_), "TEST %d  step %d/%d  %s  %02d:%02d left", p.id, p.step,
                      p.steps, p.measuring ? "measure" : "settle", left / 60, left % 60);
        frac_ = float(std::clamp(p.fraction, 0.0, 1.0));
      }
    }
    if (status) status_ = lp3::bench::LastStatus();
  }

  std::function<bool()> menu_open_;
  bool have_ = false, valid_ = false, logged_ = false;
  Clock::time_point last_{};
  uint64_t swaps0_ = 0, gpu_ns0_ = 0, gpu_frames0_ = 0;
  double fps_ = 0.0, gpu_ms_ = -1.0;
  char bench_line_[96] = {};
  float frac_ = 0.0f;
  std::string status_;
};

}  // namespace lp3::overlay
```

Notes for this file:
- The menu being open makes `OnDraw` return before `Begin`, but `WantsFrame` may still be true: the drawer builds the
  frame for the menu anyway, so that costs nothing extra.
- Because `Sample` runs only from `OnDraw`, the status line is refreshed at the first sample after the end; at most
  0.5 s late. The fresh `status_` is read when `status` is true at that sample, so the line is never stale from an
  older test.
- `menu_open_` is called on the UI thread, the same thread that owns the game menu: no race.

### 2.5 `app/src/renut_app.h`

a) After `#include "lp3_diag.h"   ...` (line 24):

```cpp
#include "lp3_overlay.h"  // lp3-nx (2026-11-28): the FPS counter and the bench's progress, in a corner
```

b) In `OnCreateDialogs`, after `drawer->AddDialog(profiler_dialog_.get());` (line 132) and before the game menu:

```cpp
        // lp3-nx (2026-11-28): the corner overlay (lp3_show_fps, the bench's progress). Hidden while the game menu is
        // up; its constructor attaches it (WantsFrame keeps it free while there is nothing to show).
        lp3_overlay_ = std::make_unique<lp3::overlay::OverlayDialog>(
            drawer, [this] { return game_menu_ && game_menu_->WantsFrame(); });
```

c) In the private members, **after** `std::unique_ptr<blur::GameMenuDialog> game_menu_;` (so it is destroyed first and
never asks a destroyed menu):

```cpp
    std::unique_ptr<lp3::overlay::OverlayDialog> lp3_overlay_;  // lp3-nx (2026-11-28)
```

It is inside the `banjo::renut_gpu::Active()` early return of `OnCreateDialogs`, like the other dialogs: with the
emulated renderer there is no overlay (same as today).

## 3. Do not

- Add a .cpp, touch CMakeLists, or edit the defaults tomls (the menu writes the player's key on close).
- Make the old `FpsOverlayDialog` / `banjo_show_fps` drive the new one; leave both alone.
- Call `LastStatus()` or take any mutex in `WantsFrame` / per frame.
- Write commented suggestions into any toml.
- Log per frame. The only new log line is the one-time `[LP3 overlay] first drawn ...`.

## 4. Verify

1. Static, before building (seconds, no queue): Grep in `app/src` for `lp3_show_fps` (expect: game_menu.cpp define +
   row, lp3_overlay.h declare/uses), `OnSwapStep` (one definition, one call), `g_status_ms.store` (two: Finish and
   Abort), `lp3_overlay.h` (one include, renut_app.h). Read the diff once against this recipe.
2. Build: copy `tools/lp3_build_t30.ps1` to `tools/lp3_build_t31.ps1` (change only the test number / output name) and
   run it through the queue (`fila.ps1 -Nome "Lost Planet 3: build t31" ... -Comando "& '<path>\lp3_build_t31.ps1'"`).
   Expected: only main.cpp, game_menu.cpp and banjo_renut_tuning.cpp recompile; no code generation step. If the code
   generation starts, stop and report (something touched CMake).
3. Code review by Opus with clean context (the plan's rule) before sending anything.
4. Console test (the caller sends the NRO; keep it to 2-3 steps):
   - Step 1: `+` and `-` -> Settings -> "FPS counter" -> On -> `+` to close. Expected: a small line top-left
     "30 FPS  GPU 2x.x ms", changing twice a second, game input normal (walk, shoot). Log: `[LP3 overlay] first drawn:
     fps counter on`, `game menu: 1 setting(s) written`. lp3.toml has `lp3_show_fps = true`.
   - Step 2: `+` and `-` -> Tests -> A on a short test. Expected: under the FPS line, "TEST n  step 1/N  settle  mm:ss
     left" with a filling yellow bar, "measure" after the settle; at the end "TEST n DONE" in green for 5 s, then only
     the FPS line. (Abort from the Tests tab: "TEST n ABORTED: STOPPED FROM THE MENU" in red for 5 s from the abort,
     so close the menu right away to see it.)
   - Step 3 (optional): menu -> FPS counter Off -> close: nothing in the corner. Restart the game: the setting is kept.
5. Bench fairness: with the overlay up the UI thread builds an ImGui frame every pump tick (~0.2 ms UI thread, plus a
   tiny overlay draw in Present) during every step alike, so A/B results stay comparable; absolute numbers may differ a
   hair from t30's runs, which had no overlay.
