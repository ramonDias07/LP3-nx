// banjo-nx (2026-10-17): Renut's renderer on plume's deko3d back end (renut_gpu_backend = "deko3d",
// docs/deko3d-renderer.md). The game shaders' GLSL package in the NRO (tools/deko3d_shader_package.py) and the DKSH
// cache of compiled variants on the SD card.
#pragma once

#include <cstddef>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace plume {
struct RenderDevice;
struct RenderShader;
}  // namespace plume
struct ShaderCacheEntry;
struct ShaderVertexInput;
struct ShaderLiteral;

namespace banjo::renut_gpu::deko3d {

// Whether there are game shaders: the installer's package next to the NRO (deko3d_glsl.bin, made from the player's
// files by banjo-nx-installer) or the NRO's own (Switch builds made with one).
bool PackageAvailable();

// banjo-nx (2026-10-22): the shader table (shader_cache.h) of the shaders in the installer's package, offsets into
// inputs and literals; false without one. Renut's FindShaderEntry merges it with the NRO's own table.
bool InstalledShaderTable(std::vector<ShaderCacheEntry> &entries, std::vector<ShaderVertexInput> &inputs,
                          std::vector<ShaderLiteral> &literals);

// The deko3d shader (plume::Deko3DShaderBlob) of a game shader by its container hash, or null (logged once).
std::unique_ptr<plume::RenderShader> CreateGameShader(plume::RenderDevice *device, uint64_t hash);

// The boolean specialization constants (ids 1000..1255) a game shader has, as ShaderBoolSpecMask gives them.
bool BoolSpecMask(uint64_t hash, uint32_t mask[8]);

// The DKSH cache next to the NRO (deko3d_shaders.bin): what it holds is read at start; variants the console compiles
// are added to it (written by Save, and by a periodic save while the game runs). Installed into plume before the
// device is made.
void InstallShaderCache();
void SaveShaderCache();

// S4ep2-XBLA-nx (github.com/FurryLilManChild/S4ep2-XBLA-nx, GPL-3.0, 0.5.0; its ca03ac30 "Shaders prepared before the
// game"): with s4ep2_prepare_shaders_list naming a file next to the NRO (tools/deko3d_variant_cache.py --export-variants:
// "<vs|ps>_<HASH> <id>=<value>,..."), every variant it lists is made ready before the game draws: read from the DKSH
// cache, or compiled now when the cache lacks it (saved there for the next start). Called once, from
// Direct3D_CreateDevice (the game's thread, before its first draw); blocks that thread; the progress is in ShaderPrep()
// for the screen that shows it (app/src/shader_prep_screen.cpp). Nothing with the key empty, without the file, or off
// deko3d. Switch builds only (this file).
struct ShaderPrepProgress {
  std::atomic<bool> active{false};
  std::atomic<uint32_t> done{0}, total{0}, compiled{0}, failed{0};
};
ShaderPrepProgress &ShaderPrep();
void PrepareListedVariants();

// One line for the renderer's report: compiles, cache hits, memory.
std::string Report();
// lp3-nx (2026-11-26, docs/diag/stalls-t20.md 5.2): the DKSH cache's file lock, syncs and index lock waits since the
// last call (then reset), for the same 10 s report; empty when there was no cache I/O.
std::string CacheIoReport();
// lp3-nx (2026-11-28, shader notice; lp3_overlay.h): the uam compiles queued or running now (a draw's, the
// prebuild's and the background ones; cache reads not counted). Any thread, one relaxed load; 0 without deko3d.
int CompilesInFlight();
// lp3-nx (2026-11-28, t38): the same for the render thread's own pipeline builds (GetPipelineSlow, a build made on the
// spot): NoteRenderBuild(true) before, (false) after; RenderBuildsInFlight is the number running now, RenderBuildsDone
// the number finished so far. Any thread, relaxed atomics; 0 without deko3d.
void NoteRenderBuild(bool begin);
int RenderBuildsInFlight();
uint64_t RenderBuildsDone();

// ---- lp3-nx (2026-11-27, shader_pak): every game shader on demand from shaders_all.pak beside the NRO
// (lp3_shader_pak.cpp, tools/lp3_shader_pak.py, docs/diag/shader-pak.md). The NRO's table and GLSL stay the fast path.
// Opens the package (once; nothing without one or with lp3_renut_shader_pak off) and moves the active vertex input and
// literal arrays (*inputs, *literals, as far as 'entries' reach into them) into arrays with room for the package
// shaders', which become the active ones. Renut's shader table calls it once, before it gives out any entry.
void PakAdoptArrays(const ShaderCacheEntry *entries, size_t count, const ShaderVertexInput **inputs,
                    const ShaderLiteral **literals);
// The entry of a shader the NRO's table lacks: read from the package the first time (one card read, on the calling
// thread), then kept for the run. Null when it is not in the package, cannot be read, or there is no room.
const ShaderCacheEntry *PakFindEntry(uint64_t hash);
// A loaded package shader's GLSL and stage: true when the package has it loaded ('text' empty if it did not unpack).
// Unpacked from the compressed text kept in memory; one card read if that was dropped (lp3_renut_shader_pak_cache_kb).
bool PakGlsl(uint64_t hash, uint32_t &stage, std::string &text);
// A loaded package shader's boolean specialization constants (as BoolSpecMask); false when not loaded.
bool PakBoolSpecMask(uint64_t hash, uint32_t mask[8]);
// The renderer's 10 s line: loads, card reads, unpacks and misses since the last call; empty when nothing happened.
std::string PakReport();

// sasrt-nx (2026-11-08, sasrt_deko3d_diag_trace; the second GPU round): at each scan-out; with the key, every 600th
// frame's command stream is recorded (plume::Deko3DTraceToken) and logged at the next scan-out.
void TraceFrameBoundary();

}  // namespace banjo::renut_gpu::deko3d
