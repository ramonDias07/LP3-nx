// lp3-nx: link stubs for a build without Renut's renderer (BANJO_RENUT_RENDERER=OFF, the PC bench with the emulated
// GPU). display_sync.cpp and perf/frame_stats.cpp are part of the Renut GPU target and pull its headers; the frame
// limiter in katamari_keys.cpp and the profiler still call into them. With no Renut renderer there is nothing to
// pace or count: every call is a no-op and the limiter's own sleep stays.
#include <cstdint>

namespace banjo::display_sync {
bool TakeHold() { return false; }
void WaitForFrameStart() {}
void Start() {}
uint64_t NextRelease(uint64_t now, uint64_t, uint64_t, bool* anchored) {
  if (anchored) *anchored = false;
  return now;
}
void NoteRelease(uint64_t, bool) {}
bool QueueDrainOn() { return false; }
bool FramePacingOn() { return false; }
}  // namespace banjo::display_sync

namespace renut::frame_stats {
void OnGameThreadWait(double, int) {}
}  // namespace renut::frame_stats

namespace renut::gpu {
void Lp3RequestDrawLogBurst() {}  // lp3-nx (2026-11-26): lp3_diag.h's L3+R3 draw-log burst (render/draw.cpp)
}  // namespace renut::gpu
