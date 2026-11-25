// lp3-nx (2026-11-24, the user: "look at the menu and log capture patterns of Budokai 3 and X-Men, do the same"):
// the port's diagnostics, in the pattern of the Budokai 3 (B3deko) and X-Men Origins Wolverine (XMOW) ports. Header
// only, included once by renut_app.h (no new source file: a CMakeLists.txt change would make the next build run the
// 50-minute code generation again).
//
//   logs/lp3_NNN.log           the SDK's log (RexAppLogName in build_stamp.cpp: lp3 instead of the base's renut); the
//                              last ones are kept (log_max_files), a new one per start
//   logs/rex/rex_profile.log   the SDK's profiler / stall watchdog log, with rex_profile.prev.log: the previous run's
//   logs/rex/rex_stderr.log    stderr of the crash hooks (+ .prev.log), rex_crash.log written by the crash handler
//   lp3_diag/registros/captura_NNN/   what L3 + R3 writes: log_recente.txt (the last log lines), io.txt (the folder
//                              table of [LP3 io]), estado.txt (the milestones and every guest thread's call chain);
//                              lp3_diag/quadros/ is for the frames, once there is a renderer (none in this build)
//   Marked lines: [LP3 session] [LP3 build] [LP3 fase] [LP3 io] [LP3 video] [LP3 menu] [LP3 captura]
//
// The B3 and XMOW ports name the same things in Portuguese or Spanish (registros, quadros, volcado_NN, b3_deko_diag,
// xmow_diag, rex_perfil.log); the base's SDK names its own in English (rex_profile.log), kept. See docs/lp3-notes.md.
#pragma once

#include <rex/cvar.h>
#include <rex/diag/lp3_diag.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/logging/api.h>
#include <rex/platform.h>

#include <spdlog/sinks/base_sink.h>

#include <atomic>
#include <chrono>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <fmt/format.h>

#if REX_PLATFORM_SWITCH
#include <rex/input/switch/switch_input_driver.h>
extern "C" const char* RexSwitchLogDir(void);  // sdk/src/ui/switch_perf.cpp: <NRO folder>/logs/rex/
#endif
extern "C" size_t RexGuestCallChains(char* out, size_t cap);  // sdk/src/system/xthread.cpp
extern "C" const char* RexAppBuildStamp(void);                 // src/build_stamp.cpp

REXCVAR_DEFINE_INT32(lp3_diag_after_s, 0, "LP3/Diagnostics",
                     "Write a diagnostic capture (the L3 + R3 one, lp3_diag/) this many seconds after the start, with no pad "
                     "needed (0 = off; the PC bench uses it). On the Switch the capture is also L3 + R3.")
    .range(0, 3600)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DECLARE(int32_t, banjo_stall_watch_seconds);  // profiler/profiler.cpp
REXCVAR_DECLARE(bool, log_file_writer);                // sdk/src/core/logging.cpp

namespace lp3::diag {

// The last log lines in memory, for the capture (formatted as the file's).
class RingSink final : public spdlog::sinks::base_sink<std::mutex> {
 public:
  static constexpr size_t kLines = 2000;
  std::vector<std::string> Tail() {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<std::string>(lines_.begin(), lines_.end());
  }

 protected:
  void sink_it_(const spdlog::details::log_msg& msg) override {
    spdlog::memory_buf_t text;
    formatter_->format(msg, text);
    lines_.emplace_back(text.begin(), text.end());
    if (lines_.size() > kLines) lines_.pop_front();
  }
  void flush_() override {}

 private:
  std::deque<std::string> lines_;
};

struct Context {
  std::shared_ptr<RingSink> ring;
  std::filesystem::path exe_dir, config, game_root;
  bool (*renderer_active)() = nullptr;  // the renderer's state, asked at capture time
  // The picture on screen (RGBX rows), for lp3_diag/quadros/; null or false: none.
  bool (*grab_frame)(uint32_t& width, uint32_t& height, size_t& stride, std::vector<uint8_t>& rgbx) = nullptr;
  std::mutex capture_mutex;
  std::thread worker;  // heartbeat and lp3_diag_after_s
  std::atomic<bool> stop{false};
};
inline Context& C() {
  static Context context;
  return context;
}

inline std::string LocalTime() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

inline bool RendererActive() {
  Context& c = C();
  return c.renderer_active && c.renderer_active();
}

// [LP3 session] and [LP3 build]: the first lines of every log, whatever else happens (XMOW: "[XMOW sessao] =====").
// After the logging is up (ReXApp::OnPostInitLogging).
inline void LogSession(const std::filesystem::path& config, const std::filesystem::path& game_root,
                       bool (*renderer_active)()) {
  Context& c = C();
  (void)rex::lp3diag::UptimeS();  // the tables' clock starts here, the first line of the log
  c.config = config;
  c.game_root = game_root;
  c.renderer_active = renderer_active;
  c.exe_dir = rex::filesystem::GetExecutableFolder();
  c.ring = std::make_shared<RingSink>();
  c.ring->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [%n] [t%t] %v");
  rex::AddSink(c.ring);

  REXLOG_INFO("[LP3 session] ===== Lost Planet 3 (lp3-nx) | start {} | {} =====", LocalTime(),
              REX_PLATFORM_SWITCH ? "Switch" : "PC bench");
  REXLOG_INFO("[LP3 build] {}", RexAppBuildStamp());
  REXLOG_INFO("[LP3 session] pack={} config={} game_root={}", c.exe_dir.string(), config.string(),
              game_root.string());
  REXLOG_INFO("[LP3 session] renderer: {}; log_level={} log_file_writer={}",
              RendererActive() ? "reNut (the picture is drawn)" : "none in this build (no picture; the guest runs, GPU calls are ignored)",
              REXCVAR_GET(log_level), REXCVAR_GET(log_file_writer) ? "on" : "off");
  std::error_code ec;
  const auto crash = c.exe_dir / "logs" / "rex" / "rex_crash.log";
  if (std::filesystem::is_regular_file(crash, ec)) {
    REXLOG_INFO("[LP3 session] an earlier session left logs/rex/rex_crash.log ({} bytes): it is not from this session "
                "unless a crash is reported below",
                std::filesystem::file_size(crash, ec));
  }
  REXLOG_INFO("[LP3 session] chords: + and - together = quick menu, L + R + Right = advanced menu, L3 + R3 = "
              "diagnostic capture (lp3_diag/)");
}

// The capture (L3 + R3). Can run on any thread; one at a time.
inline void Capture(const char* reason) {
  Context& c = C();
  std::lock_guard<std::mutex> one_at_a_time(c.capture_mutex);
  rex::lp3diag::FlushIo();  // the pending [LP3 io] lines first, so the log and the capture agree

  std::error_code ec;
  const auto base = c.exe_dir / "lp3_diag" / "registros";
  int n = 1;
  while (std::filesystem::exists(base / fmt::format("captura_{:03d}", n), ec) && n < 999) ++n;
  const auto dir = base / fmt::format("captura_{:03d}", n);
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    REXLOG_ERROR("[LP3 captura] cannot make {}: {}", dir.string(), ec.message());
    return;
  }
  REXLOG_INFO("[LP3 captura] request ({}): capture {} -> {}", reason, n, dir.string());

  size_t lines = 0;
  if (c.ring) {
    std::ofstream out(dir / "log_recente.txt", std::ios::binary);
    for (const std::string& line : c.ring->Tail()) {
      out << line;
      ++lines;
    }
  }
  {
    std::ofstream out(dir / "io.txt", std::ios::binary);
    out << rex::lp3diag::SummaryText();
  }
  {
    std::ofstream out(dir / "estado.txt", std::ios::binary);
    out << "Lost Planet 3 (lp3-nx) capture " << n << " (" << reason << ") at " << LocalTime() << ", uptime "
        << rex::lp3diag::UptimeS() << " s\n"
        << RexAppBuildStamp() << "\n\n"
        << "pack " << c.exe_dir.string() << "\nconfig " << c.config.string() << "\ngame_root " << c.game_root.string()
        << "\n\n"
        << "renderer: " << (RendererActive() ? "reNut" : "none in this build") << "\n"
        << "frames: "
        << (RendererActive() ? "lp3_diag/quadros/captura_NNN.bmp, the same number as this folder (when the grab worked)"
                             : "none, there is no renderer in this build")
        << "\n"
        << "last milestone: " << rex::lp3diag::LastPhase() << "\n\n"
        << "guest threads, each with its r1 and the return addresses of its frames (as the stall dumps print them):\n";
    static char chains[65536];
    const size_t len = RexGuestCallChains(chains, sizeof(chains));
    out << (len ? std::string(chains, len) : std::string("(none: the guest has no threads yet)\n"));
  }
#if REX_PLATFORM_SWITCH
  // The stall watchdog (profiler/switch_stall_watch.h) dumps every host thread on request: a file named stall_dump in
  // logs/rex/. It only runs when banjo_stall_watch_seconds is above 0 (lp3.toml); its dump goes to rex_profile.log.
  bool host_threads = false;
  if (REXCVAR_GET(banjo_stall_watch_seconds) > 0) {
    if (const char* dir_rex = RexSwitchLogDir(); dir_rex && dir_rex[0]) {
      std::ofstream trigger(std::string(dir_rex) + "stall_dump", std::ios::binary);
      host_threads = trigger.good();
    }
  }
  REXLOG_INFO("[LP3 captura] host thread dump: {}", host_threads
                  ? "asked of the stall watchdog (see logs/rex/rex_profile.log)"
                  : "not asked (set banjo_stall_watch_seconds = 5 in lp3.toml to have it)");
#endif
  // The picture on screen: a 24-bit BMP (no compression to write, opens anywhere), from the renderer's next Present.
  std::string frame_note = RendererActive() ? "the renderer gave no picture" : "none, no renderer in this build";
  uint32_t w = 0, h = 0;
  size_t stride = 0;
  std::vector<uint8_t> rgbx;
  if (RendererActive() && c.grab_frame && c.grab_frame(w, h, stride, rgbx) && w && h &&
      rgbx.size() >= size_t(h - 1) * stride + size_t(w) * 4) {
    const auto qdir = c.exe_dir / "lp3_diag" / "quadros";
    std::filesystem::create_directories(qdir, ec);
    const auto path = qdir / fmt::format("captura_{:03d}.bmp", n);
    const uint32_t row = (w * 3 + 3) & ~3u;
    const uint32_t image_size = row * h, file_size = 54 + image_size;
    uint8_t hdr[54] = {'B', 'M'};
    auto put32 = [&hdr](int at, uint32_t v) {
      for (int i = 0; i < 4; ++i) hdr[at + i] = uint8_t(v >> (8 * i));
    };
    put32(2, file_size);
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, image_size);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    std::vector<uint8_t> line(row, 0);
    for (uint32_t y = 0; y < h; ++y) {  // BMP rows go bottom-up, BGR
      const uint8_t* src = rgbx.data() + size_t(h - 1 - y) * stride;
      for (uint32_t x = 0; x < w; ++x) {
        line[x * 3 + 0] = src[x * 4 + 2];
        line[x * 3 + 1] = src[x * 4 + 1];
        line[x * 3 + 2] = src[x * 4 + 0];
      }
      out.write(reinterpret_cast<const char*>(line.data()), row);
    }
    frame_note = out.good() ? fmt::format("{} ({}x{})", path.string(), w, h) : "the BMP could not be written";
  }
  REXLOG_INFO("[LP3 captura] done: log_recente.txt ({} lines), io.txt, estado.txt in {}; frame: {}", lines, dir.string(),
              frame_note);
}

// A chord of the port menu model (rex::input::nx::Chord): logged, and L3 + R3 writes the capture.
inline void OnChord(int chord) {
  const char* menu_note = RendererActive() ? "the menu opens" : "the menu is not drawn: this build has no renderer";
  switch (chord) {
    case 0:
      REXLOG_INFO("[LP3 menu] chord + and - (quick menu) detected: {}", menu_note);
      break;
    case 1:
      REXLOG_INFO("[LP3 menu] chord L + R + Right (advanced menu) detected: {}", menu_note);
      break;
    case 2:
      REXLOG_INFO("[LP3 menu] chord L3 + R3 (diagnostic capture) detected");
      Capture("L3+R3");
      break;
    default:
      break;
  }
}

// After the runtime is set up (ReXApp::OnPostSetup).
inline void Start() {
  Context& c = C();
#if REX_PLATFORM_SWITCH
  rex::input::nx::SetChordHook(&OnChord);
#endif
  // One small thread: the [LP3 estado] heartbeat (every 10 s for the first five minutes, then every minute: a log that
  // goes quiet says whether the guest is idle or the process is gone) and, for the PC bench, lp3_diag_after_s (the
  // capture after a delay: the bench has no pad driver here). It only reads counters and logs.
  const int after = REXCVAR_GET(lp3_diag_after_s);
  c.worker = std::thread([after] {
    Context& ctx = C();
    double next_beat_s = 10.0;
    bool captured = after <= 0;
    while (!ctx.stop.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      const double now = rex::lp3diag::UptimeS();
      if (!captured && now >= after) {
        captured = true;
        Capture("lp3_diag_after_s");
      }
      if (now >= next_beat_s) {
        next_beat_s = now + (now < 300.0 ? 10.0 : 60.0);
        uint64_t opened = 0, missed = 0;
        double idle_s = 0;
        rex::lp3diag::Counters(opened, missed, idle_s);
        rex::lp3diag::FlushIo();
        REXLOG_INFO("[LP3 estado] up {:.0f} s; files opened {}, not found {}; no file opened or missed for {:.0f} s; "
                    "last milestone: {}",
                    now, opened, missed, idle_s, rex::lp3diag::LastPhase());
      }
    }
  });
}

// At the end of the run: the pending [LP3 io] lines and the last milestone, so a log always ends with where it got.
inline void Stop() {
  Context& c = C();
  c.stop.store(true);
  if (c.worker.joinable()) c.worker.join();
  rex::lp3diag::FlushIo();
  const std::string last = rex::lp3diag::LastPhase();
  REXLOG_INFO("[LP3 fase] end of the run at {:.1f} s; last milestone: {}", rex::lp3diag::UptimeS(),
              last.empty() ? "(none)" : last);
}

}  // namespace lp3::diag
