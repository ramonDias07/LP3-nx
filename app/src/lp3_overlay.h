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
    // lp3-nx (2026-11-28, t38): a build made on the render thread counts as a compile; it blocks this overlay's own
    // drawing, so a finished one (the counter moved since the last poll) shows DONE even if never seen in flight.
    const int n = banjo::renut_gpu::deko3d::CompilesInFlight() + banjo::renut_gpu::deko3d::RenderBuildsInFlight();
    const uint64_t builds_done = banjo::renut_gpu::deko3d::RenderBuildsDone();
    const bool render_build_done = builds_done != notice_builds_done_;
    notice_builds_done_ = builds_done;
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
    if (notice_ != Notice::kCompiling && render_build_done) {
      notice_ = Notice::kDone;
      notice_done_at_ = Clock::now();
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
  mutable uint64_t notice_builds_done_ = 0;  // lp3-nx (t38): RenderBuildsDone at the last poll
  mutable int notice_n_ = 0, notice_peak_ = 0, notice_logs_ = 0;
};

}  // namespace lp3::overlay
