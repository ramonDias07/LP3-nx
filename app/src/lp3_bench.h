// lp3-nx (2026-11-28, bench): the in-game A/B bench, API (docs/diag/bench-recipe.md). The engine is
// lp3_bench_impl.h, included once at the end of renut_engine/gpu/banjo_renut_tuning.cpp (no new .cpp, no CMake change).
#pragma once
#include <cstdint>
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
}
// lp3-nx (2026-11-29, t49): the on-demand clock boost (lp3_bench_impl.h, end of the file; the XMOW 0.1.35d design).
// lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): XMOW's xmow_cpu_clock / xmow_gpu_boost API.
namespace lp3::clock {
void OnSwap();    // game thread, every Swap: the demand average every frame; OFFICIAL GPU BOOST and the worker every 30
void Shutdown();  // OnShutdown / the window's closing: the base CPU and GPU rates back, the worker stopped
void Release();   // focus lost (HOME): the base rates back; the worker sets nothing until Resume
void Resume();    // focus back
bool CpuActive();  // the CPU is held at its boost ceiling now (the menu shows "(ACTIVE)")
bool CpuPaused();  // another clock tool sets the CPU: CPU BOOST paused until its row changes
bool GpuActive();
bool GpuPaused();
}
