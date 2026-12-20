// lp3-nx (2026-11-28, bench): the in-game A/B bench engine (docs/diag/bench-recipe.md). Included ONCE, at the end of
// renut_engine/gpu/banjo_renut_tuning.cpp (so it adds no .cpp and no CMake change). A live-only port of XMOW's
// xmow_bench.cpp: no captures, no pause check, no overlay, no per-thread list. Runs on the game thread from
// StatsGameFrame() (every D3DDevice_Swap). A step sets cvars with rex::cvar::SetFlagByName; the render code reads atomic
// mirrors that change callbacks keep up to date.
#pragma once
#include "lp3_bench.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <thread>
#include <utility>
#include <vector>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/diag/lp3_diag.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>  // lp3-nx (2026-11-28, t42-system-settings.md): lp3::ue3 reads guest memory
#include <rex/system/xmemory.h>
#include <rex/types.h>

// lp3-nx (2026-11-28, bench): toml++ is on the SDK's include path in some targets only; fall back to the vendored copy.
#if __has_include(<toml++/toml.hpp>)
#include <toml++/toml.hpp>
#else
#include "../../sdk/thirdparty/tomlplusplus/include/toml++/toml.hpp"
#endif

namespace renut::gpu {
uint64_t Lp3FlareDropped();  // render/draw.cpp
bool DynamicResolutionCanStepDown();  // lp3-nx (from di-nx t53, render/surfaces.cpp): a lower dynamic step is left
int32_t DynamicResolutionLinesNow();  // the 3D's lines now (0: dynamic resolution off)
void DynamicResolutionRequestStepDown();  // lp3-nx t95: one step down at the next frame (1 s after the last change)
}

namespace lp3::bench {
namespace {

using Clock = std::chrono::steady_clock;
constexpr double kStallMs = 250.0;  // a frame this long restarts the settle (and the window, once)
constexpr double kGapMs = 2000.0;   // a frame gap this long aborts the test (HOME, sleep, a load)

struct Step {
  std::vector<std::pair<std::string, std::string>> values;
  std::string label;  // "cvar=value, ..." or "(no change)"
};

struct Test {
  int id = 0;
  std::string name, help;
  double window_s = 20.0, settle_s = 3.0;
  int repeat = 1;
  bool live = false;
  std::vector<Step> steps;  // expanded (repeat, final control)
  std::filesystem::path folder;
};

// ---- The file ----
std::string ValueText(const toml::node& n, char* type) {
  if (const auto* b = n.as_boolean()) {
    *type = 'b';
    return b->get() ? "true" : "false";
  }
  if (const auto* i = n.as_integer()) {
    *type = 'i';
    return std::to_string(i->get());
  }
  if (const auto* f = n.as_floating_point()) {
    *type = 'f';
    return fmt::format("{}", f->get());
  }
  if (const auto* s = n.as_string()) {
    *type = 's';
    return std::string(s->get());
  }
  *type = '?';
  return {};
}

// A number key: absent = `def`; present, it must be a finite number inside [lo, hi].
bool Number(const toml::table& t, const char* key, double def, double lo, double hi, double* out) {
  const toml::node* n = t.get(key);
  if (!n) {
    *out = def;
    return true;
  }
  std::optional<double> v;
  if (const auto* f = n->as_floating_point()) v = f->get();
  if (const auto* i = n->as_integer()) v = double(i->get());
  if (!v || !std::isfinite(*v) || *v < lo || *v > hi) return false;
  *out = *v;
  return true;
}

// The live options a bench step may set (the value type: 'b' bool, 'i' int). Empty = fine, else the reason.
std::string Validate(const std::string& name, char type) {
  char want = 0;
  if (name == "lp3_renut_skip_flare_veil" || name == "lp3_renut_occlusion_guest_box" || name == "lp3_renut_scene_end" ||
      name == "lp3_renut_occlusion_early_submit" ||  // lp3-nx (2026-11-28, t42-early-occlusion.md)
      name == "lp3_ue3_settings" || name == "lp3_ue3_distortion" ||  // lp3-nx (2026-11-28, t42-system-settings.md)
      name == "lp3_ue3_drop_particle_distortion" ||
      name == "banjo_renut_dynamic_resolution_handheld" ||  // lp3-nx (2026-11-29, t48): runtime dynamic resolution
      name == "dmc_renut_color_handover_readonly" ||  // lp3-nx (2026-11-29, t47, upstream port 346)
      name == "dmc_renut_stencil_keep_readonly") {  // lp3-nx (2026-11-29, t47, upstream port 345)
    want = 'b';
  } else if (name == "lp3_renut_occlusion_budget_ms" || name == "lp3_renut_occlusion_wait_us" ||
             name == "lp3_renut_occlusion_box_lag_frames" || name == "lp3_renut_occlusion_box_lag_pixels" ||
             name == "lp3_renut_occlusion_small_unfloor_pixels" ||  // lp3-nx (2026-11-28, t36-box-miss.md)
             name == "lp3_renut_occlusion_box_fuzzy_pixels" ||  // lp3-nx (2026-11-28, t37-box-fuzzy.md)
             name == "lp3_renut_flare_cull" || name == "lp3_renut_flare_half" ||  // flare-halfres-t33
             name == "lp3_renut_flare_cull_min_q16" ||
             name == "lp3_ue3_particle_lod_bias" || name == "lp3_ue3_shadow_filter_bias" ||  // lp3-nx (2026-11-28, t42-system-settings.md)
             name == "lp3_ue3_draw_distance_scale" ||  // lp3-nx (2026-11-28, box lag; veil-cost-t32)
             name == "lp3_ue3_downsample_translucency" ||  // lp3-nx (2026-11-29, t45-translucency-alpha.md A)
             name == "lp3_ue3_skeletal_mesh_lod_bias" || name == "lp3_ue3_dynamic_decals" ||  // lp3-nx (2026-11-29, t48): GSystemSettings +124, +28
             name == "lp3_ue3_shadow_fade_pct" ||  // lp3-nx (2026-11-29, t51): MinShadowResolution +216, ShadowFadeResolution +320
             name == "banjo_renut_dynamic_handheld_low" || name == "banjo_renut_dynamic_handheld_high" ||  // lp3-nx (2026-11-29, t48): runtime dynamic resolution
             name == "banjo_renut_dynamic_gpu_ms" ||
             name == "lp3_renut_resolve_copies" ||  // lp3-nx (2026-11-29, t46-resolves.md)
             name == "lp3_renut_particle_alpha_ref") {  // lp3-nx (2026-11-29, t45-translucency-alpha.md B)
    want = 'i';
  } else if (name == "lp3_renut_particle_alpha_discard") {  // lp3-nx (2026-11-29, t45-translucency-alpha.md B)
    want = 's';
  } else {
    return "NOT A LIVE BENCH OPTION: " + name;
  }
  if (!rex::cvar::GetFlagInfo(name)) return "NOT IN THIS BUILD: " + name;
  if (type != want) return "WRONG VALUE TYPE FOR " + name;
  return {};
}

// The whole file; `error` for the file itself, each test's first problem in `errors`.
bool Read(const std::filesystem::path& file, std::vector<Test>& tests, std::vector<std::string>& errors,
          std::string* error) {
  std::error_code ec;
  if (!std::filesystem::exists(file, ec)) {
    *error = "NO LP3_BENCH.TOML BESIDE LP3.TOML";
    return false;
  }
  toml::table root;
  try {
    root = toml::parse_file(file.string());
  } catch (const toml::parse_error& e) {
    *error = fmt::format("LP3_BENCH.TOML DOES NOT PARSE: LINE {}", e.source().begin.line);
    REXLOG_WARN("[LP3 bench] {} does not parse: {}", file.string(), e.description());
    return false;
  }
  const toml::array* list = root["test"].as_array();
  if (!list) {
    *error = "NO [[TEST]] TABLES IN LP3_BENCH.TOML";
    return false;
  }
  for (const toml::node& node : *list) {
    const toml::table* t = node.as_table();
    if (!t) continue;
    Test p;
    std::string problem;
    auto fail = [&problem](std::string s) {
      if (problem.empty()) problem = std::move(s);
    };
    p.folder = file.parent_path();
    p.id = int((*t)["id"].value_or(int64_t(0)));
    p.name = (*t)["name"].value_or(std::string("TEST"));
    p.help = (*t)["help"].value_or(std::string());
    double v = 0;
    if (Number(*t, "window_s", 20.0, 1.0, 600.0, &v)) p.window_s = v; else fail("BAD WINDOW S");
    if (Number(*t, "settle_s", 3.0, 0.0, 60.0, &v)) p.settle_s = v; else fail("BAD SETTLE S");
    if (Number(*t, "repeat", 1.0, 1.0, 10.0, &v) && v == std::floor(v)) p.repeat = int(v); else fail("BAD REPEAT");
    p.live = (*t)["live"].value_or(false);
    if (!p.live) fail("ONLY LIVE TESTS");
    const bool final_control = (*t)["end_with_control"].value_or(true);
    std::vector<Step> base;
    if (const toml::array* s = (*t)["steps"].as_array()) {
      for (const toml::node& sn : *s) {
        const toml::table* st = sn.as_table();
        if (!st) {
          fail("A STEP IS NOT A TABLE");
          continue;
        }
        Step step;
        for (const auto& [key, value] : *st) {
          const std::string name(key.str());
          char type = '?';
          const std::string text = ValueText(value, &type);
          if (type == '?') fail("BAD VALUE FOR " + name);
          if (const std::string why = Validate(name, type); !why.empty()) fail(why);
          step.values.emplace_back(name, text);
          step.label += (step.label.empty() ? "" : ", ") + name + "=" + text;
        }
        if (step.label.empty()) step.label = "(no change)";
        base.push_back(std::move(step));
      }
    }
    if (base.empty()) fail("NO STEPS");
    for (int r = 0; r < p.repeat; ++r) p.steps.insert(p.steps.end(), base.begin(), base.end());
    if (p.repeat > 1 && final_control && !base.empty()) p.steps.push_back(base.front());  // ABAB...A
    if (p.id <= 0) fail("NO ID");
    errors.push_back(problem);
    tests.push_back(std::move(p));
  }
  for (size_t i = 0; i < tests.size(); ++i) {
    for (size_t j = 0; j < tests.size(); ++j) {
      if (i != j && tests[i].id == tests[j].id && errors[i].empty()) {
        errors[i] = "DUPLICATE ID " + std::to_string(tests[i].id);
      }
    }
  }
  return true;
}

double Duration(const Test& p) {
  return double(p.steps.size()) * (p.settle_s + 0.5 + p.window_s) + 1.0;
}

// ---- Shared between the menu (any thread) and the game thread ----
std::mutex g_mutex;
std::unique_ptr<Test> g_pending;  // handed over by Start, taken by OnSwap
std::string g_reason;             // why Abort was called
std::string g_status;             // LastStatus()
std::atomic<bool> g_has_pending{false};
std::atomic<bool> g_active{false};
std::atomic<bool> g_abort{false};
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

// ---- Game thread only ----
struct Measure {
  std::string label;
  bool control = false;  // the test's first step label
  bool invalid = false;
  std::string reason;
  double seconds = 0, fps = 0, ms = 0, p95 = 0, p99 = 0, max_ms = 0, gpu_ms = 0, draws = 0, cpu_ms = 0, flare = 0;
  uint64_t frames = 0;
};

enum class Phase { kSettle, kMeasure };

struct Run {
  Test p;
  size_t step = 0;
  Phase phase = Phase::kSettle;
  Clock::time_point t_phase{}, t_measure{};
  uint64_t frames_phase = 0;
  std::map<std::string, std::string> originals;  // every option the test touches, before it
  std::map<std::string, std::string> target;     // what the current step set
  bool retried = false;                          // the current step's window started again after a stall
  // the measured window
  uint64_t n = 0;
  double sum_ms = 0, max_ms = 0;
  std::array<uint32_t, 801> hist{};  // 0.25 ms bins, the last one = 200 ms and more
  uint64_t gpu_ns0 = 0, gpu_frames0 = 0, draws0 = 0, flare0 = 0;
  double cpu_ms0 = 0;
  bool invalid = false;
  std::string reason;
  std::vector<Measure> results;
};
Run* g_run = nullptr;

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

// Sets every option the test touches to the original value overlaid with `step`'s values (nullptr: the originals).
bool ApplyValues(Run& c, const Step* step, std::string* fail) {
  std::map<std::string, std::string> target = c.originals;
  if (step) {
    for (const auto& [k, v] : step->values) target[k] = v;
  }
  bool ok = true;
  for (const auto& [k, v] : target) {
    if (rex::cvar::GetFlagByName(k) == v) continue;
    if (!rex::cvar::SetFlagByName(k, v)) {
      ok = false;
      if (fail) *fail = fmt::format("{}={} rejected by the cvar", k, v);
    }
  }
  c.target = std::move(target);
  return ok;
}

std::string Stamp() {
  const auto sys = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(sys);
  const int ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(sys.time_since_epoch()).count() % 1000);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  return fmt::format("up {:.3f} s, {:02d}:{:02d}:{:02d}.{:03d}", rex::lp3diag::UptimeS(), tm.tm_hour, tm.tm_min,
                     tm.tm_sec, ms);
}

double Percentile(const std::array<uint32_t, 801>& hist, uint64_t n, double q) {
  if (!n) return 0;
  const uint64_t goal = std::max<uint64_t>(1, uint64_t(std::ceil(q * double(n))));
  uint64_t sum = 0;
  for (size_t i = 0; i < hist.size(); ++i) {
    sum += hist[i];
    if (sum >= goal) return double(i + 1) * 0.25;
  }
  return 200.0;
}

// A line for the menu: upper case, digits and a few signs only; the rest becomes a space.
std::string MenuText(const std::string& s, size_t max = 60) {
  std::string out;
  for (char c : s) {
    if (out.size() >= max) break;
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == ':' || c == '/' ||
                    c == '(' || c == ')' || c == '-' || c == '+' || c == ',' || c == '%' || c == '=' || c == '_';
    out += ok ? c : ' ';
  }
  return out;
}

void StartStep(Run& c, Clock::time_point now);
void Finish(bool complete, const std::string& reason);

void StartMeasure(Run& c, Clock::time_point now) {
  c.phase = Phase::kMeasure;
  c.t_phase = c.t_measure = now;
  c.frames_phase = 0;
  c.n = 0;
  c.sum_ms = c.max_ms = 0;
  c.hist.fill(0);
  c.invalid = false;
  c.reason.clear();
  c.gpu_ns0 = banjo::renut_gpu::g_lp3_gpu_ns.load(std::memory_order_relaxed);
  c.gpu_frames0 = banjo::renut_gpu::g_lp3_gpu_frames.load(std::memory_order_relaxed);
  c.draws0 = banjo::renut_gpu::g_ab_draws;
  c.cpu_ms0 = banjo::renut_gpu::ProcessCpuMs();
  c.flare0 = renut::gpu::Lp3FlareDropped();
  REXLOG_WARN("[LP3 bench] test {} step {}/{} {} measure start ({})", c.p.id, c.step + 1, c.p.steps.size(),
              c.p.steps[c.step].label, Stamp());
}

void EndMeasure(Run& c, Clock::time_point now) {
  Measure m;
  m.label = c.p.steps[c.step].label;
  m.control = m.label == c.p.steps.front().label;
  m.seconds = std::chrono::duration<double>(now - c.t_measure).count();
  m.frames = c.n;
  m.fps = m.seconds > 0 ? double(c.n) / m.seconds : 0;
  m.ms = c.n ? c.sum_ms / double(c.n) : 0;
  m.p95 = Percentile(c.hist, c.n, 0.95);
  m.p99 = Percentile(c.hist, c.n, 0.99);
  m.max_ms = c.max_ms;
  const double q = double(std::max<uint64_t>(c.n, 1));
  const uint64_t dgpu_ns = banjo::renut_gpu::g_lp3_gpu_ns.load(std::memory_order_relaxed) - c.gpu_ns0;
  const uint64_t dgpu_frames = banjo::renut_gpu::g_lp3_gpu_frames.load(std::memory_order_relaxed) - c.gpu_frames0;
  m.gpu_ms = double(dgpu_ns) / 1e6 / double(std::max<uint64_t>(dgpu_frames, 1));
  m.draws = double(banjo::renut_gpu::g_ab_draws - c.draws0) / q;
  m.cpu_ms = (banjo::renut_gpu::ProcessCpuMs() - c.cpu_ms0) / q;
  m.flare = double(renut::gpu::Lp3FlareDropped() - c.flare0) / q;
  // Every option of the step read back: the port may have changed one by itself.
  for (const auto& [k, v] : c.target) {
    const std::string now_v = rex::cvar::GetFlagByName(k);
    if (now_v != v) {
      c.invalid = true;
      c.reason += fmt::format("{}{} changed by itself to {} during the window", c.reason.empty() ? "" : "; ", k, now_v);
    }
  }
  m.invalid = c.invalid;
  m.reason = c.reason;
  REXLOG_WARN("[LP3 bench] test {} step {}/{} {} end ({}){}: {:.1f} s, {} frames, {:.2f} fps, frame ms avg {:.2f} p95 "
              "{:.2f} p99 {:.2f} max {:.1f}; GPU {:.2f} ms/frame; {:.0f} draws/frame; CPU all threads {:.2f} ms/frame; "
              "flare draws dropped {:.1f}/frame",
              c.p.id, c.step + 1, c.p.steps.size(), m.label, Stamp(), m.invalid ? " INVALID (" + m.reason + ")" : "",
              m.seconds, m.frames, m.fps, m.ms, m.p95, m.p99, m.max_ms, m.gpu_ms, m.draws, m.cpu_ms, m.flare);
  c.results.push_back(std::move(m));
  ++c.step;
  StartStep(c, now);
}

void StartStep(Run& c, Clock::time_point now) {
  if (c.step >= c.p.steps.size()) {
    Finish(true, {});
    return;
  }
  const Step& step = c.p.steps[c.step];
  std::string fail;
  if (!ApplyValues(c, &step, &fail)) {
    Finish(false, fail);
    return;
  }
  REXLOG_WARN("[LP3 bench] test {} step {}/{} {} start ({}; settle {:.0f} s, then {:.0f} s)", c.p.id, c.step + 1,
              c.p.steps.size(), step.label, Stamp(), c.p.settle_s, c.p.window_s);
  c.phase = Phase::kSettle;
  c.t_phase = now;
  c.frames_phase = 0;
  c.retried = false;
}

std::string Plus(double v, int decimals = 2) { return fmt::format("{}{:.{}f}", v >= 0 ? "+" : "", v, decimals); }

// The regularized incomplete beta's continued fraction (Numerical Recipes betacf), for PStudent.
double BetaCf(double a, double b, double x) {
  constexpr double kMin = 1e-300;
  const double qab = a + b, qap = a + 1, qam = a - 1;
  double c = 1, d = 1 - qab * x / qap;
  if (std::fabs(d) < kMin) d = kMin;
  d = 1 / d;
  double h = d;
  for (int m = 1; m <= 200; ++m) {
    const double m2 = 2.0 * m;
    double aa = m * (b - m) * x / ((qam + m2) * (a + m2));
    d = 1 + aa * d;
    if (std::fabs(d) < kMin) d = kMin;
    c = 1 + aa / c;
    if (std::fabs(c) < kMin) c = kMin;
    d = 1 / d;
    h *= d * c;
    aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2));
    d = 1 + aa * d;
    if (std::fabs(d) < kMin) d = kMin;
    c = 1 + aa / c;
    if (std::fabs(c) < kMin) c = kMin;
    d = 1 / d;
    const double del = d * c;
    h *= del;
    if (std::fabs(del - 1) < 1e-12) break;
  }
  return h;
}

// The two-sided p of Student's t with `gl` degrees of freedom: I_x(gl / 2, 1 / 2), x = gl / (gl + t^2).
double PStudent(double t, double gl) {
  if (!std::isfinite(t)) return 0;
  const double x = gl / (gl + t * t);
  if (x >= 1) return 1;
  const double a = gl / 2, b = 0.5;
  const double ln_beta = std::lgamma(a) + std::lgamma(b) - std::lgamma(a + b);
  const double front = std::exp(std::log(x) * a + std::log1p(-x) * b - ln_beta);
  const double i = x < (a + 1) / (a + b + 2) ? front * BetaCf(a, b, x) / a : 1 - front * BetaCf(b, a, 1 - x) / b;
  return std::clamp(i, 0.0, 1.0);
}

// The paired result of one metric: each window of the step minus the mean of the control windows next to it.
std::string Paired(const char* name, const std::vector<double>& d, int decimals = 2) {
  if (d.empty()) return fmt::format("{}: no pair", name);
  double mean = 0;
  for (double x : d) mean += x;
  mean /= double(d.size());
  std::string list;
  for (size_t i = 0; i < d.size(); ++i) list += (i ? ", " : "") + Plus(d[i], decimals);
  if (d.size() < 2) return fmt::format("{} {} (one pair: no decision)", name, list);
  double var = 0;
  size_t same_sign = 0;
  for (double x : d) {
    var += (x - mean) * (x - mean);
    if ((x > 0) == (mean > 0) && x != 0) ++same_sign;
  }
  const double sd = std::sqrt(var / double(d.size() - 1));
  const double t = sd > 0 ? mean / (sd / std::sqrt(double(d.size()))) : mean != 0 ? INFINITY : 0.0;
  const double p = PStudent(t, double(d.size() - 1));
  const bool signs = same_sign == d.size();
  const char* verdict = signs && p < 0.05 ? "REAL" : signs && p < 0.20 ? "LIKELY" : "NOT RESOLVED";
  return fmt::format("{} {} = {} +- {:.{}f}, t {} ({} df), p ~ {}, signs {}/{}: {}", name, list, Plus(mean, decimals),
                     sd, decimals, std::isfinite(t) ? fmt::format("{:.2f}", t) : std::string("inf"), d.size() - 1,
                     p < 0.001 ? std::string("<0.001") : fmt::format("{:.3f}", p), same_sign, d.size(), verdict);
}

void Summary(Run& c) {
  // Groups by step label: the first step's label (the control, A) first, even with no valid window, then the others in
  // first-seen order. INVALID windows are left out.
  std::vector<std::string> order;
  std::map<std::string, std::vector<const Measure*>> groups;
  if (!c.p.steps.empty()) order.push_back(c.p.steps.front().label);
  size_t invalid = 0;
  for (const Measure& m : c.results) {
    if (m.invalid) {
      ++invalid;
      continue;
    }
    if (std::find(order.begin(), order.end(), m.label) == order.end()) order.push_back(m.label);
    groups[m.label].push_back(&m);
  }
  if (invalid) REXLOG_WARN("[LP3 bench] test {}: {} INVALID windows left out of the results", c.p.id, invalid);
  for (size_t g = 0; g < order.size(); ++g) {
    if (groups[order[g]].empty()) {
      REXLOG_WARN("[LP3 bench] test {} result {} {}: no valid window", c.p.id, char('A' + std::min<size_t>(g, 25)),
                  order[g]);
      continue;
    }
    double fps = 0, ms = 0, p95 = 0, max_ms = 0, gpu = 0, draws = 0, cpu = 0;
    double fps_min = 1e9, fps_max = 0;
    for (const Measure* m : groups[order[g]]) {
      fps += m->fps;
      ms += m->ms;
      p95 += m->p95;
      max_ms = std::max(max_ms, m->max_ms);
      gpu += m->gpu_ms;
      draws += m->draws;
      cpu += m->cpu_ms;
      fps_min = std::min(fps_min, m->fps);
      fps_max = std::max(fps_max, m->fps);
    }
    const double n = double(groups[order[g]].size());
    REXLOG_WARN("[LP3 bench] test {} result {} {} ({} windows): fps {:.2f} ({:.2f}-{:.2f}), frame {:.2f} ms, p95 {:.2f}, "
                "max {:.1f}, GPU {:.2f} ms, {:.0f} draws, CPU {:.2f} ms per frame",
                c.p.id, char('A' + std::min<size_t>(g, 25)), order[g], size_t(n), fps / n, fps_min, fps_max, ms / n,
                p95 / n, max_ms, gpu / n, draws / n, cpu / n);
  }
  // Paired against the control windows next to each window of the other steps.
  const std::vector<Measure>& r = c.results;
  for (size_t g = 1; g < order.size(); ++g) {
    std::vector<double> d_fps, d_ms, d_gpu, d_cpu;
    for (size_t i = 0; i < r.size(); ++i) {
      if (r[i].invalid || r[i].control || r[i].label != order[g]) continue;  // never a control window itself
      const Measure* before = nullptr;
      const Measure* after = nullptr;
      for (size_t j = i; j-- > 0;) {
        if (r[j].control && !r[j].invalid) {
          before = &r[j];
          break;
        }
      }
      for (size_t j = i + 1; j < r.size(); ++j) {
        if (r[j].control && !r[j].invalid) {
          after = &r[j];
          break;
        }
      }
      if (!before && !after) continue;
      auto neighbour = [&](double Measure::*field) {
        const double a = before ? before->*field : after->*field;
        const double b = after ? after->*field : before->*field;
        return r[i].*field - (a + b) / 2.0;
      };
      d_fps.push_back(neighbour(&Measure::fps));
      d_ms.push_back(neighbour(&Measure::ms));
      d_gpu.push_back(neighbour(&Measure::gpu_ms));
      d_cpu.push_back(neighbour(&Measure::cpu_ms));
    }
    REXLOG_WARN("[LP3 bench] test {} paired {} {} - neighbouring A: {}; {}; {}; {}", c.p.id,
                char('A' + std::min<size_t>(g, 25)), order[g], Paired("fps", d_fps), Paired("frame ms", d_ms),
                Paired("GPU ms", d_gpu), Paired("all-threads CPU ms", d_cpu));
  }
  if (!order.empty() && groups[order[0]].size() >= 2) {
    const Measure* a0 = groups[order[0]].front();
    const Measure* a1 = groups[order[0]].back();
    REXLOG_WARN("[LP3 bench] test {} control drift (last - first A): fps {}, GPU {} ms", c.p.id,
                Plus(a1->fps - a0->fps), Plus(a1->gpu_ms - a0->gpu_ms));
  }
}

void Finish(bool complete, const std::string& reason) {
  Run* c = g_run;
  if (!c) return;
  std::string fail;
  ApplyValues(*c, nullptr, &fail);  // every option back to its value before the test
  if (!fail.empty()) REXLOG_WARN("[LP3 bench] test {}: could not restore {}", c->p.id, fail);
  std::string status;
  if (complete) {
    Summary(*c);
    REXLOG_WARN("[LP3 bench] test {} DONE: {} steps, options restored", c->p.id, c->p.steps.size());
    status = fmt::format("TEST {} DONE", c->p.id);
  } else {
    if (!c->results.empty()) Summary(*c);
    REXLOG_WARN("[LP3 bench] test {} ABORTED at step {}/{}: {}; options restored", c->p.id, c->step + 1,
                c->p.steps.size(), reason);
    status = fmt::format("TEST {} ABORTED: {}", c->p.id, MenuText(reason, 48));
  }
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status = status;
    g_status_ms.store(SteadyMs(), std::memory_order_release);  // lp3-nx (overlay): shown for 5 s
  }
  g_run = nullptr;
  delete c;
  g_abort.store(false, std::memory_order_relaxed);
  g_active.store(false, std::memory_order_release);
}

}  // namespace

std::vector<Entry> List(const std::filesystem::path& file, std::string* error) {
  std::vector<Test> tests;
  std::vector<std::string> errors;
  std::vector<Entry> out;
  std::string e;
  if (!Read(file, tests, errors, &e)) {
    if (error) *error = e;
    return out;
  }
  if (error) error->clear();
  for (size_t i = 0; i < tests.size(); ++i) {
    Entry en;
    en.id = tests[i].id;
    en.name = tests[i].name;
    en.help = tests[i].help;
    en.seconds = Duration(tests[i]);
    en.error = errors[i];
    out.push_back(std::move(en));
  }
  return out;
}

bool Start(const std::filesystem::path& file, int id, std::string* error) {
  std::string scratch;
  if (!error) error = &scratch;
  if (Active()) {
    *error = "A TEST IS ALREADY RUNNING";
    return false;
  }
  std::vector<Test> tests;
  std::vector<std::string> errors;
  if (!Read(file, tests, errors, error)) return false;
  for (size_t i = 0; i < tests.size(); ++i) {
    if (tests[i].id != id) continue;
    if (!errors[i].empty()) {
      *error = "TEST " + std::to_string(id) + ": " + errors[i];
      return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending = std::make_unique<Test>(std::move(tests[i]));
    g_abort.store(false, std::memory_order_relaxed);
    g_active.store(true, std::memory_order_release);
    g_has_pending.store(true, std::memory_order_release);
    return true;
  }
  *error = "TEST " + std::to_string(id) + " IS NOT IN THE FILE";
  return false;
}

bool Active() { return g_active.load(std::memory_order_acquire); }

std::string LastStatus() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_status;
}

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

void Abort(const char* why) {
  if (!Active()) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_pending) {  // not started yet (no frame since): dropped here, nothing was changed
    REXLOG_WARN("[LP3 bench] test {} dropped before it started: {}", g_pending->id, why);
    g_status = fmt::format("TEST {} ABORTED: {}", g_pending->id, MenuText(why, 48));
    g_status_ms.store(SteadyMs(), std::memory_order_release);  // lp3-nx (overlay): shown for 5 s
    g_pending.reset();
    g_has_pending.store(false, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_release);
    return;
  }
  g_reason = why;
  g_abort.store(true, std::memory_order_release);
}

static void OnSwapStep() {
  const Clock::time_point now = Clock::now();
  static Clock::time_point previous{};
  const bool first = previous == Clock::time_point{};
  const double dt_ms = first ? 0.0 : std::chrono::duration<double, std::milli>(now - previous).count();
  previous = now;
  if (!g_run) {
    if (!g_has_pending.load(std::memory_order_acquire)) return;
    std::unique_ptr<Test> fresh;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      fresh = std::move(g_pending);
      g_has_pending.store(false, std::memory_order_relaxed);
    }
    if (!fresh) return;
    auto* c = new Run;
    c->p = std::move(*fresh);
    for (const Step& step : c->p.steps) {
      for (const auto& [k, v] : step.values) {
        if (!c->originals.count(k)) c->originals[k] = rex::cvar::GetFlagByName(k);
      }
    }
    g_run = c;
    REXLOG_WARN("[LP3 bench] test {} '{}' START: {} steps, settle {:.0f} s, window {:.0f} s, live", c->p.id, c->p.name,
                c->p.steps.size(), c->p.settle_s, c->p.window_s);
    for (const auto& [k, v] : c->originals) REXLOG_WARN("[LP3 bench] test {} original {}={}", c->p.id, k, v);
    StartStep(*c, now);
    return;
  }
  Run& c = *g_run;
  if (g_abort.load(std::memory_order_acquire)) {
    std::string reason;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      reason = g_reason;
    }
    Finish(false, reason.empty() ? std::string("aborted") : reason);
    return;
  }
  if (!first && dt_ms > kGapMs) {
    Finish(false, fmt::format("a gap of {:.1f} s (HOME, sleep or a load)", dt_ms / 1000.0));
    return;
  }
  const bool stall = dt_ms > kStallMs;
  ++c.frames_phase;
  const double in_phase = std::chrono::duration<double>(now - c.t_phase).count();
  switch (c.phase) {
    case Phase::kSettle:
      if (stall) {
        REXLOG_WARN("[LP3 bench] test {} step {}/{}: a {:.0f} ms frame while settling, the settle starts again", c.p.id,
                    c.step + 1, c.p.steps.size(), dt_ms);
        c.t_phase = now;
        break;
      }
      if (in_phase >= c.p.settle_s) StartMeasure(c, now);
      break;
    case Phase::kMeasure:
      if (c.frames_phase > 1) {  // the first Swap after the cut closes the frame that started before it
        if (stall) {
          if (!c.retried) {
            c.retried = true;
            REXLOG_WARN("[LP3 bench] test {} step {}/{}: a {:.0f} ms frame in the window: settle and window again",
                        c.p.id, c.step + 1, c.p.steps.size(), dt_ms);
            c.phase = Phase::kSettle;
            c.t_phase = now;
            c.frames_phase = 0;
            break;
          }
          if (!c.invalid) {
            c.invalid = true;
            c.reason += std::string(c.reason.empty() ? "" : "; ") + fmt::format("a {:.0f} ms frame (second stall)", dt_ms);
          }
        }
        ++c.n;
        c.sum_ms += dt_ms;
        c.max_ms = std::max(c.max_ms, dt_ms);
        c.hist[std::min<size_t>(size_t(dt_ms / 0.25), c.hist.size() - 1)]++;
      } else {
        c.t_measure = now;
      }
      if (in_phase >= c.p.window_s) EndMeasure(c, now);
      break;
  }
}

void OnSwap() {
  g_swaps.fetch_add(1, std::memory_order_relaxed);  // lp3-nx (overlay): the FPS counter's frames
  OnSwapStep();
  // lp3-nx (overlay): the progress while a test runs, and once more after it ends (running = false).
  if (g_run || g_p_running.load(std::memory_order_relaxed)) Publish(Clock::now());
}

}  // namespace lp3::bench

// lp3-nx (2026-11-28, t42-system-settings.md): UE3's own GSystemSettings (FSystemSettingsData) written from the Swap tick,
// as XMOW does. Phase 1: no generated-code edit, no hook. The game's values are read at every Swap; the cuts below are
// written over them. A value that differs from what we last wrote is the game's own (a reload, SCALE) and is kept as the
// new base. Never written: FogVolumes (+112, crashed XMOW), DynamicShadows (+204), ResX/ResY/ScreenPercentage
// (+1044..+1056), DirectionalLightmaps (+52). Guest memory is big-endian (rex::byte_swap on every word).
REXCVAR_DEFINE_BOOL(lp3_ue3_settings, true, "LP3/Engine",
                    "lp3-nx: master switch for the lp3_ue3_* GSystemSettings cuts. Off: nothing is written, and the game's "
                    "values are put back once if they were. Live");
REXCVAR_DEFINE_BOOL(lp3_ue3_distortion, false, "LP3/Engine",
                    "lp3-nx: GSystemSettings.Distortion (+84). False skips the distortion pass (heat haze). Live");
REXCVAR_DEFINE_BOOL(lp3_ue3_drop_particle_distortion, false, "LP3/Engine",
                    "lp3-nx: GSystemSettings.DropParticleDistortion (+92). No reader was found in the image: expect no "
                    "effect. Live");
REXCVAR_DEFINE_BOOL(lp3_ue3_composite_dynamic_lights, true, "LP3/Engine",
                    "lp3-nx: GSystemSettings.CompositeDynamicLights (+44). Written live; it shows from the next map "
                    "(light environments already attached keep their setting)");
REXCVAR_DEFINE_INT32(lp3_ue3_particle_lod_bias, 1, "LP3/Engine",  // lp3-nx (2026-11-29, t45): 1 proven on the console in t44
                     "lp3-nx: added to the game's GSystemSettings.ParticleLODBias (+128), the result at least 0. Higher "
                     "= lower particle detail where a system has LOD levels. Live")
    .range(-2, 3);
REXCVAR_DEFINE_INT32(lp3_ue3_shadow_filter_bias, 0, "LP3/Engine",
                     "lp3-nx: added to the game's GSystemSettings.ShadowFilterQualityBias (+212); the engine clamps the "
                     "quality at 0 itself. Live")
    .range(-2, 2);
REXCVAR_DEFINE_INT32(lp3_ue3_detail_mode, -1, "LP3/Engine",
                     "lp3-nx: GSystemSettings.DetailMode (+4). -1 = the game's value; 0..2 absolute. Written live; it "
                     "shows from the next map")
    .range(-1, 2);
REXCVAR_DEFINE_INT32(lp3_ue3_draw_distance_scale, 100, "LP3/Engine",
                     "lp3-nx: percent applied to the game's GSystemSettings.MaxDrawDistanceScale (+8, float). 100 = the "
                     "game's value. Live")
    .range(25, 100);
REXCVAR_DEFINE_INT32(lp3_ue3_dynamic_lights, -1, "LP3/Engine",
                     "lp3-nx: GSystemSettings.DynamicLights (+40). -1 = the game's value; 0/1 absolute. Written live; it "
                     "shows from the next map")
    .range(-1, 1);
REXCVAR_DEFINE_INT32(lp3_ue3_shadow_res_scale, 100, "LP3/Engine",
                     "lp3-nx: percent of the game's MaxShadowResolution (+224). PHASE 2 ONLY (needs the Initialize hook, "
                     "the shadow targets are sized from it): in this build a value other than 100 is ignored and logged")
    .range(25, 100);
// lp3-nx (2026-11-29, t45-translucency-alpha.md A): UE3's own downsampled translucency. Both words are written: +96
// alone does nothing (the drawing context needs +100 && +96, renut_recomp.265.cpp:12547). The TranslucencyBuffer is
// allocated at init whatever the flags (renut_recomp.82.cpp:15661); the engine has a live console toggle for it.
// lp3-nx (2026-12-10, t88): the factory default is -1 (the game's own values: clean smoke); the menu's LOW-RES PARTICLES row
// turns the low-res buffer on (1). Was 1.
REXCVAR_DEFINE_INT32(lp3_ue3_downsample_translucency, -1, "LP3/Engine",
                     "lp3-nx: GSystemSettings.bAllowDownsampledTranslucency (+96) and bDownsampleSceneTranslucency "
                     "(+100): translucent draws (particles) into UE3's low-res buffer, upsampled once per run. -1 = the "
                     "game's values; 0 off; 1 on. Live")
    .range(-1, 1);
// lp3-nx (2026-11-29, t48): GSystemSettings.SkeletalMeshLODBias (+124) and DynamicDecals (+28), offsets from t42-system-settings.md section 6.
REXCVAR_DEFINE_INT32(lp3_ue3_skeletal_mesh_lod_bias, 1, "LP3/Engine",
                     "lp3-nx: added to the game's GSystemSettings.SkeletalMeshLODBias (+124), the result at least 0. Higher "
                     "= lower skeletal mesh detail. -1 = the game's value. Live")
    .range(-1, 3);
REXCVAR_DEFINE_INT32(lp3_ue3_dynamic_decals, 0, "LP3/Engine",
                     "lp3-nx: GSystemSettings.DynamicDecals (+28). -1 = the game's value; 0 off; 1 on. Live")
    .range(-1, 1);
// lp3-nx (2026-11-29, t51, t51-fight-dips.md B): GSystemSettings.MinShadowResolution (+216) and ShadowFadeResolution (+320).
REXCVAR_DEFINE_INT32(lp3_ue3_shadow_fade_pct, 100, "LP3/Engine",
                     "lp3-nx: percent applied to the game's GSystemSettings.MinShadowResolution (+216) and "
                     "ShadowFadeResolution (+320). Higher = the shadows of small or distant objects fade out and are "
                     "dropped. 100 = the game's values. Live")
    .range(100, 800);

namespace lp3::ue3 {
namespace {

constexpr uint32_t kGss = 0x8374C45C;  // GSystemSettings; every offset below is from here
enum class Kind : uint8_t { kInt, kFloat, kBool };
struct Field {
  uint32_t off;
  Kind kind;
  const char* name;
};
// The 101 entries of the static table at 0x83697FE0 (docs/diag/t42-system-settings.md section 6).
constexpr Field kFields[] = {
    {4, Kind::kInt, "DetailMode"},
    {8, Kind::kFloat, "MaxDrawDistanceScale"},
    {12, Kind::kBool, "bUseMaxQualityMode"},
    {16, Kind::kBool, "SpeedTreeLeaves"},
    {20, Kind::kBool, "SpeedTreeFronds"},
    {24, Kind::kBool, "StaticDecals"},
    {28, Kind::kBool, "DynamicDecals"},
    {32, Kind::kBool, "UnbatchedDecals"},
    {36, Kind::kFloat, "DecalCullDistanceScale"},
    {40, Kind::kBool, "DynamicLights"},
    {44, Kind::kBool, "CompositeDynamicLights"},
    {48, Kind::kBool, "SHSecondaryLighting"},
    {52, Kind::kBool, "DirectionalLightmaps"},
    {56, Kind::kBool, "DisableMPParticleDynamicLighting"},
    {60, Kind::kBool, "MotionBlur"},
    {64, Kind::kBool, "MotionBlurPause"},
    {68, Kind::kBool, "DepthOfField"},
    {72, Kind::kBool, "AmbientOcclusion"},
    {76, Kind::kBool, "Bloom"},
    {80, Kind::kBool, "bAllowLightShafts"},
    {84, Kind::kBool, "Distortion"},
    {88, Kind::kBool, "FilteredDistortion"},
    {92, Kind::kBool, "DropParticleDistortion"},
    {96, Kind::kBool, "bAllowDownsampledTranslucency"},
    {100, Kind::kBool, "bDownsampleSceneTranslucency"},
    {104, Kind::kBool, "bAllowDownsampledTranslucencyBehindFogVolumes"},
    {108, Kind::kBool, "LensFlares"},
    {112, Kind::kBool, "FogVolumes"},
    {116, Kind::kBool, "FloatingPointRenderTargets"},
    {120, Kind::kBool, "OneFrameThreadLag"},
    {124, Kind::kInt, "SkeletalMeshLODBias"},
    {128, Kind::kInt, "ParticleLODBias"},
    {136, Kind::kBool, "AllowOpenGL"},
    {140, Kind::kBool, "AllowRadialBlur"},
    {144, Kind::kBool, "AllowSubsurfaceScattering"},
    {148, Kind::kBool, "AllowImageReflections"},
    {152, Kind::kBool, "AllowImageReflectionShadowing"},
    {156, Kind::kInt, "MotionBlurSkinning"},
    {160, Kind::kFloat, "TessellationAdaptivePixelsPerTriangle"},
    {164, Kind::kBool, "HighPrecisionGBuffers"},
    {168, Kind::kBool, "bAllowSeparateTranslucency"},
    {172, Kind::kBool, "bAllowPostprocessMLAA"},
    {176, Kind::kBool, "bAllowHighQualityMaterials"},
    {180, Kind::kInt, "MaxFilterBlurSampleCount"},
    {184, Kind::kBool, "bAllowFracturedDamage"},
    {188, Kind::kFloat, "NumFracturedPartsScale"},
    {192, Kind::kFloat, "FractureDirectSpawnChanceScale"},
    {196, Kind::kFloat, "FractureRadialSpawnChanceScale"},
    {200, Kind::kFloat, "FractureCullDistanceScale"},
    {204, Kind::kBool, "DynamicShadows"},
    {208, Kind::kBool, "LightEnvironmentShadows"},
    {212, Kind::kInt, "ShadowFilterQualityBias"},
    {216, Kind::kInt, "MinShadowResolution"},
    {220, Kind::kInt, "MinPreShadowResolution"},
    {224, Kind::kInt, "MaxShadowResolution"},
    {228, Kind::kInt, "MaxWholeSceneDominantShadowResolution"},
    {232, Kind::kFloat, "ShadowTexelsPerPixel"},
    {236, Kind::kFloat, "PreShadowResolutionFactor"},
    {240, Kind::kBool, "bEnableBranchingPCFShadows"},
    {244, Kind::kBool, "bAllowHardwareShadowFiltering"},
    {248, Kind::kBool, "bEnableForegroundShadowsOnWorld"},
    {252, Kind::kBool, "bEnableForegroundSelfShadowing"},
    {256, Kind::kBool, "bAllowWholeSceneDominantShadows"},
    {260, Kind::kBool, "bUseConservativeShadowBounds"},
    {264, Kind::kFloat, "ShadowFilterRadius"},
    {268, Kind::kFloat, "ShadowDepthBias"},
    {272, Kind::kFloat, "HardwarePCFShadowDepthBias"},
    {276, Kind::kFloat, "HardwarePCFShadowSlopeScaleDepthBias"},
    {280, Kind::kFloat, "PerObjectShadowTransition"},
    {284, Kind::kFloat, "PerSceneShadowTransition"},
    {288, Kind::kFloat, "CSMSplitPenumbraScale"},
    {292, Kind::kFloat, "CSMSplitSoftTransitionDistanceScale"},
    {296, Kind::kFloat, "CSMSplitDepthBiasScale"},
    {300, Kind::kFloat, "CSMMinimumFOV"},
    {304, Kind::kFloat, "CSMFOVRoundFactor"},
    {308, Kind::kFloat, "UnbuiltWholeSceneDynamicShadowRadius"},
    {312, Kind::kInt, "UnbuiltNumWholeSceneDynamicShadowCascades"},
    {316, Kind::kInt, "WholeSceneShadowUnbuiltInteractionThreshold"},
    {320, Kind::kInt, "ShadowFadeResolution"},
    {324, Kind::kInt, "PreShadowFadeResolution"},
    {328, Kind::kFloat, "ShadowFadeExponent"},
    {1028, Kind::kBool, "OnlyStreamInTextures"},
    {1032, Kind::kInt, "MaxAnisotropy"},
    {1036, Kind::kFloat, "SceneCaptureStreamingMultiplier"},
    {1040, Kind::kBool, "UseVsync"},
    {1044, Kind::kFloat, "ScreenPercentage"},
    {1048, Kind::kBool, "UpscaleScreenPercentage"},
    {1052, Kind::kInt, "ResX"},
    {1056, Kind::kInt, "ResY"},
    {1060, Kind::kBool, "Fullscreen"},
    {1064, Kind::kInt, "MaxMultiSamples"},
    {1068, Kind::kBool, "bAllowD3D9MSAA"},
    {1072, Kind::kBool, "bAllowTemporalAA"},
    {1076, Kind::kFloat, "TemporalAA_MinDepth"},
    {1080, Kind::kFloat, "TemporalAA_StartDepthVelocityScale"},
    {1084, Kind::kBool, "bForceCPUAccessToGPUSkinVerts"},
    {1088, Kind::kBool, "bDisableSkeletalInstanceWeights"},
    {1092, Kind::kBool, "AllowSecondaryDisplays"},
    {1096, Kind::kInt, "SecondaryDisplayMaximumWidth"},
    {1100, Kind::kInt, "SecondaryDisplayMaximumHeight"},
    {1104, Kind::kBool, "Use16BitTextureMovies"},
};
static_assert(sizeof(kFields) / sizeof(kFields[0]) == 101, "GSystemSettings table: 101 fields");

uint32_t Load32(const uint8_t* base, uint32_t va) {
  uint32_t v;
  std::memcpy(&v, base + va, 4);
  return rex::byte_swap(v);
}
void Store32(uint8_t* base, uint32_t va, uint32_t value) {
  const uint32_t v = rex::byte_swap(value);
  std::memcpy(base + va, &v, 4);
}

void LogAll(const uint8_t* base, const char* when) {
  std::string ints, floats, bools;
  for (const Field& f : kFields) {
    const uint32_t w = Load32(base, kGss + f.off);
    switch (f.kind) {
      case Kind::kInt: ints += fmt::format("{}{} {}", ints.empty() ? "" : "; ", f.name, int32_t(w)); break;
      case Kind::kFloat: floats += fmt::format("{}{} {:g}", floats.empty() ? "" : "; ", f.name, std::bit_cast<float>(w)); break;
      case Kind::kBool: bools += fmt::format("{}{} {}", bools.empty() ? "" : "; ", f.name, w != 0 ? "True" : "False"); break;
    }
  }
  REXLOG_WARN("[LP3 ue3] {}: GSystemSettings 0x{:08X}, {} fields", when, kGss, sizeof(kFields) / sizeof(kFields[0]));
  REXLOG_WARN("[LP3 ue3] ints: {}", ints);
  REXLOG_WARN("[LP3 ue3] floats: {}", floats);
  REXLOG_WARN("[LP3 ue3] bools: {}", bools);
}

// One writable field. `game` is the game's own word (what the ini and the command line left, or what a reload put back);
// `written` is the word we stored last.
struct Cut {
  uint32_t off;
  Kind kind;
  const char* name;
  bool taken = false;
  uint32_t game = 0, written = 0;
};
Cut g_cuts[] = {
    {84, Kind::kBool, "Distortion"},
    {92, Kind::kBool, "DropParticleDistortion"},
    {44, Kind::kBool, "CompositeDynamicLights"},
    {128, Kind::kInt, "ParticleLODBias"},
    {212, Kind::kInt, "ShadowFilterQualityBias"},
    {4, Kind::kInt, "DetailMode"},
    {8, Kind::kFloat, "MaxDrawDistanceScale"},
    {40, Kind::kBool, "DynamicLights"},
    {96, Kind::kBool, "bAllowDownsampledTranslucency"},   // lp3-nx (2026-11-29, t45 A)
    {100, Kind::kBool, "bDownsampleSceneTranslucency"},   // lp3-nx (2026-11-29, t45 A)
    {124, Kind::kInt, "SkeletalMeshLODBias"},             // lp3-nx (2026-11-29, t48)
    {216, Kind::kInt, "MinShadowResolution"},             // lp3-nx (2026-11-29, t51)
    {320, Kind::kInt, "ShadowFadeResolution"},            // lp3-nx (2026-11-29, t51)
    {28, Kind::kBool, "DynamicDecals"},                   // lp3-nx (2026-11-29, t48)
};

std::string Show(const Cut& c, uint32_t w) {
  switch (c.kind) {
    case Kind::kInt: return fmt::format("{}", int32_t(w));
    case Kind::kFloat: return fmt::format("{:g}", std::bit_cast<float>(w));
    default: return w != 0 ? "True" : "False";
  }
}

// What we want in the word, given the game's own value.
uint32_t Compute(const Cut& c) {
  const uint32_t g = c.game;
  switch (c.off) {
    case 84: return REXCVAR_GET(lp3_ue3_distortion) ? 1u : 0u;
    case 92: return REXCVAR_GET(lp3_ue3_drop_particle_distortion) ? 1u : 0u;
    case 44: return REXCVAR_GET(lp3_ue3_composite_dynamic_lights) ? 1u : 0u;
    case 128: return uint32_t(std::max<int64_t>(0, int64_t(int32_t(g)) + REXCVAR_GET(lp3_ue3_particle_lod_bias)));
    case 212: return uint32_t(int32_t(std::clamp<int64_t>(int64_t(int32_t(g)) + REXCVAR_GET(lp3_ue3_shadow_filter_bias),
                                                           INT32_MIN, INT32_MAX)));
    case 4: {
      const int32_t m = REXCVAR_GET(lp3_ue3_detail_mode);
      return m < 0 ? g : uint32_t(std::clamp(m, 0, 2));
    }
    case 8: {
      const int32_t pct = REXCVAR_GET(lp3_ue3_draw_distance_scale);
      if (pct >= 100) return g;
      return std::bit_cast<uint32_t>(std::bit_cast<float>(g) * (float(pct) / 100.0f));
    }
    case 40: {
      const int32_t m = REXCVAR_GET(lp3_ue3_dynamic_lights);
      return m < 0 ? g : (m != 0 ? 1u : 0u);
    }
    case 96:
    case 100: {  // lp3-nx (2026-11-29, t45 A)
      const int32_t m = REXCVAR_GET(lp3_ue3_downsample_translucency);
      return m < 0 ? g : (m != 0 ? 1u : 0u);
    }
    case 124: {  // lp3-nx (2026-11-29, t48)
      const int32_t b = REXCVAR_GET(lp3_ue3_skeletal_mesh_lod_bias);
      return b < 0 ? g : uint32_t(std::max<int64_t>(0, int64_t(int32_t(g)) + b));
    }
    case 28: {  // lp3-nx (2026-11-29, t48)
      const int32_t m = REXCVAR_GET(lp3_ue3_dynamic_decals);
      return m < 0 ? g : (m != 0 ? 1u : 0u);
    }
    case 216:
    case 320: {  // lp3-nx (2026-11-29, t51)
      const int32_t pct = REXCVAR_GET(lp3_ue3_shadow_fade_pct);
      if (pct <= 100) return g;
      return uint32_t(int32_t(std::clamp<int64_t>(int64_t(int32_t(g)) * pct / 100, INT32_MIN, INT32_MAX)));
    }
  }
  return g;
}

bool g_first = true;
bool g_res_scale_logged = false;
int g_game_change_logs = 0;
bool g_init_logged = false;    // lp3-nx (2026-11-29, t45): bIsInitialized seen
bool g_moved_logged = false;   // lp3-nx (2026-11-29, t45): first "game changed" seen
bool g_trans_logged = false;   // lp3-nx (2026-11-29, t45 A): TranslucencyBuffer seen allocated
constexpr uint32_t kGsrt = 0x83766B54;  // GSceneRenderTargets (t45 A.2)

}  // namespace

// Every D3DDevice_Swap, from StatsGameFrame (same thread as lp3::bench::OnSwap). 10 loads a frame, no lock.
void OnSwap() {
  uint8_t* const base = ::rex::system::kernel_state()->memory()->virtual_membase();
  if (!base) return;
  if (g_first) LogAll(base, "first Swap, the game's values (after the ini and the command line)");
  // lp3-nx (2026-11-29, t45-translucency-alpha.md A.5): the first Swap runs before FSystemSettings::Initialize; dump the
  // game's real values once it is done, and once more when the game first overwrites one of ours.
  if (!g_init_logged && Load32(base, kGss + 1108) != 0) {
    g_init_logged = true;
    LogAll(base, "FSystemSettings initialized (bIsInitialized +1108): the game's own values");
  }
  if (!g_moved_logged && !g_first) {
    bool moved = false;
    for (const Cut& c : g_cuts) moved |= c.taken && Load32(base, kGss + c.off) != c.written;
    if (moved) {
      g_moved_logged = true;
      LogAll(base, "the game wrote its own values over ours (first change): the game's values");
    }
  }
  if (!g_trans_logged && Load32(base, kGsrt + 1356) != 0) {
    g_trans_logged = true;
    REXLOG_WARN("[LP3 ue3] scene targets 0x{:08X}: buffer {}x{}, downsample factor {}, TranslucencyBuffer {}x{} "
                "(surface 0x{:08X}), SmallDepth 0x{:08X}, +2792 0x{:08X}; downsample_translucency {}",
                kGsrt, Load32(base, kGsrt + 204), Load32(base, kGsrt + 208), Load32(base, kGsrt + 248),
                Load32(base, kGsrt + 252), Load32(base, kGsrt + 256), Load32(base, kGsrt + 1356),
                Load32(base, kGsrt + 608), Load32(base, kGsrt + 2792), REXCVAR_GET(lp3_ue3_downsample_translucency));
  }
  if (!g_res_scale_logged && REXCVAR_GET(lp3_ue3_shadow_res_scale) != 100) {
    g_res_scale_logged = true;
    REXLOG_WARN("[LP3 ue3] lp3_ue3_shadow_res_scale {} needs the Initialize hook (Phase 2), ignored",
                REXCVAR_GET(lp3_ue3_shadow_res_scale));
  }
  const bool master = REXCVAR_GET(lp3_ue3_settings);
  std::string changed, game_moved;
  for (Cut& c : g_cuts) {
    const uint32_t actual = Load32(base, kGss + c.off);
    if (!c.taken || actual != c.written) {  // the game's own value (first look, a reload, SCALE)
      if (c.taken) {
        game_moved += fmt::format("{}{}: we wrote {}, the game's now {}", game_moved.empty() ? "" : "; ", c.name,
                                  Show(c, c.written), Show(c, actual));
      }
      c.game = actual;
      c.taken = true;
    }
    const uint32_t wanted = master ? Compute(c) : c.game;
    if (wanted != actual) {
      Store32(base, kGss + c.off, wanted);
      changed += fmt::format("{}{} {} -> {} (game {})", changed.empty() ? "" : "; ", c.name, Show(c, actual),
                             Show(c, wanted), Show(c, c.game));
    }
    c.written = wanted;
  }
  if (!game_moved.empty() && g_game_change_logs < 20) {  // should not happen in play; capped
    ++g_game_change_logs;
    REXLOG_WARN("[LP3 ue3] the game changed a value we had written (taken as its own, written again): {}", game_moved);
  }
  if (g_first) {
    REXLOG_WARN("[LP3 ue3] cuts: lp3_ue3_settings {}, distortion {}, drop_particle_distortion {}, composite_dynamic_lights {}, "
                "particle_lod_bias {}, shadow_filter_bias {}, detail_mode {}, draw_distance_scale {}, dynamic_lights {}, "
                "downsample_translucency {}, skeletal_mesh_lod_bias {}, dynamic_decals {}, shadow_fade_pct {}; written: {}",
                master ? 1 : 0, REXCVAR_GET(lp3_ue3_distortion) ? 1 : 0, REXCVAR_GET(lp3_ue3_drop_particle_distortion) ? 1 : 0,
                REXCVAR_GET(lp3_ue3_composite_dynamic_lights) ? 1 : 0, REXCVAR_GET(lp3_ue3_particle_lod_bias),
                REXCVAR_GET(lp3_ue3_shadow_filter_bias), REXCVAR_GET(lp3_ue3_detail_mode),
                REXCVAR_GET(lp3_ue3_draw_distance_scale), REXCVAR_GET(lp3_ue3_dynamic_lights),
                REXCVAR_GET(lp3_ue3_downsample_translucency), REXCVAR_GET(lp3_ue3_skeletal_mesh_lod_bias),
                REXCVAR_GET(lp3_ue3_dynamic_decals), REXCVAR_GET(lp3_ue3_shadow_fade_pct),
                changed.empty() ? std::string("(nothing)") : changed);
    LogAll(base, "first Swap, after lp3_ue3_*");
    g_first = false;
  } else if (!changed.empty()) {
    REXLOG_WARN("[LP3 ue3] live: {}", changed);
  }
}

}  // namespace lp3::ue3

#if defined(__SWITCH__)
#include <pthread.h>  // lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): the clock worker is a pthread
#include <switch.h>   // lp3-nx (2026-12-10, like gears2-nx): idle ticks, the GPU load ioctl, the CPU-only clkrst read
#endif
#include <string_view>
// lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): the clock options, a line-by-line port of XMOW's xmow_cpu_clock.cpp (CPU
// BOOST: 0.1.35d; GPU BOOST: the same mechanism for the GPU, 0.1.35e, tested in XMOW's test 62) and xmow_gpu_boost.cpp
// (OFFICIAL GPU BOOST + BOOST WITH RAM 1600). Table and reasons: docs/diag/t50-clock-like-xmow.md. Replaces t49's own
// design (one boost state for three clocks, EMC set by clkrst, 3-session reads, "not ours any more -> give up").
//  - CPU BOOST / GPU BOOST are CEILINGS: the clock stays where it is (stock or a sys-clk / HorizonOC profile) and goes up
//    to the ceiling only while the average frame interval is above 1.1 x 33.33 ms (below ~27 fps) for 0.25 s; a boost
//    lasts at least 2 s and ends 3 s after the need ends, giving back the clock read when it started. While boosting the
//    worker ticks every 0.1 s and sets the ceiling again whenever the clock was put back to that base (the system / a
//    clock tool rewriting its own value: the boost wins while needed). A clock moved to any OTHER value 3 times in 30 s =
//    another tool owns it: that part pauses until its row changes.
//  - When both ceilings are on and a need starts, the GPU boost starts when the GPU is busy >= 85 % of the time, else the
//    CPU; with no GPU busy measure both. The GPU never touches the memory clock (XMOW does not either).
//  - lp3-nx (2026-12-10, like gears2-nx / Melhorar Ports): the frame-rate rule and the routing above are REPLACED by the
//    load rule: each boost follows its own load (CPU: the busiest of the game's 3 cores, idle ticks; GPU: the driver's
//    PMU_GET_GPU_LOAD); 1 s at >= 99 % at the base clock starts it; every 3 s load x ceiling / base < 99 % ends it; the
//    CPU is checked every 0.05 s while boosting. Without a load measure the old frame-rate rule is the fallback.
//  - Every clkrst call is initialize / open session / call / close session / exit (sdk switch_apm.cpp RexSwitchClkRead /
//    RexSwitchClkSet); a read is the CPU and the GPU only (2 sessions), at most once per tick.
//  - The worker is a pthread, detached with pthread_detach (its return value ignored, as XMOW: std::thread::detach throws
//    ENOSYS on libnx, the t49 crash).
extern "C" {
int RexSwitchClkRead(uint32_t* cpu_hz, uint32_t* gpu_hz, uint32_t* emc_hz);  // sdk/src/ui/switch_apm.cpp; emc_hz may be null
int RexSwitchClkSet(int which, uint32_t hz);                                  // 0 CPU, 1 GPU, 2 EMC; 1 = accepted
void RexSwitchApmRequestGpuMhz(int mhz);
void RexSwitchApmAllowRam1600(int allow);
void RexSwitchApmApply(void);
int RexSwitchApmRestore(void);
int RexSwitchApmActive(void);
int RexSwitchDockedEffective(void);
}
REXCVAR_DECLARE(bool, banjo_gpu_boost);  // cpu/banjo_enhancements.cpp

// lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): xmow_gpu_boost. The key keeps its t49 name so a saved value still works.
REXCVAR_DEFINE_BOOL(lp3_factory_boost, true, "LP3/Clock",
                    "lp3-nx: OFFICIAL GPU BOOST (XMOW's xmow_gpu_boost): the official GPU profile of 460.8 MHz (apm), "
                    "handheld only; docked it does nothing. Turning it off restores the previous profile. Live.");
// lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): xmow_gpu_boost_ram1600.
REXCVAR_DEFINE_BOOL(lp3_factory_ram1600, true, "LP3/Clock",
                    "lp3-nx: BOOST WITH RAM 1600 (XMOW's xmow_gpu_boost_ram1600): the GPU boost uses the official handheld "
                    "mode GPU 460 + RAM 1600 (fixes audio crackle at stock CPU). Live.");
// lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): xmow_cpu_mhz (XMOW's code default is 0; 1785 is the value of the user's
// tested XMOW config, which the user calls XMOW's default). The key keeps its t49 name: the user's saved OFF still works.
REXCVAR_DEFINE_INT32(lp3_cpu_boost_mhz, 1428, "LP3/Clock",
                     "lp3-nx: CPU boost CEILING in MHz (clkrst), handheld and docked: 0 = off (the port never touches the CPU "
                     "clock), 1224, 1428, 1581 or 1785 (any other value becomes the nearest one). The CPU stays at the "
                     "system's rate and goes up to this clock when its busiest core is at 99 % load for 1 s; every 3 s the "
                     "load is checked again and the CPU comes back when the base clock would no longer be saturated, when "
                     "set to 0 and when the game closes. If sys-clk or HorizonOC also "
                     "sets the CPU the port pauses itself and keeps that clock. Live");
// lp3-nx (2026-11-29, t50, like XMOW 0.1.35e xmow_gpu_boost_teto): the list the user approved, 0 / 614 / 768.
REXCVAR_DEFINE_INT32(lp3_gpu_boost_mhz, 614, "LP3/Clock",
                     "lp3-nx: GPU boost CEILING in MHz (clkrst), handheld and docked: 0 = off, 614 or 768 (any other value "
                     "becomes the nearest one). The GPU stays at the rate it has (the official GPU boost's 460, a HorizonOC "
                     "profile, the docked 768) and goes up to this clock when the GPU load is 99 % for 1 s; every 3 s the load is "
                     "checked again and the GPU comes back when the base clock would no longer be saturated, when set to 0 "
                     "and when the game closes. Nothing happens when the GPU already runs at or above the ceiling. If sys-clk or HorizonOC also "
                     "sets the GPU the port pauses that part. Live");

namespace lp3::clock {
namespace {

using Clk = std::chrono::steady_clock;

constexpr int kAllowed[] = {0, 1224, 1428, 1581, 1785};
constexpr int kAllowedGpu[] = {0, 614, 768};
constexpr uint32_t kTolHz = 5000000u;              // 5 MHz: the clock tables round differently
constexpr int64_t kOtherWindowNs = 30000000000LL;  // 30 s
constexpr size_t kOthersToPause = 3;               // another tool seen this many times in the window: pause
// lp3-nx (2026-11-29, t50 log 07:49:49): appletSetCpuBoostMode(FastLoad), used by deko3d while a draw waits on a
// shader compile, drops the GPU to 76.8 MHz for its duration. Below this rate the reading is the system's temporary
// one: no boost starts from it, and it never counts as a tool.
constexpr uint32_t kGpuFloorHz = 300000000u;
constexpr int64_t kTickActiveNs = 250000000LL;     // 0.25 s while a ceiling is on (load check)
constexpr int64_t kTickBoostNs = 100000000LL;      // 0.1 s while only the GPU boost is on
constexpr int64_t kTickCpuBoostNs = 50000000LL;    // 0.05 s while the CPU boost is on (CPU-only read, see the top)
constexpr int64_t kGpuCheckNs = 100000000LL;       // the GPU rate is read at most every 0.1 s
constexpr int64_t kBetweenLogsNs = 5000000000LL;   // at most one change line per 5 s
constexpr int64_t kGapNs = 3000000000LL;           // ticks further apart than this: the console slept (resume)
// lp3-nx (2026-12-10, like gears2-nx): the load rule.
constexpr double kLoadPct = 99.0;                  // saturated
constexpr double kCpuLoadPct = 90.0;               // CPU: busiest core at 90 % (user 11/12, as in gears2-nx; same rule)
// lp3-nx t92: the end stays the rule of three (load at the boost clock x boost / base below the start threshold =
// the base clock copes), and never while the frame rate is below ~24 fps (user 13/12: no extra margin).
constexpr int64_t kStartWinNs = 1000000000LL;      // 1 s saturated at the base clock starts a boost
constexpr int64_t kCheckNs = 3000000000LL;         // a boost is checked again every 3 s
constexpr int kCores = 3;                          // the cores an application runs on
constexpr int64_t kSamplerNs = 100000000LL;        // each core's idle ticks read every 0.1 s

std::atomic<bool> g_paused_pub{false};
std::atomic<bool> g_thread_started{false};
std::atomic<bool> g_exit{false};
std::atomic<bool> g_atexit{false};
std::atomic<uint32_t> g_resets_cpu{0};  // times the CPU rate was found moved and set again
std::atomic<uint32_t> g_resets_gpu{0};

// Frame-rate fallback (no load measure), written by OnSwap (game thread), read by the worker.
constexpr float kAlpha = 0.2f;                    // ~8 frames
constexpr float kLimitMs = 33.333f * 1.10f;       // average frame interval above this = below ~27 fps = need
constexpr float kMaxSampleMs = 250.0f;            // one stall (loading, sleep) must not swamp the average
constexpr int64_t kNeedNs = 250000000LL;          // need must last this long to start a boost
constexpr int64_t kBoostMinNs = 2000000000LL;     // a boost stays at least 2 s
constexpr int64_t kNoNeedNs = 3000000000LL;       // and ends after 3 s without need
constexpr int64_t kSummaryNs = 60000000000LL;     // counters line every 60 s
std::atomic<float> g_avg_ms{0.0f};
std::atomic<int64_t> g_need_since{0};  // ns since when the average is above the limit, 0 = no need
// lp3-nx t92 (user 13/12): a drop to ~20 fps starts a boost even when no load reaches its threshold (a heavy corridor
// held 20 fps with the busiest core under 90 %; a higher clock set by hand gave 25). Only real drops: 24 fps (user 13/12 after t92: 22 worked, 24 is better), not 27.
constexpr float kLowMs = 1000.0f / 24.0f;
std::atomic<int64_t> g_low_since{0};   // ns since when the average is above kLowMs, 0 = not low
std::atomic<bool> g_released{false};   // Release .. Resume: the focus is away, the worker sets nothing
std::atomic<bool> g_active_pub{false};

// Time-weighted average of a load (%).
struct LoadAcc {
  double sum = 0.0;
  int64_t t = 0;
  void Add(double v, int64_t dt) {
    sum += v * double(dt);
    t += dt;
  }
  double Avg() const { return t > 0 ? sum / double(t) : -1.0; }
  void Reset() {
    sum = 0.0;
    t = 0;
  }
};

std::mutex g_lock;  // guards `g`, `gg` and every clkrst call of the worker and of Shutdown
struct State {
  bool held = false;     // we took the CPU rate (orig is the one to give back)
  uint32_t orig_hz = 0;
  int set_mhz = 0;       // the rate we asked for last (MHz), 0 = none
  int last_want = -1;    // lp3_cpu_boost_mhz (normalized) at the last tick
  bool paused = false;
  std::vector<int64_t> others;  // ns of the changes to a value that is not the base
  std::vector<int64_t> all;     // ns of every change away from what we set
  bool dock_known = false;
  bool dock = false;
  int64_t last_tick_ns = 0;
  int64_t last_log_ns = 0;
  bool boost = false;    // false = IDLE: the base rate, the port touches nothing
  int64_t boost_since_ns = 0;
  int64_t last_need_ns = 0;
  LoadAcc acc;           // the load since the last decision
  LoadAcc minute;        // the load over the 60 s summary window
  int64_t boost_acc_ns = 0;  // time in BOOST in the current 60 s window
  int64_t window_start_ns = 0;
  uint32_t resets_cpu_start = 0;
  uint32_t resets_gpu_start = 0;
} g;

// The GPU boost state, independent of the CPU one (own base, timers and pause). Guarded by g_lock.
struct GpuState {
  bool boost = false;
  uint32_t base_hz = 0;  // the GPU rate read when the boost started (given back at the end)
  int set_mhz = 0;       // ceiling asked for
  int last_want = -1;
  bool paused = false;
  std::vector<int64_t> others;
  std::vector<int64_t> all;
  bool dock_known = false;
  bool dock = false;
  int64_t boost_since_ns = 0;
  int64_t last_need_ns = 0;
  int64_t last_read_ns = 0;
  LoadAcc acc;
  LoadAcc minute;
  int64_t boost_acc_ns = 0;
} gg;
std::atomic<bool> g_gpu_active_pub{false};
std::atomic<bool> g_gpu_paused_pub{false};

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(Clk::now().time_since_epoch()).count();
}

// ---- load measures (gears2-nx 2026-12-10) ----
// CPU: one sampler thread pinned to each of the game's cores reads that core's idle ticks (the kernel gives them only
// to a thread running on the core) every 0.1 s; the worker turns two readings into the share of time the core was busy.
struct CoreSample {
  std::atomic<uint64_t> tick{0};
  std::atomic<uint64_t> idle{0};
};
CoreSample g_core[kCores];
struct CoreLast {
  uint64_t tick = 0, idle = 0;
};
CoreLast g_core_last[kCores];
int g_cpu_measure = 0;  // 0 not known yet, 1 ok, -1 none (worker only)
int64_t g_cpu_measure_since = 0;
int g_gpu_measure = 0;  // 0 not opened yet, 1 ok, -1 none (worker only)
#if defined(__SWITCH__)
Thread g_sampler[kCores];
u32 g_nv_fd = 0;

void SamplerMain(void* arg) {
  const int c = int(reinterpret_cast<intptr_t>(arg));
  while (!g_exit.load(std::memory_order_relaxed)) {
    u64 idle = 0;
    if (R_SUCCEEDED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, UINT64_MAX))) {
      g_core[c].idle.store(idle, std::memory_order_relaxed);
      g_core[c].tick.store(svcGetSystemTick(), std::memory_order_release);
    }
    svcSleepThread(kSamplerNs);
  }
}
#endif

void StartSamplers() {
#if defined(__SWITCH__)
  for (int c = 0; c < kCores; ++c) {
    // Priority 0x20 (above the game's usual 0x2C): a few microseconds every 0.1 s, so a busy core still gets its reading.
    Result rc = threadCreate(&g_sampler[c], SamplerMain, reinterpret_cast<void*>(intptr_t(c)), nullptr, 0x4000, 0x20, c);
    if (R_SUCCEEDED(rc)) rc = threadStart(&g_sampler[c]);
    if (R_FAILED(rc)) REXLOG_WARN("[LP3 clock] CPU load sampler on core {} did not start (0x{:X})", c, unsigned(rc));
  }
#endif
}

// The busiest core's busy share (%) since the previous call; -2 = measured, but no new reading since the previous call
// (the worker ticks faster than the samplers while boosting, and while the measure is still being checked); -1 = no
// measure (the frame-rate fallback).
double SampleCpuLoad(int64_t now) {
  if (g_cpu_measure < 0) return -1.0;
  double best = -1.0;
  for (int c = 0; c < kCores; ++c) {
    uint64_t t = g_core[c].tick.load(std::memory_order_acquire);
    uint64_t i = g_core[c].idle.load(std::memory_order_relaxed);
    if (g_core[c].tick.load(std::memory_order_acquire) != t) {  // written in between: read again
      t = g_core[c].tick.load(std::memory_order_acquire);
      i = g_core[c].idle.load(std::memory_order_relaxed);
    }
    if (t == 0) continue;
    CoreLast& last = g_core_last[c];
    if (last.tick == 0 || t < last.tick || i < last.idle) {
      last = {t, i};
      continue;
    }
    if (t == last.tick) continue;  // no new reading yet (the worker ticks faster than the sampler while boosting)
    const double busy = 100.0 * (1.0 - double(i - last.idle) / double(t - last.tick));
    best = std::max(best, std::clamp(busy, 0.0, 100.0));
    last = {t, i};
  }
  if (g_cpu_measure == 0) {
    if (g_cpu_measure_since == 0) g_cpu_measure_since = now;
    if (best >= 0.0) {
      g_cpu_measure = 1;
      REXLOG_WARN("[LP3 clock] CPU load measure: per-core idle ticks OK (busiest core {:.0f}%)", best);
    } else if (now - g_cpu_measure_since > 3000000000LL) {
      g_cpu_measure = -1;
      REXLOG_WARN("[LP3 clock] CPU load measure: NONE (no idle ticks in 3 s): CPU BOOST follows the frame rate");
    }
  }
  if (best < 0.0 && g_cpu_measure >= 0) return -2.0;
  return best;
}

// The GPU load (%) from the driver; -1 = no measure.
double SampleGpuLoad() {
#if defined(__SWITCH__)
  if (g_gpu_measure < 0) return -1.0;
  if (g_gpu_measure == 0) {
    Result rc = nvInitialize();  // reference counted: deko3d holds it already
    if (R_SUCCEEDED(rc)) {
      rc = nvOpen(&g_nv_fd, "/dev/nvhost-ctrl-gpu");
      if (R_FAILED(rc)) nvExit();
    }
    if (R_FAILED(rc)) {
      g_gpu_measure = -1;
      REXLOG_WARN("[LP3 clock] GPU load measure: NONE (nvhost-ctrl-gpu 0x{:X}): GPU BOOST follows the frame rate",
                  unsigned(rc));
      return -1.0;
    }
    g_gpu_measure = 1;
  }
  u32 load = 0;  // per mille
  const Result rc = nvIoctl(g_nv_fd, 0x80044715u, &load);  // NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD
  if (R_FAILED(rc)) {
    REXLOG_WARN("[LP3 clock] GPU load measure: NONE (PMU_GET_GPU_LOAD 0x{:X}): GPU BOOST follows the frame rate",
                unsigned(rc));
    nvClose(g_nv_fd);
    nvExit();
    g_gpu_measure = -1;
    return -1.0;
  }
  static bool said = false;
  if (!said) {
    said = true;
    REXLOG_WARN("[LP3 clock] GPU load measure: driver counter OK ({:.1f}%)", load / 10.0);
  }
  return std::min(100.0, load / 10.0);
#else
  g_gpu_measure = -1;
  return -1.0;
#endif
}

// A value that is not allowed becomes the nearest allowed one (logged once).
int NormalizeGpu(int32_t asked) {
  int best = 0;
  int64_t dist = INT64_MAX;
  for (const int p : kAllowedGpu) {
    const int64_t d = std::llabs(int64_t(asked) - int64_t(p));
    if (d < dist) {
      dist = d;
      best = p;
    }
  }
  if (best != asked) {
    static int32_t warned = INT32_MIN;
    if (warned != asked) {
      warned = asked;
      REXLOG_WARN("[LP3 clock] lp3_gpu_boost_mhz {} is not an allowed value (0 / 614 / 768): using {}", asked, best);
    }
  }
  return best;
}

int Normalize(int32_t asked) {
  int best = 0;
  int64_t dist = INT64_MAX;
  for (const int p : kAllowed) {
    const int64_t d = std::llabs(int64_t(asked) - int64_t(p));
    if (d < dist) {
      dist = d;
      best = p;
    }
  }
  if (best != asked) {
    static int32_t warned = INT32_MIN;
    if (warned != asked) {
      warned = asked;
      REXLOG_INFO("[LP3 clock] lp3_cpu_boost_mhz {} is not an allowed value (0 / 1224 / 1428 / 1581 / 1785): using {}", asked,
                  best);
    }
  }
  return best;
}

bool SetCpu(uint32_t hz) { return RexSwitchClkSet(0, hz) != 0; }
bool SetGpu(uint32_t hz) { return RexSwitchClkSet(1, hz) != 0; }

// The CPU rate alone: one clkrst session instead of two (the 0.05 s check while the CPU boost is on).
uint32_t ReadCpuOnly() {
#if defined(__SWITCH__)
  if (R_FAILED(clkrstInitialize())) return 0;
  u32 hz = 0;
  ClkrstSession ses{};
  if (R_SUCCEEDED(clkrstOpenSession(&ses, PcvModuleId_CpuBus, 3))) {
    if (R_FAILED(clkrstGetClockRate(&ses, &hz))) hz = 0;
    clkrstCloseSession(&ses);
  }
  clkrstExit();
  return hz;
#else
  return 0;
#endif
}

// Clocks read at most once per tick, only when a path needs them.
struct Reads {
  bool done = false, cpu_done = false;
  uint32_t cpu = 0, gpu = 0;
  void Read() {  // both (2 sessions)
    if (done) return;
    done = cpu_done = true;
    RexSwitchClkRead(&cpu, &gpu, nullptr);
  }
  void ReadCpu() {  // the CPU only (1 session)
    if (cpu_done) return;
    cpu_done = true;
    cpu = ReadCpuOnly();
  }
};

bool Near(uint32_t a, uint32_t b) { return (a > b ? a - b : b - a) <= kTolHz; }

void Prune(std::vector<int64_t>& v, int64_t now) {
  std::erase_if(v, [now](int64_t t) { return now - t > kOtherWindowNs; });
}

// A line for a real change, at most one per 5 s (the pause line does not use this).
void LogChange(int64_t now, uint32_t before_hz, int new_mhz, const char* why, bool ok) {
  if (g.last_log_ns != 0 && now - g.last_log_ns < kBetweenLogsNs) return;
  g.last_log_ns = now;
  if (ok) {
    REXLOG_INFO("[LP3 clock] CPU {} -> {} MHz ({}; {} re-sets so far)", before_hz / 1000000u, new_mhz, why,
                g_resets_cpu.load(std::memory_order_relaxed));
  } else {
    REXLOG_WARN("[LP3 clock] CPU {} -> {} MHz ({}): clkrst REFUSED the rate", before_hz / 1000000u, new_mhz, why);
  }
}

// The CPU part of a tick. Holds g_lock. `load`: the busiest core's load over `dt`, -2 = no new reading this tick,
// -1 = no measure.
void TickCpu(int want, int64_t now, int64_t dt, bool gap, Reads& reads, double load) {
  if (want != g.last_want) {
    g.last_want = want;
    g.paused = false;  // the pause ends only when the cvar changes
    g_paused_pub.store(false);
    g.others.clear();
    g.all.clear();
    g.acc.Reset();
  }

  if (want == 0) {
    if (g.held) {
      if (!g.paused && g.orig_hz != 0) {
        const bool ok = SetCpu(g.orig_hz);
        LogChange(now, uint32_t(g.set_mhz) * 1000000u, int(g.orig_hz / 1000000u), "restored", ok);
      }
      g.held = false;
      g.set_mhz = 0;
    }
    g.boost = false;
    g_active_pub.store(false);
    g.window_start_ns = 0;
    return;
  }
  if (g.paused) return;

  // lp3-nx t92: -2 (measured, no new reading this tick) is measured too; only -1 falls back to the frame rate. It was
  // `load > -1.5`, which sent every -2 tick to the frame-rate path: 5 of 6 boosts in the t91 test ended after ~3 s
  // with the scene still heavy (20 fps), the off line without load numbers.
  const bool measured = load != -1.0;
  if (gap) {
    g.acc.Reset();
  } else if (load >= 0.0) {
    g.acc.Add(load, dt);
    g.minute.Add(load, dt);
  }

  if (!g.boost) {
    // IDLE -> BOOST: 1 s saturated at the base clock (or, with no measure, the old frame-rate need).
    double avg = -1.0;
    if (measured) {
      if (g.acc.t < kStartWinNs) return;
      avg = g.acc.Avg();
      g.acc.Reset();
      const int64_t low = g_low_since.load(std::memory_order_relaxed);
      if (avg < kCpuLoadPct && (low == 0 || now - low < kStartWinNs)) return;
    } else {
      const int64_t since = g_need_since.load(std::memory_order_relaxed);
      if (since == 0 || now - since < kNeedNs) return;
    }
    reads.ReadCpu();
    const uint32_t cpu = reads.cpu;
    if (cpu == 0 || cpu + kTolHz >= uint32_t(want) * 1000000u) return;  // nothing to do at or above the ceiling
    g.boost = true;
    g.boost_since_ns = now;
    g.last_need_ns = now;
    g.held = true;
    g.orig_hz = cpu;
    g.set_mhz = 0;
    g.acc.Reset();
    g_active_pub.store(true);
    if (avg >= 0.0) {
      REXLOG_WARN("[LP3 clock] CPU boost on (busiest core {:.1f}% at {} MHz for 1 s) -> {} MHz", avg, cpu / 1000000u, want);
    } else {
      REXLOG_WARN("[LP3 clock] CPU boost on (no load measure; avg {:.1f} ms) -> {} MHz (base {} MHz)",
                  g_avg_ms.load(std::memory_order_relaxed), want, cpu / 1000000u);
    }
  } else {
    // BOOST: checked every 3 s. The load at the ceiling scaled to the base clock still saturated = stay.
    bool end = false;
    double avg = -1.0, eq = -1.0;
    if (measured) {
      if (g.acc.t >= kCheckNs) {
        avg = g.acc.Avg();
        g.acc.Reset();
        const double base_mhz = double(g.orig_hz) / 1e6;
        eq = base_mhz > 0.0 ? avg * double(want) / base_mhz : 0.0;
        end = eq < kCpuLoadPct && g_low_since.load(std::memory_order_relaxed) == 0;
      }
    } else {
      if (g_need_since.load(std::memory_order_relaxed) != 0) g.last_need_ns = now;
      end = now - g.boost_since_ns >= kBoostMinNs && now - g.last_need_ns >= kNoNeedNs;
    }
    if (end) {
      const bool ok = g.orig_hz != 0 ? SetCpu(g.orig_hz) : true;
      if (avg >= 0.0) {
        REXLOG_WARN("[LP3 clock] CPU boost off after {:.1f} s (busiest core {:.1f}% at {} MHz = {:.0f}% at {} MHz) -> {} "
                    "MHz{}",
                    double(now - g.boost_since_ns) / 1e9, avg, want, eq, g.orig_hz / 1000000u, g.orig_hz / 1000000u,
                    ok ? "" : ", REFUSED");
      } else {
        REXLOG_WARN("[LP3 clock] CPU boost off after {:.1f} s (CPU -> {} MHz{})", double(now - g.boost_since_ns) / 1e9,
                    g.orig_hz / 1000000u, ok ? "" : ", REFUSED");
      }
      g.boost = false;
      g.held = false;
      g.set_mhz = 0;
      g.acc.Reset();
      g_active_pub.store(false);
      return;
    }
    reads.ReadCpu();
  }

  const bool dock = RexSwitchDockedEffective() != 0;
  const bool dock_change = g.dock_known && dock != g.dock;
  g.dock_known = true;
  g.dock = dock;
  const uint32_t cpu = reads.cpu;
  if (cpu == 0) return;  // no read: nothing to compare

  const uint32_t want_hz = uint32_t(want) * 1000000u;
  const char* why = nullptr;
  if (g.set_mhz == 0) {
    why = "boost";  // just entered BOOST (logged by the boost on line)
  } else if (g.set_mhz != want) {
    why = "menu";
  } else if (!Near(cpu, want_hz)) {
    // The rate moved away from what we set. Back to the base (the original one) or right after a dock change or a resume
    // from sleep = the system / the clock tool put its own rate back: set it again. Any other value = another tool.
    const bool system = Near(cpu, g.orig_hz) || dock_change || gap;
    g.all.push_back(now);
    if (!system) g.others.push_back(now);
    Prune(g.all, now);
    Prune(g.others, now);
    if (g.others.size() >= kOthersToPause) {
      g.paused = true;
      g_paused_pub.store(true);
      REXLOG_WARN("[LP3 clock] another clock tool (sys-clk / HorizonOC) is setting the CPU: CPU BOOST paused, it keeps its "
                  "clock");
      return;
    }
    why = dock_change ? "docked change" : gap ? "resumed" : system ? "reset to the base rate" : "changed by another tool";
    g_resets_cpu.fetch_add(1, std::memory_order_relaxed);
  }
  if (!why) return;
  if (Near(cpu, want_hz)) {
    g.set_mhz = want;  // already there: nothing to set
    return;
  }
  const bool ok = SetCpu(want_hz);
  g.set_mhz = want;  // asked (a refusal shows up as another change at the next tick and is counted)
  if (ok && std::string_view(why) == "boost") return;  // the "boost on" line already says it
  LogChange(now, cpu, want, why, ok);
}

// The GPU part of a tick. Holds g_lock. `load`: the GPU load over this tick, -1 = no measure.
void TickGpu(int want, int64_t now, int64_t dt, bool gap, Reads& reads, double load) {
  if (want != gg.last_want) {
    gg.last_want = want;
    gg.paused = false;  // the pause ends only when the cvar changes
    g_gpu_paused_pub.store(false);
    gg.others.clear();
    gg.all.clear();
    gg.acc.Reset();
  }
  if (want == 0) {
    if (gg.boost) {
      if (!gg.paused && gg.base_hz != 0) {
        const bool ok = SetGpu(gg.base_hz);
        REXLOG_WARN("[LP3 clock] GPU boost off (set to 0) (GPU -> {} MHz{})", gg.base_hz / 1000000u, ok ? "" : ", REFUSED");
      }
      gg.boost = false;
      g_gpu_active_pub.store(false);
    }
    return;
  }
  if (gg.paused) return;
  const uint32_t want_hz = uint32_t(want) * 1000000u;
  const bool measured = load >= 0.0;
  if (gap) {
    gg.acc.Reset();
  } else if (measured) {
    gg.acc.Add(load, dt);
    gg.minute.Add(load, dt);
  }

  if (!gg.boost) {
    double avg = -1.0;
    if (measured) {
      if (gg.acc.t < kStartWinNs) return;
      avg = gg.acc.Avg();
      gg.acc.Reset();
      const int64_t low = g_low_since.load(std::memory_order_relaxed);
      // lp3-nx (adapted from di-nx t53, the user 20/12): the dynamic resolution steps down first; the boost starts at
      // the lowest step, when the frame rate is already low (the rule above), or when the dynamic resolution had its
      // window (kHoldNs) without a step: LP3's budget rises to the CPU side's time (sasrt_dynamic_cpu_aware), so a
      // saturated GPU may not be over it and the steps would never come; then the boost is the tool left.
      static int64_t held_since = 0;
      static int32_t held_lines = 0;
      if (avg < kLoadPct && (low == 0 || now - low < kStartWinNs)) {
        held_since = 0;
        return;
      }
      // lp3-nx t95: held with a low frame rate too (it started the boost at once at 720), and each hold asks the
      // dynamic resolution for a step down; the boost starts at the lowest step.
      if (renut::gpu::DynamicResolutionCanStepDown()) {
        renut::gpu::DynamicResolutionRequestStepDown();
        constexpr int64_t kHoldNs = 6000000000LL;  // one step-down window (5 s after a change) and a margin
        const int32_t lines = renut::gpu::DynamicResolutionLinesNow();
        if (held_since == 0 || lines != held_lines) {  // a step taken: the next window starts now
          held_since = now;
          held_lines = lines;
        }
        if (now - held_since < kHoldNs) {
          static int held_logged = 0;
          if (held_logged < 20) {
            ++held_logged;
            REXLOG_INFO("[LP3 clock] GPU boost held (load {:.1f}%): dynamic resolution at {} lines steps down first",
                        avg, lines);
          }
          return;
        }
        REXLOG_INFO("[LP3 clock] GPU boost after {:.1f} s held: dynamic resolution stayed at {} lines (load {:.1f}%)",
                    double(now - held_since) / 1e9, lines, avg);
      }
      held_since = 0;
    } else {
      const int64_t since = g_need_since.load(std::memory_order_relaxed);
      if (since == 0 || now - since < kNeedNs) return;
    }
    reads.Read();
    if (reads.gpu == 0 || reads.gpu + kTolHz >= want_hz) return;  // nothing to do at or above the ceiling
    if (reads.gpu < kGpuFloorHz) return;  // FastLoad's temporary rate: wait for the real base
    gg.base_hz = reads.gpu;
    gg.boost = true;
    gg.boost_since_ns = now;
    gg.last_need_ns = now;
    gg.last_read_ns = now;
    gg.acc.Reset();
    gg.others.clear();
    gg.all.clear();
    gg.dock = RexSwitchDockedEffective() != 0;
    gg.dock_known = true;
    const bool ok = SetGpu(want_hz);
    gg.set_mhz = want;
    g_gpu_active_pub.store(true);
    if (avg >= 0.0) {
      REXLOG_WARN("[LP3 clock] GPU boost on (load {:.1f}% at {} MHz for 1 s) -> {} MHz{}", avg, gg.base_hz / 1000000u, want,
                  ok ? "" : " (clkrst REFUSED)");
    } else {
      REXLOG_WARN("[LP3 clock] GPU boost on (no load measure; avg {:.1f} ms) -> GPU {} MHz (base {} MHz){}",
                  g_avg_ms.load(std::memory_order_relaxed), want, gg.base_hz / 1000000u, ok ? "" : " (clkrst REFUSED)");
    }
    return;
  }

  // BOOST
  const bool dock = RexSwitchDockedEffective() != 0;
  if (gg.dock_known && dock != gg.dock) {
    // Docked <-> handheld: the system sets its own GPU rate; the base is no longer valid. End without writing anything.
    gg.dock = dock;
    gg.boost = false;
    gg.acc.Reset();
    g_gpu_active_pub.store(false);
    REXLOG_WARN("[LP3 clock] GPU boost off (dock change after {:.1f} s)", double(now - gg.boost_since_ns) / 1e9);
    return;
  }
  bool end = false;
  double avg = -1.0, eq = -1.0;
  if (measured) {
    if (gg.acc.t >= kCheckNs) {
      avg = gg.acc.Avg();
      gg.acc.Reset();
      const double base_mhz = double(gg.base_hz) / 1e6;
      eq = base_mhz > 0.0 ? avg * double(want) / base_mhz : 0.0;
      end = eq < kLoadPct && g_low_since.load(std::memory_order_relaxed) == 0;
    }
  } else {
    if (g_need_since.load(std::memory_order_relaxed) != 0) gg.last_need_ns = now;
    end = now - gg.boost_since_ns >= kBoostMinNs && now - gg.last_need_ns >= kNoNeedNs;
  }
  if (end) {
    const bool ok = gg.base_hz != 0 ? SetGpu(gg.base_hz) : true;
    if (avg >= 0.0) {
      REXLOG_WARN("[LP3 clock] GPU boost off after {:.1f} s (load {:.1f}% at {} MHz = {:.0f}% at {} MHz) -> {} MHz{}",
                  double(now - gg.boost_since_ns) / 1e9, avg, want, eq, gg.base_hz / 1000000u, gg.base_hz / 1000000u,
                  ok ? "" : ", REFUSED");
    } else {
      REXLOG_WARN("[LP3 clock] GPU boost off after {:.1f} s (GPU -> {} MHz{})", double(now - gg.boost_since_ns) / 1e9,
                  gg.base_hz / 1000000u, ok ? "" : ", REFUSED");
    }
    gg.boost = false;
    gg.acc.Reset();
    g_gpu_active_pub.store(false);
    return;
  }
  if (now - gg.last_read_ns < kGpuCheckNs && gg.set_mhz == want) return;  // the GPU rate is read every 0.1 s
  gg.last_read_ns = now;
  reads.Read();
  if (reads.gpu == 0) return;
  if (gg.set_mhz != want) {  // the ceiling was changed in the menu while boosting
    if (gg.base_hz + kTolHz >= want_hz) {
      if (gg.base_hz != 0) SetGpu(gg.base_hz);
      gg.boost = false;
      gg.acc.Reset();
      g_gpu_active_pub.store(false);
      return;
    }
    SetGpu(want_hz);
    gg.set_mhz = want;
    return;
  }
  if (!Near(reads.gpu, want_hz)) {
    // Back to the base = the system / a tool reset it: set it again at once. Any other value = another tool.
    const bool system = Near(reads.gpu, gg.base_hz) || gap || reads.gpu < kGpuFloorHz;  // FastLoad: the system's
    gg.all.push_back(now);
    if (!system) gg.others.push_back(now);
    Prune(gg.all, now);
    Prune(gg.others, now);
    if (gg.others.size() >= kOthersToPause) {
      gg.paused = true;
      g_gpu_paused_pub.store(true);
      REXLOG_WARN("[LP3 clock] another clock tool (sys-clk / HorizonOC) is setting the GPU: GPU BOOST paused, it keeps its "
                  "clock");
      return;
    }
    g_resets_gpu.fetch_add(1, std::memory_order_relaxed);
    if (!SetGpu(want_hz)) REXLOG_WARN("[LP3 clock] GPU -> {} MHz: clkrst REFUSED the rate", want);
  }
}

// One tick of the worker. Holds g_lock while it works.
void Tick() {
  const int want = Normalize(REXCVAR_GET(lp3_cpu_boost_mhz));
  const int want_gpu = NormalizeGpu(REXCVAR_GET(lp3_gpu_boost_mhz));
  std::lock_guard<std::mutex> lock(g_lock);
  if (g_exit.load() || g_released.load()) return;  // released: nothing is read or set until the focus is back
  const int64_t now = NowNs();
  const bool gap = g.last_tick_ns != 0 && now - g.last_tick_ns > kGapNs;
  const int64_t dt_ns = g.last_tick_ns != 0 && !gap ? now - g.last_tick_ns : 0;
  g.last_tick_ns = now;

  // The loads are sampled every tick while their ceiling is on (the CPU one also keeps its last readings fresh).
  double cpu_load = want > 0 && !g.paused ? SampleCpuLoad(now) : -1.0;
  // A CPU reading covers every tick since the previous one: its weight is all that time.
  static int64_t cpu_dt_pending = 0;
  int64_t cpu_dt = 0;
  if (cpu_load >= 0.0) {
    cpu_dt = cpu_dt_pending + dt_ns;
    cpu_dt_pending = 0;
  } else {
    cpu_dt_pending = cpu_load < -1.5 && !gap ? cpu_dt_pending + dt_ns : 0;  // t92: -2 keeps the time for the next reading
  }
  const double gpu_load = want_gpu > 0 && !gg.paused ? SampleGpuLoad() : -1.0;
  if (g.boost) g.boost_acc_ns += dt_ns;
  if (gg.boost) gg.boost_acc_ns += dt_ns;

  Reads reads;
  TickCpu(want, now, cpu_dt, gap, reads, cpu_load);
  TickGpu(want_gpu, now, dt_ns, gap, reads, gpu_load);

  // 60 s counters of both boosts.
  if (want == 0 && want_gpu == 0) {
    g.window_start_ns = 0;
    g.boost_acc_ns = 0;
    gg.boost_acc_ns = 0;
    g.minute.Reset();
    gg.minute.Reset();
  } else {
    if (g.window_start_ns == 0) {
      g.window_start_ns = now;
      g.resets_cpu_start = g_resets_cpu.load();
      g.resets_gpu_start = g_resets_gpu.load();
    }
    if (now - g.window_start_ns >= kSummaryNs) {
      const double span = double(now - g.window_start_ns);
      REXLOG_WARN("[LP3 clock] CPU boost {:.0f} %, GPU boost {:.0f} % of the time; load busiest core {:.0f} %, GPU {:.0f} %; "
                  "re-sets CPU {} GPU {}",
                  100.0 * double(g.boost_acc_ns) / span, 100.0 * double(gg.boost_acc_ns) / span, g.minute.Avg(),
                  gg.minute.Avg(), g_resets_cpu.load() - g.resets_cpu_start, g_resets_gpu.load() - g.resets_gpu_start);
      g.window_start_ns = now;
      g.resets_cpu_start = g_resets_cpu.load();
      g.resets_gpu_start = g_resets_gpu.load();
      g.boost_acc_ns = 0;
      gg.boost_acc_ns = 0;
      g.minute.Reset();
      gg.minute.Reset();
    }
  }
}

void* Worker(void*) {
  StartSamplers();
  while (!g_exit.load()) {
    Tick();
    const bool active = (REXCVAR_GET(lp3_cpu_boost_mhz) > 0 && !g_paused_pub.load(std::memory_order_relaxed)) ||
                        (REXCVAR_GET(lp3_gpu_boost_mhz) > 0 && !g_gpu_paused_pub.load(std::memory_order_relaxed));
    const int64_t sleep_ns = g_active_pub.load(std::memory_order_relaxed)       ? kTickCpuBoostNs
                             : g_gpu_active_pub.load(std::memory_order_relaxed) ? kTickBoostNs
                             : active                                           ? kTickActiveNs
                                                                                : 1000000000LL;
    std::this_thread::sleep_for(std::chrono::nanoseconds(sleep_ns));
  }
  return nullptr;
}

// A detached background thread. On the Switch a pthread with pthread_detach (its result ignored): std::thread::detach
// throws ENOSYS on libnx (the t49 crash), and XMOW's pthread_detach has worked since 0.1.26. Returns 0 or the error.
int StartDetached(void* (*fn)(void*)) {
#if defined(__SWITCH__)
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, fn, nullptr);
  if (rc == 0) pthread_detach(thread);
  return rc;
#else
  try {
    std::thread([fn] { fn(nullptr); }).detach();
  } catch (...) {
    return -1;
  }
  return 0;
#endif
}

void AtExit() { Shutdown(); }

// ---- OFFICIAL GPU BOOST + BOOST WITH RAM 1600 (XMOW xmow_gpu_boost.cpp) ----
std::atomic<bool> g_factory_busy{false};  // an apply or a restore is running on its thread
bool g_factory_state = false;             // what ProbeFactory believes is applied (the game thread only)
bool g_ram_applied = false;               // lp3_factory_ram1600 at the time of the last apply

bool FactoryWanted() { return REXCVAR_GET(lp3_factory_boost) && REXCVAR_GET(banjo_gpu_boost); }

// true = the request was taken (or there was nothing to do); false = try again at the next ProbeFactory.
bool FactoryApply(bool on) {
  const bool dock = RexSwitchDockedEffective() != 0;
  if (!on) {
    // A request to turn it on is still being applied in the background: "off" now would find nothing to restore and the
    // thread would turn it on afterwards, stuck until restart. Return false so ProbeFactory tries again later.
    if (g_factory_busy.load()) return false;
    if (!RexSwitchApmActive()) return true;  // nothing to restore
    if (g_factory_busy.exchange(true)) return false;
    // Restore sleeps ~0.5 s and reads clkrst: keep it off the game's threads.
    const int rc_off = StartDetached([](void*) -> void* {
      if (RexSwitchApmRestore() == 1) {
        REXLOG_WARN("[LP3 gpu boost] off: previous profile restored");
      } else {
        REXLOG_WARN("[LP3 gpu boost] off, but apm REJECTED the previous profile (see [apm] in rex_stderr.log)");
      }
      g_factory_busy.store(false);
      return nullptr;
    });
    if (rc_off != 0) {
      REXLOG_WARN("[LP3 gpu boost] thread start failed ({}): boost not restored", rc_off);
      g_factory_busy.store(false);
      return false;
    }
    return true;
  }
  if (dock) {
    REXLOG_INFO("[LP3 gpu boost] ignored: console is docked (handheld only)");
    return false;
  }
  if (g_factory_busy.load()) return false;  // an apply or a restore is still running in the background
  if (RexSwitchApmActive()) return true;
  if (g_factory_busy.exchange(true)) return false;
  // Off the game's threads: RexSwitchApmApply waits for the clocks (up to a few seconds) and checks the memory clock did
  // not move; if it did, it falls back to the original profile (see switch_apm.cpp).
  RexSwitchApmAllowRam1600(REXCVAR_GET(lp3_factory_ram1600) ? 1 : 0);
  const int rc = StartDetached([](void*) -> void* {
    RexSwitchApmRequestGpuMhz(460);
    RexSwitchApmApply();
    REXLOG_WARN("[LP3 gpu boost] on: {}", RexSwitchApmActive() ? "GPU 460.8 MHz active"
                                                               : "not applied (see [apm] in rex_stderr.log: no safe profile)");
    if (!FactoryWanted() && RexSwitchApmActive()) {
      // Turned off from the menu while this was being applied.
      RexSwitchApmRestore();
      REXLOG_WARN("[LP3 gpu boost] turned off right after applying (asked during the apply): previous profile restored");
    }
    g_factory_busy.store(false);
    return nullptr;
  });
  if (rc != 0) {
    REXLOG_WARN("[LP3 gpu boost] thread start failed ({}): boost not applied", rc);
    g_factory_busy.store(false);
    return false;
  }
  return true;
}

// Every 30 Swaps (XMOW: gpu_boost::Sondear): docked it turns itself off, and returns on undocking; a RAM 1600 change while
// on restores now and applies again on the next cycle.
void ProbeFactory() {
  const bool dock = RexSwitchDockedEffective() != 0;
  const bool want = FactoryWanted() && !dock;
  const bool ram = REXCVAR_GET(lp3_factory_ram1600);
  if (want && g_factory_state && RexSwitchApmActive() && ram != g_ram_applied) {
    if (FactoryApply(false)) {
      REXLOG_WARN("[LP3 gpu boost] lp3_factory_ram1600 changed ({}): boost reapplied on the next cycle", ram);
      g_factory_state = false;
    }
    return;
  }
  if (want == g_factory_state) return;
  if (FactoryApply(want)) {
    g_factory_state = want;
    if (want) g_ram_applied = ram;
  }
}

// Every 30 Swaps (XMOW: cpu_clock::Sondear): starts the worker the first time a ceiling is on.
void ProbeWorker() {
  if (g_thread_started.load(std::memory_order_relaxed)) return;
  if (REXCVAR_GET(lp3_cpu_boost_mhz) <= 0 && REXCVAR_GET(lp3_gpu_boost_mhz) <= 0) return;
  if (g_thread_started.exchange(true)) return;
  if (!g_atexit.exchange(true)) std::atexit(AtExit);
  const int rc = StartDetached(Worker);
  if (rc != 0) {
    REXLOG_WARN("[LP3 clock] thread start failed ({}): CPU BOOST and GPU BOOST not active", rc);
    g_thread_started.store(false);
  }
}

// XMOW Fotograma: only atomics, no IPC, no locks, no allocation. Single writer (the game thread).
void Frame(float ms_frame) {
  if (REXCVAR_GET(lp3_cpu_boost_mhz) <= 0 && REXCVAR_GET(lp3_gpu_boost_mhz) <= 0) {
    if (g_need_since.load(std::memory_order_relaxed) != 0) g_need_since.store(0, std::memory_order_relaxed);
    if (g_low_since.load(std::memory_order_relaxed) != 0) g_low_since.store(0, std::memory_order_relaxed);
    g_avg_ms.store(0.0f, std::memory_order_relaxed);
    return;
  }
  if (!(ms_frame > 0.0f)) return;
  if (ms_frame > kMaxSampleMs) ms_frame = kMaxSampleMs;
  const float previous = g_avg_ms.load(std::memory_order_relaxed);
  const float avg = previous <= 0.0f ? ms_frame : previous + kAlpha * (ms_frame - previous);
  g_avg_ms.store(avg, std::memory_order_relaxed);
  if (avg > kLimitMs) {
    if (g_need_since.load(std::memory_order_relaxed) == 0) g_need_since.store(NowNs(), std::memory_order_relaxed);
  } else if (g_need_since.load(std::memory_order_relaxed) != 0) {
    g_need_since.store(0, std::memory_order_relaxed);
  }
  if (avg > kLowMs) {
    if (g_low_since.load(std::memory_order_relaxed) == 0) g_low_since.store(NowNs(), std::memory_order_relaxed);
  } else if (g_low_since.load(std::memory_order_relaxed) != 0) {
    g_low_since.store(0, std::memory_order_relaxed);
  }
}

}  // namespace

// Game thread, every Swap (XMOW gow2_gpu.cpp Swap: gpu_boost::Sondear at swap % 30 == 1, cpu_clock::Sondear at == 2, and
// Fotograma with the interval between two Swaps every frame).
void OnSwap() {
  static uint64_t swaps = 0;
  static Clk::time_point previous{};
  ++swaps;
  if (swaps % 30 == 1) ProbeFactory();
  if (swaps % 30 == 2) ProbeWorker();
  const Clk::time_point now = Clk::now();
  if (previous != Clk::time_point{}) Frame(float(std::chrono::duration<double, std::milli>(now - previous).count()));
  previous = now;
}

// The base CPU and GPU rates back (once; nothing when not set or paused). Holds g_lock.
void RestoreLocked(const char* when) {
  if (g.held && !g.paused && g.orig_hz != 0) {
    const bool ok = SetCpu(g.orig_hz);
    REXLOG_WARN("[LP3 clock] CPU -> {} MHz (restored {}{})", g.orig_hz / 1000000u, when, ok ? "" : ", REFUSED");
  }
  g.held = false;
  g.set_mhz = 0;
  g.boost = false;
  g.acc.Reset();  // lp3-nx (2026-12-10, like gears2-nx): a fresh load window after a restore
  gg.acc.Reset();
  g_active_pub.store(false);
  if (gg.boost && !gg.paused && gg.base_hz != 0) {
    const bool ok = SetGpu(gg.base_hz);
    REXLOG_WARN("[LP3 clock] GPU -> {} MHz (restored {}{})", gg.base_hz / 1000000u, when, ok ? "" : ", REFUSED");
  }
  gg.boost = false;
  g_gpu_active_pub.store(false);
}

// OnShutdown and the window's closing (XMOW Restaurar): the base rates back and the worker stopped.
void Shutdown() {
  std::lock_guard<std::mutex> lock(g_lock);
  g_exit.store(true);  // the worker does not set anything after this
  RestoreLocked("at exit");
}

// lp3-nx (2026-12-03): the game lost the focus (HOME, a system dialog): the process may be suspended or closed from
// there with no further call, and clkrst's rates are the console's, not the process's. The base rates come back now;
// the worker starts a boost again when the game is back and needs one.
void Release() {
  std::lock_guard<std::mutex> lock(g_lock);
  if (g_exit.load()) return;
  g_released.store(true);  // a tick before the suspension would see the old need and boost again
  g_need_since.store(0, std::memory_order_relaxed);
  RestoreLocked("on focus loss");
}

// The focus is back: the worker decides again, from a fresh need.
void Resume() {
  g_need_since.store(0, std::memory_order_relaxed);
  g_released.store(false);
}

bool CpuActive() { return g_active_pub.load(std::memory_order_relaxed); }
bool CpuPaused() { return g_paused_pub.load(std::memory_order_relaxed); }
bool GpuActive() { return g_gpu_active_pub.load(std::memory_order_relaxed); }
bool GpuPaused() { return g_gpu_paused_pub.load(std::memory_order_relaxed); }

}  // namespace lp3::clock
