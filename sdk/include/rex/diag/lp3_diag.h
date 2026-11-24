// lp3-nx (2026-11-24): the port's diagnostic notes, header only, in the pattern of the Budokai 3 and X-Men Origins
// Wolverine ports ([B3 fase], [XMOW sessao] ... lines that let a log be read without the console in hand).
//
// What it keeps, from the kernel's file calls and a few other milestones:
//   [LP3 io]    the files the game asked for and the VFS did not have, summed up per folder (a console log had dozens of
//               "[NtCreateFile] FAILED" lines for the _PTB / _LOC / .wmv variants of one movie), at most once every
//               two seconds, plus a total per folder in the capture
//   [LP3 video] every Bink file opened and the bytes read from it
//   [LP3 fase]  each milestone of the boot, once (first file, language, GPU call, audio client ...), with its time
// The app's capture (app/src/lp3_diag.h, the L3 + R3 chord) reads the same tables with SummaryText().
//
// Cheap: one mutex, taken only by the file calls that open or miss a file (and by the reads of a .bik).
#pragma once

#include <rex/logging.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>

namespace rex::lp3diag {

struct FolderStats {
  uint32_t opened = 0, missed = 0;  // in total
  uint32_t pending = 0;             // missed since the last summary line
  std::vector<std::string> samples; // the first names missed since the last summary line
};
struct VideoStats {
  double opened_s = 0;
  uint64_t reads = 0, bytes = 0;
  uint64_t printed_reads = 0;
};
struct State {
  std::mutex mutex;
  std::map<std::string, FolderStats> folders;
  std::map<std::string, VideoStats> videos;
  std::map<std::string, std::pair<uint32_t, uint32_t>> no_device;  // a path whose device is not mounted: tries, tries printed
  std::set<std::string> phase_names;
  std::vector<std::string> phases;  // "12.3 s name: detail", in order
  uint64_t opened_total = 0, missed_total = 0;
  double last_flush_s = 0;
  double last_io_s = 0;  // the last open or miss
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};
// The one State of the process. Out of line (defined in sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp): on the PC the kernel
// lives in rexruntime.dll, and an inline static here would be one copy in the DLL and another in the app.
State& S();

// Seconds since the process start (the first use of S()).
inline double UptimeS() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - S().start).count();
}

constexpr double kFlushEveryS = 2.0;

inline std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
  return out;
}
inline bool EndsWithNoCase(std::string_view text, std::string_view tail) {
  if (text.size() < tail.size()) return false;
  const size_t at = text.size() - tail.size();
  for (size_t i = 0; i < tail.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(text[at + i])) != std::tolower(static_cast<unsigned char>(tail[i])))
      return false;
  return true;
}
// "D:\LostPlanetGame\Movies\A.bik" -> folder "D:\LostPlanetGame\Movies", file "A.bik"; a name with no separator is a
// folder of its own (the device "UPDATE:\" stays as it is).
inline void Split(std::string_view path, std::string& folder, std::string& file) {
  // "D:\Game\" is the folder "D:\Game" (a device root such as "UPDATE:\" keeps its separator).
  while (path.size() > 1 && (path.back() == '\\' || path.back() == '/') &&
         path.find_last_of("\\/", path.size() - 2) != std::string_view::npos)
    path.remove_suffix(1);
  const size_t slash = path.find_last_of("\\/");
  if (slash == std::string_view::npos || slash + 1 >= path.size()) {
    folder = std::string(path);
    file.clear();
  } else {
    folder = std::string(path.substr(0, slash));
    file = std::string(path.substr(slash + 1));
  }
}

// ---- called with the mutex held --------------------------------------------------------------------------------

inline void FlushLocked(State& s) {
  s.last_flush_s = UptimeS();
  for (auto& [folder, f] : s.folders) {
    if (!f.pending) continue;
    std::string names;
    for (const std::string& n : f.samples) names += (names.empty() ? "" : ", ") + n;
    if (f.pending > f.samples.size()) names += ", ...";
    REXLOG_INFO("[LP3 io] not found in {}: {} since the last line ({} opened, {} not found in total); e.g. {}", folder,
                f.pending, f.opened, f.missed, names);
    f.pending = 0;
    f.samples.clear();
  }
  for (auto& [name, n] : s.no_device) {
    if (n.first > 1 && n.first != n.second) {
      REXLOG_INFO("[LP3 io] no device mounted for '{}': {} tries so far (the first one is logged in full)", name,
                  n.first);
      n.second = n.first;
    }
  }
  for (auto& [name, v] : s.videos) {
    if (v.reads == v.printed_reads) continue;
    REXLOG_INFO("[LP3 video] {}: {} reads, {:.2f} MB read so far (opened at {:.1f} s)", name, v.reads,
                double(v.bytes) / (1024.0 * 1024.0), v.opened_s);
    v.printed_reads = v.reads;
  }
}

inline void PhaseLocked(State& s, const std::string& name, const std::string& detail) {
  if (!s.phase_names.insert(name).second) return;
  FlushLocked(s);  // the misses that came before the milestone, in their place
  const double t = UptimeS();
  std::string line = fmt::format("{:.1f} s {}: {}", t, name, detail);
  REXLOG_INFO("[LP3 fase] {}", line);
  s.phases.push_back(std::move(line));
}

inline void MaybeFlushLocked(State& s) {
  if (UptimeS() - s.last_flush_s >= kFlushEveryS) FlushLocked(s);
}

// ---- the public calls ---------------------------------------------------------------------------------------------

// A milestone, logged once per name.
inline void Phase(const std::string& name, const std::string& detail) {
  State& s = S();
  std::lock_guard lock(s.mutex);
  PhaseLocked(s, name, detail);
}

// The pending summary lines, now (a capture, a milestone, the end).
inline void FlushIo() {
  State& s = S();
  std::lock_guard lock(s.mutex);
  FlushLocked(s);
}

// A file the game opened.
inline void NoteOpened(const std::string& path) {
  State& s = S();
  std::lock_guard lock(s.mutex);
  s.last_io_s = UptimeS();
  std::string folder, file;
  Split(path, folder, file);
  ++s.folders[folder].opened;
  if (s.opened_total++ == 0) PhaseLocked(s, "first-file", "the guest opened its first file: " + path);
  if (EndsWithNoCase(file, ".bik")) {
    VideoStats& v = s.videos[file];
    if (v.opened_s == 0) v.opened_s = UptimeS();
    REXLOG_INFO("[LP3 video] opened {} ({})", file, folder);
    PhaseLocked(s, "video", "first Bink movie opened: " + file);
  } else if (path.find("CookedXbox360") != std::string::npos) {
    PhaseLocked(s, "cooked", "first cooked package opened: " + path);
  }
  MaybeFlushLocked(s);
}

// A file the game asked for that the VFS does not have (any "not found" status).
inline void NoteMissing(const std::string& path) {
  State& s = S();
  std::lock_guard lock(s.mutex);
  s.last_io_s = UptimeS();
  std::string folder, file;
  Split(path, folder, file);
  FolderStats& f = s.folders[folder];
  ++f.missed;
  ++f.pending;
  ++s.missed_total;
  if (f.samples.size() < 4) f.samples.push_back(file.empty() ? "(the folder itself)" : file);
  MaybeFlushLocked(s);
}

// A read of an opened file; the path is the one the kernel logs (relative to the device). Only Bink files count.
inline void NoteRead(std::string_view path, uint64_t bytes) {
  if (!EndsWithNoCase(path, ".bik")) return;
  State& s = S();
  std::lock_guard lock(s.mutex);
  std::string folder, file;
  Split(path, folder, file);
  VideoStats& v = s.videos[file];
  if (v.opened_s == 0) v.opened_s = UptimeS();
  ++v.reads;
  v.bytes += bytes;
  MaybeFlushLocked(s);
}

// A path on a device that is not mounted ("UPDATE:\"): true the first time (log it in full), false after (counted).
inline bool FirstNoDevice(const std::string& path) {
  State& s = S();
  std::lock_guard lock(s.mutex);
  return ++s.no_device[path].first == 1;
}

// The tables as text, for the capture (io.txt): per folder the files opened and not found, the movies, the milestones.
inline std::string SummaryText() {
  State& s = S();
  std::lock_guard lock(s.mutex);
  std::string out = fmt::format("uptime {:.1f} s; files opened {}, not found {}\n\n", UptimeS(), s.opened_total,
                                s.missed_total);
  out += "folder | opened | not found\n";
  for (const auto& [folder, f] : s.folders) out += fmt::format("{} | {} | {}\n", folder, f.opened, f.missed);
  out += "\nBink movies (file | reads | MB read | opened at)\n";
  for (const auto& [name, v] : s.videos)
    out += fmt::format("{} | {} | {:.2f} | {:.1f} s\n", name, v.reads, double(v.bytes) / (1024.0 * 1024.0), v.opened_s);
  out += "\nPaths on a device that is not mounted (path | tries)\n";
  for (const auto& [name, n] : s.no_device) out += fmt::format("{} | {}\n", name, n.first);
  out += "\nMilestones\n";
  for (const std::string& p : s.phases) out += p + "\n";
  return out;
}

// Counters for the heartbeat: files opened, files not found, seconds since the last open or miss.
inline void Counters(uint64_t& opened, uint64_t& missed, double& idle_s) {
  State& s = S();
  std::lock_guard lock(s.mutex);
  opened = s.opened_total;
  missed = s.missed_total;
  idle_s = UptimeS() - s.last_io_s;
}

// The last milestone's line ("12.3 s video: ..."), or empty.
inline std::string LastPhase() {
  State& s = S();
  std::lock_guard lock(s.mutex);
  return s.phases.empty() ? std::string() : s.phases.back();
}

}  // namespace rex::lp3diag
