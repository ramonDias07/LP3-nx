# Recipe: shader compile notice + overlay fixes (lp3-nx, after 7e3e6bb5)

Written for the coder (Sonnet). Opus investigated; nothing here is built or tested. No new .cpp, no CMake change, no
defaults toml change. Files touched: `app/thirdparty/plume/plume_deko3d.h`, `app/thirdparty/plume/plume_deko3d.cpp`,
`app/src/renut_engine/gpu/banjo_renut_deko3d.h`, `app/src/renut_engine/gpu/banjo_renut_deko3d.cpp`,
`app/src/game_menu.cpp`, `app/src/lp3_overlay.h` (whole file replaced, section 6).

Three changes in one commit:
1. The shader compile notice (new cvar `lp3_shader_notice`, default true, its own Settings row).
2. Review fix: `Sample()` throttle showed the previous test's bench/status line for up to 0.5 s.
3. The user's extra request: no window background (like X-Men's): transparent, the text drawn with a black outline.

## 0. Findings

- Every run-time uam compile goes through the single uam thread `Deko3DDevice::compileWorker()`
  (`plume_deko3d.cpp:2092-2319`). Jobs reach its `compileQueue` from two places only:
  - `Deko3DDevice::compile()` (`:2365-2412`): a **blocking** compile, the caller waits on `compileDone` for
    `job.done`. Called only from `loadVariant` (`:2888`). `job.drawWaits` = a drawing thread waits ("BLOCKING (a draw
    waits)", the hitch); otherwise the prebuild thread waits ("blocking (prebuild waits)"). Urgent variants
    (`t_urgentVariants`) also come here.
  - `Deko3DDevice::queueAsync()` (`:2687-2726`): an **async** job (`new CompileJob`, deleted by the worker). With
    `cached == true` it is a DKSH cache read (milliseconds, not a compile); if the read misses in the worker
    (`:2202`, `job->ownDksh.clear()`) it falls through and is compiled like any other.
- Worker end of a job: async -> `finishAsync(job); delete job;` (cache hit at `:2198-2199`, compile at `:2299-2300`;
  a failed compile also ends there: `finishAsync` counts the failure). Blocking -> `job->done = true` under
  `compileMutex` + `compileDone.notify_all()` (`:2306-2313`); failure is `job->ok = false`, same path.
- Shutdown (`~Deko3DDevice`, `:1298-1306`): `compileStop = true`; the worker finishes the job it is running, then
  leaves its loop (`:2164-2165`, `:2186-2187`) with jobs still in `compileQueue` (async ones are leaked, blocking
  waiters never wake: existing behaviour, untouched). Those left jobs must be uncounted (section 2, step F).
- The uam self-test (`:2139`) calls `uam::compile` directly, not a job: not counted (right).
- The "uam N compiles" of the 10 s report is `g_deko3dStats.shaderCompiles` (`banjo_renut_deko3d.cpp:918-933`), a
  running total, not an in-flight count: useless for the notice. A new counter is needed.
- `plume_deko3d.h` is only compiled with `PLUME_DEKO3D` (the Switch). `lp3_overlay.h` (included by `renut_app.h`,
  every platform) must not include it: the accessor goes into `banjo_renut_deko3d.h` (plain std headers only), whose
  .cpp already has an `#if defined(PLUME_DEKO3D) ... #else` pair (`banjo_renut_deko3d.cpp:517`, `:956-962`) for the
  stub. Namespace: `banjo::renut_gpu::deko3d`.
- `ImGuiDrawer::Draw` (`sdk/src/ui/imgui_drawer.cpp:473-475`) does `wanted = wanted || dialog->WantsFrame();`: it
  **short-circuits**, so our `WantsFrame` is not called while another dialog (or our own fps flag) already wants a
  frame. The notice's state machine is therefore updated from both `WantsFrame` and `OnDraw` (both on the UI thread).

Counting rule: a job is counted from the moment it is a compile (queued as one, or a cache read that turned into one)
until it is done, failed, or dropped at shutdown. A per-job flag `counted` makes every +1/-1 idempotent.

## 1. `app/thirdparty/plume/plume_deko3d.h`

a) In `struct CompileJob` (~line 834), after the line `bool background = false;  // asked by a thread ...`, add:

```cpp
            // lp3-nx (2026-11-28, the shader notice): counted in g_deko3dCompilesInFlight (countCompile /
            // uncountCompile; under compileMutex while queued, by its owner once out of the queue).
            bool counted = false;
```

b) After `void Deko3DSetProvisionalCount(bool on);` (~line 1161), add:

```cpp
    // lp3-nx (2026-11-28, the shader notice, lp3_overlay.h): uam compiles queued or running now, blocking ones (a draw
    // or the prebuild waits) included, cache reads not. Any thread.
    extern std::atomic<int> g_deko3dCompilesInFlight;
```

## 2. `app/thirdparty/plume/plume_deko3d.cpp`

A) Definition: after `void Deko3DSetProvisionalCount(bool on) { g_deko3dProvisionalCount = on; }` (~line 2525):

```cpp
    std::atomic<int> g_deko3dCompilesInFlight{0};  // lp3-nx (2026-11-28): plume_deko3d.h
```

B) Helpers: immediately before `    void Deko3DDevice::compileWorker() {` (~line 2092):

```cpp
    // lp3-nx (2026-11-28, the shader notice): a job is in g_deko3dCompilesInFlight once while it is a compile (queued or
    // running), out of it once done, failed or dropped at shutdown. The flag makes both idempotent.
    static void countCompile(Deko3DDevice::CompileJob *job) {
        if (!job->counted) {
            job->counted = true;
            g_deko3dCompilesInFlight.fetch_add(1, std::memory_order_relaxed);
        }
    }
    static void uncountCompile(Deko3DDevice::CompileJob *job) {
        if (job->counted) {
            job->counted = false;
            g_deko3dCompilesInFlight.fetch_sub(1, std::memory_order_relaxed);
        }
    }
```

C) `queueAsync` (+1, async compiles only): after the block

```cpp
            job->source = &job->ownSource;
            job->dksh = &job->ownDksh;
            job->log = &job->ownLog;
```

add (still under `compileMutex`):

```cpp
            if (!cached)
                countCompile(job);  // lp3-nx (2026-11-28): a compile; a cache read is counted only if it becomes one
```

D) Worker, cache-read path (~lines 2193-2203). Replace

```cpp
                    job->ok = true;
                    finishAsync(job);
                    delete job;
                    continue;
                }
                job->ownDksh.clear();  // gone from the file (a failed write): compiled as any other
```

with

```cpp
                    job->ok = true;
                    finishAsync(job);
                    uncountCompile(job);  // lp3-nx (2026-11-28): never counted (a read); kept for symmetry
                    delete job;
                    continue;
                }
                job->ownDksh.clear();  // gone from the file (a failed write): compiled as any other
                countCompile(job);     // lp3-nx (2026-11-28): the read became a compile
```

E) Worker, async compile done or failed (~lines 2299-2300). Replace

```cpp
                job->ownLog = std::move(r.log);
                finishAsync(job);
                delete job;
```

with

```cpp
                job->ownLog = std::move(r.log);
                finishAsync(job);
                uncountCompile(job);  // lp3-nx (2026-11-28): done or failed (finishAsync counted a failure)
                delete job;
```

(The blocking jobs are uncounted by their waiter, step G, not here.)

F) Worker, shutdown drain. Replace the tail of `compileWorker`

```cpp
            compileDone.notify_all();
        }
        uam::shutdown();
```

with

```cpp
            compileDone.notify_all();
        }
        {  // lp3-nx (2026-11-28, the shader notice): the jobs the stop left in the queue are not compiling any more
            std::lock_guard<std::mutex> lock(compileMutex);
            for (CompileJob *left : compileQueue)
                uncountCompile(left);
        }
        uam::shutdown();
```

(Do not delete or erase them: existing behaviour stays.)

G) `Deko3DDevice::compile()` (blocking, +1 and -1 by the waiter). In the first locked block replace

```cpp
            auto at = std::find_if(compileQueue.begin(), compileQueue.end(), [](const CompileJob *j) { return j->async; });
            compileQueue.insert(at, &job);
```

with

```cpp
            auto at = std::find_if(compileQueue.begin(), compileQueue.end(), [](const CompileJob *j) { return j->async; });
            countCompile(&job);  // lp3-nx (2026-11-28): a blocking compile (the hitch the notice is about)
            compileQueue.insert(at, &job);
```

and after the wait replace

```cpp
        compileDone.wait(lock, [&] { return job.done; });
        if (lend) {
```

with

```cpp
        compileDone.wait(lock, [&] { return job.done; });
        uncountCompile(&job);  // lp3-nx (2026-11-28): done or failed (job.ok), under compileMutex like the drain
        if (lend) {
```

Every access to a queued job's `counted` is under `compileMutex` (C, F, G); D and E touch jobs the worker already
took out of the queue (nobody else sees them). So the flag needs no atomic.

## 3. `app/src/renut_engine/gpu/banjo_renut_deko3d.h`

After `std::string CacheIoReport();` (~line 47), add:

```cpp
// lp3-nx (2026-11-28, the shader notice; lp3_overlay.h): the uam compiles queued or running now (a draw's, the
// prebuild's and the background ones; cache reads not counted). Any thread, one relaxed load; 0 without deko3d.
int CompilesInFlight();
```

## 4. `app/src/renut_engine/gpu/banjo_renut_deko3d.cpp`

a) In the `PLUME_DEKO3D` block, right after

```cpp
std::string Report() {
  const plume::Deko3DStats &st = plume::GetDeko3DStats();
  return ReportBody(st, st.shaderCompiles) + BarrierCauses();
}
```

add:

```cpp
// lp3-nx (2026-11-28, the shader notice): plume_deko3d.cpp g_deko3dCompilesInFlight.
int CompilesInFlight() { return std::max(0, plume::g_deko3dCompilesInFlight.load(std::memory_order_relaxed)); }
```

b) In the `#else` block, after `std::string Report() { return {}; }`:

```cpp
int CompilesInFlight() { return 0; }
```

## 5. `app/src/game_menu.cpp`

a) After the `lp3_overlay_corner` definition (`.range(0, 3);`, line 68):

```cpp
// lp3-nx (2026-11-28, the user: a notice on screen while the game compiles shaders it did not know; lp3_overlay.h).
REXCVAR_DEFINE_BOOL(lp3_shader_notice, true, "LP3/Overlay",
                    "A line in the overlay's corner while the game compiles shaders it did not have yet (each one can "
                    "hold the game 100-150 ms): how many are left, then DONE for 3 s. Apart from the FPS counter; the "
                    "quick menu's Settings tab turns it on and off");
```

b) In `MakeSettings`, right after the `lp3_show_fps` row's closing `}` (line 466) and before `if (g_game_rows)`:

```cpp
  // lp3-nx (2026-11-28): the shader compile notice (lp3_overlay.h). English only, as the FPS counter row.
  if (rex::cvar::GetFlagInfo("lp3_shader_notice")) {
    Setting x;
    x.label = "Shader compile notice";
    x.key = "lp3_shader_notice";
    x.choices = on_off();  // 0 On, 1 Off
    x.default_choice = 0;  // On
    x.help = "A line in the corner while the game compiles new shaders (short hitches): press START to pause and let "
             "them finish";
    s.push_back(std::move(x));
  }
```

Live (`restart` false), written to lp3.toml on close like the FPS row (`lp3_shader_notice = true|false`).

## 6. `app/src/lp3_overlay.h` (replace the whole file)

Changes against 7e3e6bb5: the notice (state machine `UpdateNotice`, called from `WantsFrame` and `OnDraw`); `Sample`
forced when `bench` or `status` turns on, and the FPS figures kept on their own 0.5 s period (a forced sample only
refreshes the texts, so it never computes FPS over a few milliseconds); no background (`NoBackground`, no
`SetNextWindowBgAlpha`) and every line drawn by `OutlinedText` (black at four 1-px offsets, then the colour); the bar
gets a dark backing.

```cpp
// lp3-nx (2026-11-28, the user: an FPS counter from the quick menu, the bench's progress on screen, and a notice while
// the game compiles shaders it did not know): a small ImGui window in a corner while the game menu is closed, with no
// background (text with a black outline, as X-Men's). Header only, included once by renut_app.h (no new .cpp: a CMake
// change would run the 50-minute code generation again). Drawn by the SDK's ImGuiDrawer on the UI thread (Renut's
// OverlayPump, ~60 Hz); it takes no input (NoInputs, NoNav) and the game's pads are gated only by GameInputBlocked() and
// the SDK's own overlays (rex_app.cpp, SetActiveCallback), so it never holds the game's buttons. Its numbers are sampled
// twice a second from atomics the game thread keeps (lp3::bench::FrameTotals, GetProgress; lp3_bench_impl.h); the
// notice's count (plume's g_deko3dCompilesInFlight, via deko3d::CompilesInFlight) four times a second.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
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
#include "renut_engine/gpu/banjo_renut_deko3d.h"  // CompilesInFlight (lp3-nx, the shader notice)
#include "renut_engine/overlays/app_imgui.h"       // AppImGuiReady (port 66)

REXCVAR_DECLARE(bool, lp3_show_fps);           // game_menu.cpp
REXCVAR_DECLARE(int32_t, lp3_overlay_corner);  // game_menu.cpp
REXCVAR_DECLARE(bool, lp3_shader_notice);      // game_menu.cpp

namespace lp3::overlay {

class OverlayDialog final : public rex::ui::ImGuiDialog {
 public:
  static constexpr double kStatusS = 5.0;         // DONE / ABORTED stays this long
  static constexpr double kNoticeDoneS = 3.0;     // "NEW SHADERS: DONE" stays this long
  static constexpr double kNoticeRefreshS = 0.25; // the count shown, refreshed 4x a second

  OverlayDialog(rex::ui::ImGuiDrawer* drawer, std::function<bool()> menu_open)
      : rex::ui::ImGuiDialog(drawer), menu_open_(std::move(menu_open)) {}

  // Cheap: called by the drawer at every pump tick (not always: the drawer stops at the first dialog that wants one, so
  // OnDraw updates the notice too). While false the drawer builds no ImGui frame at all.
  bool WantsFrame() const override {
    return REXCVAR_GET(lp3_show_fps) || lp3::bench::Active() || lp3::bench::StatusAgeS() < kStatusS || UpdateNotice();
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    const bool fps_on = REXCVAR_GET(lp3_show_fps);
    const bool bench = lp3::bench::Active();
    const bool status = !bench && lp3::bench::StatusAgeS() < kStatusS;
    const bool notice = UpdateNotice();
    if (!fps_on && !bench && !status && !notice) {
      have_ = false;  // a new baseline next time
      return;
    }
    if (!AppImGuiReady()) return;
    if (menu_open_ && menu_open_()) return;  // the game menu is up (or closing): nothing in the corner
    Sample(bench, status);
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("[LP3 overlay] first drawn: fps counter {}, shader notice {}, bench {}, corner {}",
                  fps_on ? "on" : "off", REXCVAR_GET(lp3_shader_notice) ? "on" : "off", bench ? "running" : "idle",
                  int(REXCVAR_GET(lp3_overlay_corner)));
    }

    const float scale = std::max(1.0f, io.DisplaySize.y / 720.0f);
    const float margin = 8.0f * scale;
    const int corner = std::clamp(int(REXCVAR_GET(lp3_overlay_corner)), 0, 3);
    const bool right = (corner & 1) != 0, bottom = (corner & 2) != 0;
    ImGui::SetNextWindowPos(ImVec2(right ? io.DisplaySize.x - margin : margin,
                                   bottom ? io.DisplaySize.y - margin : margin),
                            ImGuiCond_Always, ImVec2(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f));
    ImGui::PushFont(nullptr, 17.0f * scale);  // ImGui 1.92.5: nullptr keeps the current font, changes the size
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f * scale, 4.0f * scale));  // room for the outline
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f * scale));
    // lp3-nx (2026-11-28, the user: no background, as X-Men's): NoBackground; the outline keeps the text readable.
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground;
    const float o = std::max(1.0f, std::floor(scale + 0.5f));  // the outline's offset in pixels
    char line[128];
    if (ImGui::Begin("##lp3_overlay", nullptr, flags)) {
      if (fps_on) {
        if (!valid_) {
          OutlinedText(ImVec4(0.85f, 0.85f, 0.85f, 1.0f), "-- FPS", o);
        } else {
          const ImVec4 col = fps_ >= 29.0   ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f)
                             : fps_ >= 20.0 ? ImVec4(1.0f, 0.9f, 0.2f, 1.0f)
                                            : ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
          if (gpu_ms_ >= 0.0)
            std::snprintf(line, sizeof(line), "%.0f FPS  GPU %.1f ms", fps_, gpu_ms_);
          else
            std::snprintf(line, sizeof(line), "%.0f FPS", fps_);
          OutlinedText(col, line, o);
        }
      }
      if (notice) {  // under the FPS line when both are on; alone, in the same corner
        if (notice_ == Notice::kCompiling) {
          std::snprintf(line, sizeof(line), "NEW SHADERS: COMPILING %d - PRESS START (PAUSE) TO LET THEM FINISH",
                        notice_n_);
          OutlinedText(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), line, o);
        } else {
          OutlinedText(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "NEW SHADERS: DONE", o);
        }
      }
      if (bench) {
        OutlinedText(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), bench_line_, o);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float w = std::max(ImGui::CalcTextSize(bench_line_).x, 120.0f * scale);
        const float h = std::max(2.0f, 3.0f * scale);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(p0.x - o, p0.y - o), ImVec2(p0.x + w + o, p0.y + h + o), IM_COL32(0, 0, 0, 200));
        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(255, 255, 255, 60));
        dl->AddRectFilled(p0, ImVec2(p0.x + w * frac_, p0.y + h), IM_COL32(255, 215, 50, 230));
        ImGui::Dummy(ImVec2(w, h + o));
      } else if (status) {
        const bool done = status_.find("DONE") != std::string::npos;
        OutlinedText(done ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(1.0f, 0.4f, 0.3f, 1.0f), status_.c_str(), o);
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
  }

 private:
  using Clock = std::chrono::steady_clock;
  enum class Notice { kOff, kCompiling, kDone };

  static double Seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

  // lp3-nx (2026-11-28, the user: no background): the text in black at four offsets, then in its colour, at the
  // cursor; the cursor then moves on as after ImGui::Text. Uses the window's current font and size (PushFont above).
  static void OutlinedText(const ImVec4& colour, const char* text, float o) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 shadow = IM_COL32(0, 0, 0, 220);
    dl->AddText(ImVec2(p.x - o, p.y), shadow, text);
    dl->AddText(ImVec2(p.x + o, p.y), shadow, text);
    dl->AddText(ImVec2(p.x, p.y - o), shadow, text);
    dl->AddText(ImVec2(p.x, p.y + o), shadow, text);
    dl->AddText(p, ImGui::ColorConvertFloat4ToU32(colour), text);
    ImGui::Dummy(ImGui::CalcTextSize(text));
  }

  // lp3-nx (2026-11-28, the shader notice): UI thread only (WantsFrame and OnDraw). True while the notice has something
  // to show: compiles in flight, or DONE for kNoticeDoneS after the last one. Off: one cvar read and one relaxed load.
  bool UpdateNotice() const {
    if (!REXCVAR_GET(lp3_shader_notice)) {
      notice_ = Notice::kOff;
      return false;
    }
    const int n = banjo::renut_gpu::deko3d::CompilesInFlight();
    if (n > 0) {
      const Clock::time_point now = Clock::now();
      if (notice_ != Notice::kCompiling) {
        notice_ = Notice::kCompiling;
        notice_since_ = notice_n_at_ = now;
        notice_n_ = notice_peak_ = n;
        if (notice_logs_ < 200) {
          ++notice_logs_;
          REXLOG_INFO("[LP3 overlay] shader notice: compiling ({} in flight)", n);
        }
      } else {
        notice_peak_ = std::max(notice_peak_, n);
        if (Seconds(now - notice_n_at_) >= kNoticeRefreshS) {
          notice_n_ = n;
          notice_n_at_ = now;
        }
      }
      return true;
    }
    if (notice_ == Notice::kCompiling) {
      const Clock::time_point now = Clock::now();
      notice_ = Notice::kDone;
      notice_done_at_ = now;
      if (notice_logs_ < 200) {
        ++notice_logs_;
        REXLOG_INFO("[LP3 overlay] shader notice: done after {:.1f} s (at most {} in flight)",
                    Seconds(now - notice_since_), notice_peak_);
      }
      return true;
    }
    if (notice_ == Notice::kDone) {
      if (Seconds(Clock::now() - notice_done_at_) < kNoticeDoneS) return true;
      notice_ = Notice::kOff;
    }
    return false;
  }

  // The figures twice a second; the texts too, and at once when a test starts or ends (the review of 7e3e6bb5: the
  // 0.5 s throttle showed the previous test's line meanwhile). LastStatus takes the bench's mutex: never per frame.
  void Sample(bool bench, bool status) {
    const Clock::time_point now = Clock::now();
    const double since = have_ ? Seconds(now - last_) : 1e9;
    const bool force = (bench && !prev_bench_) || (status && !prev_status_);
    prev_bench_ = bench;
    prev_status_ = status;
    const bool figures = !have_ || since >= 0.5;
    if (!figures && !force) return;
    if (figures) {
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
    }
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
  bool prev_bench_ = false, prev_status_ = false;  // only Sample updates them (so a test started from the menu forces)
  Clock::time_point last_{};
  uint64_t swaps0_ = 0, gpu_ns0_ = 0, gpu_frames0_ = 0;
  double fps_ = 0.0, gpu_ms_ = -1.0;
  char bench_line_[96] = {};
  float frac_ = 0.0f;
  std::string status_;
  // The notice (mutable: WantsFrame is const; UI thread only).
  mutable Notice notice_ = Notice::kOff;
  mutable Clock::time_point notice_since_{}, notice_n_at_{}, notice_done_at_{};
  mutable int notice_n_ = 0, notice_peak_ = 0, notice_logs_ = 0;
};

}  // namespace lp3::overlay
```

Notes:
- `renut_app.h` needs no change (same class, same constructor).
- The bench line no longer shows a stale line: a test started from the Tests tab makes `bench` true while the menu is
  open; `Sample` is not called then, so `prev_bench_` is still false at the first draw after the close and that draw
  forces the text.
- A compile shorter than one pump tick (16 ms) may be missed; the ones that hitch (100-150 ms) are not.
- The prebuild's blocking compiles at boot are counted too (asked: blocking included), so the notice can show during
  the first loading screen of a run with a cold DKSH cache. That is correct; mention it to the user.
- `ImDrawList::AddText(pos, col, text)` uses the window's current font and size (the `PushFont(nullptr, 17*scale)`).
  Padding 4*scale vertically keeps the 1-px outline inside the window's clip rect.

## 7. Do not

- Add a .cpp, touch CMakeLists, or edit the defaults tomls.
- Include `plume_deko3d.h` from `lp3_overlay.h` or `renut_app.h` (Switch-only header).
- Change the uam loop's order, the rest logic, or delete the jobs left at shutdown.
- Log per frame: only the one-time "first drawn" line and the notice's compiling/done lines (capped at 200).

## 8. Verify

1. Static (Grep with exact file paths, no recursive scans):
   - `plume_deko3d.cpp`: `countCompile(` = 1 definition + 3 calls (queueAsync, the read that became a compile,
     `compile()`); `uncountCompile(` = 1 definition + 4 calls (cache-hit path, async done, shutdown drain, `compile()`);
     `g_deko3dCompilesInFlight` = definition + the two helpers.
   - `plume_deko3d.h`: `bool counted = false;` once, `extern std::atomic<int> g_deko3dCompilesInFlight;` once.
   - `banjo_renut_deko3d.cpp`: `int CompilesInFlight()` twice (deko3d block and `#else`); `.h`: once.
   - `game_menu.cpp`: `lp3_shader_notice` in the define and the row (3 hits: define, GetFlagInfo, key).
   - `lp3_overlay.h`: `ImGuiWindowFlags_NoBackground` once, `SetNextWindowBgAlpha` none, `ImGui::TextColored` and
     `ImGui::TextUnformatted` none, `UpdateNotice()` 3 (definition, WantsFrame, OnDraw).
   - Read the diff once against this recipe.
2. Build: copy the last build script (`tools/lp3_build_t31.ps1`) to `tools/lp3_build_t32.ps1` (only the number /
   output name) and run it through the queue (`fila.ps1 -Nome "Lost Planet 3: build t32" ...`). Expected
   recompiles: plume_deko3d*.cpp and other includers of `plume_deko3d.h`, banjo_renut_deko3d.cpp, game_menu.cpp,
   main.cpp (renut_app.h); no code generation step (if it starts, stop and report).
3. Code review by Opus with clean context before sending.
4. Console (the caller sends the NRO; 2-3 steps):
   - Step 1: start the game, play into a new area or open the arm menu for the first time in the run. Expected: in the
     top-left corner, no box behind it, an orange outlined line "NEW SHADERS: COMPILING n - PRESS START (PAUSE) TO LET
     THEM FINISH", n going down, then "NEW SHADERS: DONE" in green for 3 s, then nothing. Log:
     `[LP3 overlay] shader notice: compiling (...)` / `done after x s (at most n in flight)`, matching "uam: ... run-time
     variant" lines in deko3d.log.
   - Step 2: `+` and `-` -> Settings -> FPS counter On -> close. Expected: the FPS line, outlined, no background; on the
     next compile the notice under it. Optional: Shader compile notice Off -> no notice on the next compile; lp3.toml
     has `lp3_shader_notice = false`.
   - Step 3 (bench fix): Tests -> a short test -> close the menu at once. The first frame shows "TEST starting" / step
     1, not an old test's line; at the end "TEST n DONE" at once.
