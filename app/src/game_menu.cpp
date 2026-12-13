// blur-nx (2026-11-18): the game menu (game_menu.h).
#include "game_menu.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/string.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_icon_cache.h>

#include "game_menu_fonts.h"
#include "game_menu_text.h"  // blur-nx (2026-11-18): the menu's text in the Xbox 360's twelve languages

#include <rex/system/flags.h>              // rex::system::EffectiveLanguage
#include <rex/system/util/xdbf_utils.h>    // the game's own languages (its XDBF)  // blur-nx (2026-11-18): Dear ImGui's misc/fonts, embedded by CMake (app/CMakeLists.txt)

#if REX_PLATFORM_SWITCH
#include <rex/input/switch/switch_input_driver.h>  // rex::input::nx::RebuildButtonMaps

// libnx's shared font service (switch.h is not included: its types clash with the SDK's). pl.h's PlFontData.
extern "C" {
struct BlurPlFontData {
  uint32_t type, offset, size;
  void* address;
};
uint32_t plInitialize(int service_type);
uint32_t plGetSharedFontByType(BlurPlFontData* font, int shared_font_type);
int RexSwitchApplyFourCoreMode(int on);  // threading_switch.cpp: the forwarder's NPDM written or removed
}
#endif

// lp3-nx t73: the Switch's keyboard applet (sdk/src/kernel/xam/xam_ui_switch.cpp, XamShowKeyboardUI's), for the
// GAMERTAG row. Off the Switch it answers kUnavailable.
namespace rex::kernel::xam {
enum class SwitchKeyboardResult { kAccepted, kCancelled, kUnavailable };
SwitchKeyboardResult ShowSwitchKeyboard(const std::u16string& title, const std::u16string& description,
                                        const std::u16string& default_text, uint32_t flags, uint32_t max_chars,
                                        std::u16string& out_text);
}  // namespace rex::kernel::xam
namespace rex::kernel::xam::netplay {
uint64_t OnlineXuid();  // xlive_api.cpp: this console's online XUID (0009...), made once, kept in the SD
}  // namespace rex::kernel::xam::netplay

// blur-nx (2026-11-18): the menu's colour and font, both at once (the font: the atlas made again between frames).
REXCVAR_DEFINE_STRING(menu_color, "Green", "UI",
                      "The game menu's colour: Green, Yellow, Red, Blue, Purple, Pink, Orange, White or Rainbow");
REXCVAR_DEFINE_STRING(menu_font, "System", "UI",
                      "The game menu's font: System (the console's own), Pixel (the debug overlay's ProggyTiny), "
                      "Roboto, Karla or Cousine. The menu changes it at once (the ImGui drawer's RequestFontRebuild)");
// Port 180 (the user, 2026-11-18: the black background's opacity as an option, in the toml and in the menu under the
// font and the colour): the window's black, read at every frame.
REXCVAR_DEFINE_INT32(menu_background_opacity, 80, "UI",
                     "The game menu's black background, in percent opaque: 0 (the game shows through) to 100; 80 by "
                     "default (the user's choice; the menu's first look was 97). The menu changes it at once");

// lp3-nx (2026-11-28, the user: an FPS counter turned on and off from the quick menu; lp3_overlay.h draws it).
REXCVAR_DEFINE_BOOL(lp3_show_fps, false, "LP3/Overlay",
                    "A small counter in a corner while playing: the game's frames per second and the GPU's time per "
                    "frame, updated twice a second. The quick menu's Settings tab turns it on and off");
REXCVAR_DEFINE_INT32(lp3_overlay_corner, 0, "LP3/Overlay",
                     "The corner of the FPS counter and of the bench's progress: 0 top-left, 1 top-right, 2 bottom-left, "
                     "3 bottom-right")
    .range(0, 3);

// lp3-nx (2026-11-28, shader notice; the user: a notice on screen while the game compiles shaders it did not know; lp3_overlay.h).
REXCVAR_DEFINE_BOOL(lp3_shader_notice, true, "LP3/Overlay",
                    "A line in the overlay's corner while the game compiles shaders it did not have yet (each one can "
                    "hold the game 100-150 ms): how many are left, then DONE for 3 s. Apart from the FPS counter; the "
                    "quick menu's Settings tab turns it on and off");

// blur_keys.cpp: the frame cap from the next frame, and the one in force.
void BlurSetFrameCapLive(int fps);
int BlurFrameCapNow();

namespace blur {

// banjo-nx (2026-11-19): a game's own Settings rows (game_menu.h, SetGameMenuRows).
static GameMenuRowsHook g_game_rows = nullptr;
void SetGameMenuRows(GameMenuRowsHook hook) { g_game_rows = hook; }

namespace {

// ---- Fonts ----------------------------------------------------------------------------------------------------------

ImFont* g_font_small = nullptr;       // for a 720-line display
ImFont* g_font_large = nullptr;       // for a 1080-line one
ImFont* g_font_small_text = nullptr;  // their smaller text (help, descriptions, the footer): baked at its own size, as
ImFont* g_font_large_text = nullptr;  // the Switch's drawer has a fixed atlas (another size would be scaled, blurred)

// Only a font of this context's atlas (the PC draws the app's dialogs with Renut's own ImGui context).
ImFont* InAtlas(const ImGuiIO& io, ImFont* font) {
  return font && io.Fonts && io.Fonts->Fonts.contains(font) ? font : nullptr;
}
ImFont* MenuFont(const ImGuiIO& io) { return InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large : g_font_small); }
// The sizes the fonts are drawn at (the bakes' own, but for Japanese and Chinese, baked at the 720-line sizes only).
float g_size_main[2] = {22.0f, 33.0f};
float g_size_text[2] = {18.0f, 27.0f};
bool g_cjk_sizes_once = false;
float MenuFontSize(const ImGuiIO& io) { return g_size_main[io.DisplaySize.y > 900.0f ? 1 : 0]; }

// The smaller text's font and size this frame (OnDraw sets them): its own font, else the current one at 0.8.
ImFont* g_text_font = nullptr;
float g_text_size = 0.0f;
void PickTextFont(const ImGuiIO& io) {
  ImFont* own = InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large_text : g_font_small_text);
  g_text_font = own ? own : ImGui::GetFont();
  g_text_size = own ? g_size_text[io.DisplaySize.y > 900.0f ? 1 : 0] : ImGui::GetFontSize() * 0.8f;
}
ImVec2 TextSize(const char* text, float wrap = 0.0f) {
  return g_text_font->CalcTextSizeA(g_text_size, FLT_MAX, wrap, text);
}

// ---- The menu's language ----

int g_lang = 0;  // kMenuTextTable's row in use

const char* Tr(int id) {
  const char* s = kMenuTextTable[g_lang][id];
  return s ? s : kMenuTextTable[0][id];
}
std::string TrS(int id, const char* a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrD(int id, int a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrSD(int id, const char* a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}
std::string TrDD(int id, int a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}

// XLanguage (1 English ... 12 Russian) to the table's row.
int RowOfXLanguage(uint32_t x) {
  static const int kRows[] = {0, 0, 8, 2, 1, 4, 3, 9, 11, 7, 10, 5, 6};
  return x < std::size(kRows) ? kRows[x] : 0;
}

// The Switch button names the file writes, as the menu shows them.
std::string ButtonName(const std::string& raw) {
  if (raw == "PLUS") return "+";
  if (raw == "MINUS") return "-";
  if (raw == "LSTICK") return Tr(C_LSTICK);
  if (raw == "RSTICK") return Tr(C_RSTICK);
  if (raw == "UP") return Tr(C_DPAD_UP);
  if (raw == "DOWN") return Tr(C_DPAD_DOWN);
  if (raw == "LEFT") return Tr(C_DPAD_LEFT);
  if (raw == "RIGHT") return Tr(C_DPAD_RIGHT);
  if (raw == "NONE") return Tr(C_NONE);
  return raw;
}

// ---- Colours: green and black ---------------------------------------------------------------------------------------

const ImVec4 kBlack(0.012f, 0.020f, 0.014f, 0.97f);
const ImVec4 kText(0.880f, 1.000f, 0.900f, 1.00f);
const ImVec4 kTextDim(0.500f, 0.660f, 0.540f, 1.00f);
const ImVec4 kWarn(1.000f, 0.720f, 0.180f, 1.00f);  // the four-core option's warning, and its Off

// blur-nx (2026-11-18, the user: "add a colour change option for the menu UI yellow, red, green, blue, purple, pink,
// orange, white, and rainbow ... the current green should be default"): menu_color. The accent and its shades, set at
// every frame (Rainbow turns through the hues every 12 s); Green is the first menu's colours exactly.
ImVec4 kAccent(0.200f, 0.930f, 0.420f, 1.00f);
ImVec4 kAccentDim(0.090f, 0.420f, 0.190f, 1.00f);
ImVec4 kAccentDark(0.050f, 0.230f, 0.105f, 1.00f);
ImVec4 kPanel(0.030f, 0.060f, 0.038f, 1.00f);
ImVec4 kPending(0.780f, 0.960f, 0.350f, 1.00f);  // a * setting's value for the next start
bool g_rainbow = false;
float g_rainbow_hue = 0.0f;

ImVec4 Hue(float h, float s = 0.72f, float v = 0.97f) {
  ImVec4 c(0, 0, 0, 1);
  ImGui::ColorConvertHSVtoRGB(h - std::floor(h), s, v, c.x, c.y, c.z);
  return c;
}

void SetTheme(const std::string& name, double time) {
  struct Named {
    const char* name;
    float r, g, b;
  };
  static const Named kNamed[] = {
      {"Yellow", 0.98f, 0.86f, 0.20f}, {"Red", 0.96f, 0.27f, 0.25f},    {"Blue", 0.27f, 0.56f, 1.00f},
      {"Purple", 0.67f, 0.42f, 1.00f}, {"Pink", 1.00f, 0.44f, 0.76f},   {"Orange", 1.00f, 0.58f, 0.17f},
      {"White", 0.93f, 0.93f, 0.93f},
  };
  g_rainbow = rex::string::compare_case(name.c_str(), "Rainbow") == 0;
  ImVec4 a(0.200f, 0.930f, 0.420f, 1.0f);
  bool green = !g_rainbow;
  if (g_rainbow) {
    g_rainbow_hue = float(std::fmod(time / 12.0, 1.0));
    a = Hue(g_rainbow_hue);
  } else {
    for (const Named& n : kNamed)
      if (rex::string::compare_case(name.c_str(), n.name) == 0) {
        a = ImVec4(n.r, n.g, n.b, 1.0f);
        green = false;
      }
  }
  if (green) {  // the default: the first menu's own colours
    kAccent = ImVec4(0.200f, 0.930f, 0.420f, 1.00f);
    kAccentDim = ImVec4(0.090f, 0.420f, 0.190f, 1.00f);
    kAccentDark = ImVec4(0.050f, 0.230f, 0.105f, 1.00f);
    kPanel = ImVec4(0.030f, 0.060f, 0.038f, 1.00f);
    kPending = ImVec4(0.780f, 0.960f, 0.350f, 1.00f);
    return;
  }
  auto scale = [&](float f, float base) { return ImVec4(a.x * f + base, a.y * f + base, a.z * f + base, 1.0f); };
  kAccent = a;
  kAccentDim = scale(0.45f, 0.0f);
  kAccentDark = scale(0.24f, 0.0f);
  kPanel = scale(0.06f, 0.015f);
  kPending = ImVec4(a.x * 0.5f + 0.5f, a.y * 0.5f + 0.5f, a.z * 0.5f + 0.38f, 1.0f);  // lighter
}

ImU32 U32(const ImVec4& c, float alpha = 1.0f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

// Port 180: the window's black at menu_background_opacity (0-100 %; 80 by default, kBlack's own alpha was 0.97).
ImVec4 BackgroundBlack() {
  const int percent = std::clamp(int(REXCVAR_GET(menu_background_opacity)), 0, 100);
  return ImVec4(kBlack.x, kBlack.y, kBlack.z, float(percent) / 100.0f);
}

// ---- The player's file, key by key ----------------------------------------------------------------------------------

struct FileEdit {
  std::string key;
  bool remove = false;
  std::string toml;
};

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t");
  size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool LineIsKey(const std::string& line, const std::string& key) {
  const std::string t = Trim(line);
  if (t.size() <= key.size() || t.compare(0, key.size(), key) != 0)
    return false;
  size_t i = key.size();
  while (i < t.size() && (t[i] == ' ' || t[i] == '\t'))
    ++i;
  return i < t.size() && t[i] == '=';
}

bool IsTableLine(const std::string& line, std::string* name) {
  const std::string t = Trim(line);
  if (t.size() < 3 || t.front() != '[' || t.back() != ']')
    return false;
  if (name)
    *name = t.substr(1, t.size() - 2);
  return true;
}

// Each key set (its line replaced, or added at the end of its part) or removed; the rest of the file as it was. A map key
// (input_p1_a) goes in its table ([input_p1] a = ...) when the file has that table, as the shipped files did.
bool UpdateConfigFile(const std::filesystem::path& path, const std::vector<FileEdit>& edits) {
  std::string text;
  {
    // lp3-nx (2026-12-03): a file that is there and cannot be read is left alone (it was written again with the edited
    // keys only, the rest of the user's settings lost).
    std::error_code exists_ec;
    bool exists = std::filesystem::exists(path, exists_ec);
    if (exists_ec) {  // the card did not answer: not "there is no file"
      REXLOG_ERROR("game menu: {} could not be looked at ({}): nothing is saved", path.string(), exists_ec.message());
      return false;
    }
    // A save whose two renames both failed left the user's file as .bak only: it comes back before anything else, and
    // nothing is written while it cannot (the write below would hold the edited keys alone and then drop the .bak).
    std::filesystem::path left_backup = path;
    left_backup += ".bak";
    if (!exists && std::filesystem::exists(left_backup, exists_ec)) {
      std::error_code back_ec;
      std::filesystem::rename(left_backup, path, back_ec);
      if (back_ec) {
        REXLOG_ERROR("game menu: {} could not be put back as {}: nothing is saved", left_backup.string(), path.string());
        return false;
      }
      exists = true;
    }
    std::ifstream in(path, std::ios::binary);
    if (in)
      text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    std::error_code size_ec;
    const auto size_on_card = exists ? std::filesystem::file_size(path, size_ec) : 0;
    if (exists && (!in || in.bad() || size_ec || size_on_card != text.size())) {
      REXLOG_ERROR("game menu: {} could not be read whole: nothing is saved", path.string());
      return false;
    }
  }
  const bool crlf = text.find("\r\n") != std::string::npos;
  std::vector<std::string> lines;
  {
    size_t start = 0;
    while (start < text.size()) {
      size_t end = text.find('\n', start);
      if (end == std::string::npos)
        end = text.size();
      std::string line = text.substr(start, end - start);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      lines.push_back(std::move(line));
      start = end + 1;
    }
  }
  for (const FileEdit& e : edits) {
    std::string table, sub = e.key;
    if (e.key.rfind("input_p", 0) == 0 && e.key.size() > 9 && e.key[8] == '_') {
      const std::string want = e.key.substr(0, 8);
      for (const std::string& l : lines) {
        std::string name;
        if (IsTableLine(l, &name) && name == want) {
          table = want;
          sub = e.key.substr(9);
          break;
        }
      }
    }
    // The part: the top (before the first table), or the table's lines.
    size_t begin = 0, end = lines.size();
    if (table.empty()) {
      for (size_t i = 0; i < lines.size(); ++i)
        if (IsTableLine(lines[i], nullptr)) {
          end = i;
          break;
        }
    } else {
      for (size_t i = 0; i < lines.size(); ++i) {
        std::string name;
        if (IsTableLine(lines[i], &name) && name == table) {
          begin = i + 1;
          end = lines.size();
          for (size_t j = begin; j < lines.size(); ++j)
            if (IsTableLine(lines[j], nullptr)) {
              end = j;
              break;
            }
          break;
        }
      }
    }
    bool found = false;
    for (size_t i = begin; i < end; ++i) {
      if (!LineIsKey(lines[i], sub))
        continue;
      found = true;
      if (e.remove)
        lines.erase(lines.begin() + long(i));
      else
        lines[i] = sub + " = " + e.toml;
      break;
    }
    if (!found && !e.remove) {
      size_t at = end;
      while (at > begin && Trim(lines[at - 1]).empty())
        --at;
      lines.insert(lines.begin() + long(at), sub + " = " + e.toml);
    }
  }
  std::string out;
  for (const std::string& l : lines) {
    out += l;
    out += crlf ? "\r\n" : "\n";
  }
  // lp3-nx (2026-12-03): the file is never away without a whole copy of it on the card. The new text is written, closed
  // and its size read back before the old file moves to .bak; a full card or a failed write leaves the old file as it
  // was. The Switch's file system renames onto no existing file, so the old one steps aside first; were the game closed
  // between the two renames, the start puts the .bak back (RexApp, before the config is loaded).
  std::filesystem::path temporary = path, backup = path;
  temporary += ".tmp";
  backup += ".bak";
  std::error_code ec;
  {
    std::ofstream o(temporary, std::ios::binary | std::ios::trunc);
    if (!o)
      return false;
    o.write(out.data(), std::streamsize(out.size()));
    o.flush();
    const bool written = o.good();
    o.close();
    if (!written || o.fail() || std::filesystem::file_size(temporary, ec) != out.size() || ec) {
      ec.clear();
      std::filesystem::remove(temporary, ec);
      REXLOG_ERROR("game menu: {} could not be written (is the card full?): the settings file is unchanged",
                   temporary.string());
      return false;
    }
  }
  std::filesystem::remove(backup, ec);
  ec.clear();
  const bool had_file = std::filesystem::exists(path, ec);
  ec.clear();
  if (had_file) {
    std::filesystem::rename(path, backup, ec);
    if (ec) {
      std::error_code ignored;
      std::filesystem::remove(temporary, ignored);
      return false;
    }
  }
  std::filesystem::rename(temporary, path, ec);
  if (ec) {
    std::error_code back;
    if (had_file)
      std::filesystem::rename(backup, path, back);
    std::filesystem::remove(temporary, back);
    return false;
  }
  std::filesystem::remove(backup, ec);
  return true;
}

// ---- The settings ---------------------------------------------------------------------------------------------------

using Setting = GameMenuDialog::Setting;
using Choice = GameMenuDialog::Choice;

Choice C(std::string label, std::string raw, std::string toml) { return {std::move(label), std::move(raw), std::move(toml)}; }
Choice Q(std::string label, std::string raw) {  // a string key: quoted in the file
  std::string toml = "\"" + raw + "\"";
  return {std::move(label), std::move(raw), std::move(toml)};
}
// lp3-nx (2026-11-29, t50): ON / OFF in English in every menu language (the user: the "Sim/Nao" of the Dragon Ball menu
// draft's Portuguese row is not wanted next to the English labels).
constexpr const char* kOn = "ON";
constexpr const char* kOff = "OFF";
std::vector<Choice> OnOff() { return {C(kOn, "true", "true"), C(kOff, "false", "false")}; }

// lp3-nx (2026-12-02, the user: "RESTORE DEFAULTS / FACTORY SETTINGS in the release", as XMOW's gow2_menu.cpp): two rows at
// the end of the Settings tab, each run by A twice. RESTORE DEFAULTS puts every row of the menu (and the controls) back to
// the user's own config: the value kUserDefaults gives (the release's lp3.toml, the config the user plays with), else the
// port's compiled default. FACTORY SETTINGS puts them back to the port's compiled defaults. The rows and the "#reset" of
// the controls tabs are actions (IsAction): no value of the file.
constexpr const char* kRestoreKey = "#restore";
constexpr const char* kFactoryKey = "#factory";
struct UserDefault {
  const char* key;
  const char* raw;
};
constexpr UserDefault kUserDefaults[] = {
    {"banjo_renut_render_height_handheld", "540"}, {"banjo_renut_dynamic_resolution_handheld", "false"},
    {"banjo_renut_render_height_docked", "1080"}, {"banjo_renut_dynamic_resolution_docked", "false"}, {"banjo_renut_smaa", "false"},
    {"input_xbox_layout", "false"},
    {"frame_cap", "30"}, {"lp3_show_fps", "true"}, {"lp3_cpu_boost_mhz", "1428"}, {"lp3_gpu_boost_mhz", "614"},
    {"banjo_deko3d_compile_wait_boost", "false"},
    {"lp3_ue3_downsample_translucency", "-1"},  // lp3-nx (2026-12-10, t88): LOW-RES PARTICLES off = clean smoke
};
const char* UserDefaultOf(const std::string& key) {
  for (const UserDefault& u : kUserDefaults)
    if (key == u.key)
      return u.raw;
  return nullptr;
}
// lp3-nx (2026-12-02, the user: "in X-Men and Dragon Ball this needed no build"), as XMOW 0.1.39's CargarPadrao: the
// RESTORE DEFAULTS values from lp3_padrao.toml beside lp3.toml, read at each restore: `key = value` lines before the first
// [table], strings quoted, "#" starts a comment. A key it lists wins over kUserDefaults; no file: kUserDefaults. A change
// of the file needs no rebuild and no restart.
std::string TrimPadrao(std::string_view v) {
  const size_t a = v.find_first_not_of(" \t\r\n");
  if (a == std::string_view::npos)
    return {};
  const size_t b = v.find_last_not_of(" \t\r\n");
  return std::string(v.substr(a, b - a + 1));
}
std::map<std::string, std::string> ReadPadrao(const std::filesystem::path& path) {
  std::map<std::string, std::string> out;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    REXLOG_INFO("game menu: no {}: RESTORE DEFAULTS uses the compiled-in defaults", path.string());
    return out;
  }
  std::string line;
  while (std::getline(in, line)) {
    const std::string t = TrimPadrao(line);
    if (t.empty() || t[0] == '#')
      continue;
    if (t[0] == '[')
      break;
    const size_t eq = t.find('=');
    if (eq == std::string::npos)
      continue;
    const std::string key = TrimPadrao(std::string_view(t).substr(0, eq));
    std::string value = TrimPadrao(std::string_view(t).substr(eq + 1));
    if (!value.empty() && value[0] == '"') {
      std::string text;
      for (size_t i = 1; i < value.size() && value[i] != '"'; ++i) {
        if (value[i] == '\\' && i + 1 < value.size())
          ++i;
        text += value[i];
      }
      value = text;
    } else if (const size_t hash = value.find('#'); hash != std::string::npos) {
      value = TrimPadrao(std::string_view(value).substr(0, hash));
    }
    out[key] = value;
  }
  REXLOG_INFO("game menu: {}: {} key(s) for RESTORE DEFAULTS", path.string(), out.size());
  return out;
}
bool IsAction(const GameMenuDialog::Setting& s) { return !s.key.empty() && s.key[0] == '#'; }

// lp3-nx t73: the gamertag row (user_gamertag, sdk user_profile.cpp): A opens the keyboard; its one choice is the
// tag. Xenia's rule (profile_manager.cc IsGamertagValid): 1-15 characters, a letter first, then letters and digits,
// single spaces between words.
constexpr const char* kGamertagKey = "user_gamertag";
constexpr const char* kXuidKey = "#xuid";  // the PROFILE tab's online XUID line (shown only)
// lp3-nx t84: online over the internet (sdk xlive_api.cpp / upnp.cpp): on/off, the server (typed on the keyboard, as
// the gamertag) and the router forwarding. Xenia Canary Netplay's public server is the default.
constexpr const char* kOnlineKey = "netplay_online";
constexpr const char* kServerKey = "netplay_api_address";
constexpr const char* kUpnpKey = "netplay_upnp";
bool IsTextKey(const std::string& k) { return k == kGamertagKey || k == kServerKey; }  // A / touch: the keyboard
std::string g_gamertag_refused;  // the last name the keyboard gave that Xenia's rule refuses (shown on the row)
bool GamertagValid(const std::string& t) {
  if (t.empty() || t.size() > 15) return false;
  auto alpha = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
  auto alnum = [&](char c) { return alpha(c) || (c >= '0' && c <= '9'); };
  if (!alpha(t[0]) || t.back() == ' ') return false;
  for (size_t i = 1; i < t.size(); ++i) {
    if (t[i] == ' ') {
      if (t[i - 1] == ' ') return false;
    } else if (!alnum(t[i])) {
      return false;
    }
  }
  return true;
}
const GameMenuDialog::Setting* g_restore_confirm = nullptr;  // the restore row waiting for its second A
const GameMenuDialog::Setting* g_restore_done = nullptr;     // the restore row just run (its value says so)

// lp3-nx t73: the PROFILE tab, as Xenia's Create Profile (gamertag box; its Xbox Live: this console's online XUID).
std::vector<Setting> MakeProfile() {
  std::vector<Setting> s;
  if (rex::cvar::GetFlagInfo(kGamertagKey)) {
    Setting x;
    x.label = "GAMERTAG";
    x.key = kGamertagKey;
    x.restart = true;
    x.choices = {Q("User", "User")};  // LoadValues puts the current tag here
    x.help = "YOUR NAME ONLINE, ON XENIA'S SERVERS AND FOR XENIA PLAYERS: 1 TO 15 CHARACTERS, A LETTER FIRST, THEN "
             "LETTERS, DIGITS AND SINGLE SPACES. TOUCH THE NAME OR PRESS A: THE SWITCH KEYBOARD. TAKEN AT THE NEXT START";
    s.push_back(std::move(x));
  }
  Setting id;
  id.label = "ONLINE ID (XUID)";
  id.key = kXuidKey;
  char hex[17];
  std::snprintf(hex, sizeof(hex), "%016llX", static_cast<unsigned long long>(rex::kernel::xam::netplay::OnlineXuid()));
  id.choices = {C(hex, hex, hex)};
  id.help = "THIS CONSOLE'S ONLINE ID, AS XENIA GIVES EACH PROFILE ONE: MADE ONCE AND KEPT ON THE SD CARD "
            "(netplay_xuid.txt). THE SAVES KEEP THEIR OWN";
  s.push_back(std::move(id));
  auto on_off_row = [&](const char* label, const char* key, std::string help) {
    if (!rex::cvar::GetFlagInfo(key))
      return;
    Setting x;
    x.label = label;
    x.key = key;
    x.restart = true;
    x.choices = OnOff();
    x.default_choice = 0;  // ON
    x.help = std::move(help);
    s.push_back(std::move(x));
  };
  on_off_row("ONLINE", kOnlineKey,
             "PLAY ONLINE WITH XENIA AND SWITCH PLAYERS: XBOX LIVE IN THE GAME'S MENU GOES TO THE SERVER BELOW. OFF: "
             "NO NETWORK USE AT ALL. TAKEN AT THE NEXT START");
  if (rex::cvar::GetFlagInfo(kServerKey)) {
    Setting x;
    x.label = "SERVER";
    x.key = kServerKey;
    x.restart = true;
    x.choices = {Q("", "")};  // LoadValues puts the current address here
    x.help = "THE ROOM SERVER (XENIA-WEBSERVICES). XENIA CANARY NETPLAY'S PUBLIC ONE BY DEFAULT, SO XENIA PLAYERS "
             "SEE YOUR ROOMS. TOUCH IT OR PRESS A: THE SWITCH KEYBOARD. TAKEN AT THE NEXT START";
    s.push_back(std::move(x));
  }
  on_off_row("UPNP", kUpnpKey,
             "ASKS THE ROUTER TO OPEN THE GAME'S PORTS, SO PLAYERS ON OTHER NETWORKS CAN JOIN THE ROOMS YOU CREATE. "
             "OFF, OR A ROUTER WITHOUT UPNP: OPEN TCP 8675 8685 AND UDP 1000 37000 BY HAND. TAKEN AT THE NEXT START");
  return s;
}

std::vector<Setting> MakeSettings(const std::string& file) {
  std::vector<Setting> s;
  auto add = [&](int label, std::string key, bool restart, std::vector<Choice> choices, int def, std::string help,
                 bool always_in_file = true) {
    // renut-ultimate (2026-11-19, port 189; sasrt-nx's): no row for a key this build does not define (Katamari's
    // frame_cap in a port that took app/src/katamari_keys.cpp out; four_core_mode and the Joy-Con keys off the Switch),
    // so a port needs no edit here. The file keeps any such line as it is.
    if (!rex::cvar::GetFlagInfo(key))
      return;
    Setting x;
    x.label = Tr(label);
    x.key = std::move(key);
    x.restart = restart;
    x.choices = std::move(choices);
    x.default_choice = def;
    x.help = std::move(help);
    x.always_in_file = always_in_file;
    s.push_back(std::move(x));
  };
  auto on_off = [] { return OnOff(); };  // lp3-nx (2026-11-29, t50): English ON / OFF (was Tr(C_ON) / Tr(C_OFF))
  // The languages by their own names (the file's value in English).
  // lp3-nx t89 (2026-12-10, the user: "as LP2"): only the languages the disc has (Xbox360TOC_*: English, French,
  // German, Italian, Spanish, Japanese, Polish, Russian, Portuguese) and one row "Chinese 中文" (chinese.dat), so the
  // Chinese row is plain to see; no Korean nor Chinese (Traditional).
  std::vector<Choice> languages = {Q(Tr(C_SYSTEM), "System")};
  for (int i = 0; i < kMenuLanguages; ++i) {
    const std::string key = kMenuLanguageKeys[i];
    if (key == "Korean" || key == "Chinese (Traditional)") continue;
    languages.push_back(key == "Chinese (Simplified)" ? Q("Chinese 中文", key.c_str())
                                                      : Q(kMenuLanguageNames[i], kMenuLanguageKeys[i]));
  }
  add(T_LANGUAGE, "language", true, languages, 0, Tr(H_LANGUAGE));
  add(T_FRAMERATE, "frame_cap", false, {Q("30 fps", "30"), Q("60 fps", "60"), Q(kOff, "Off")}, 0,  // lp3-nx (t50): OFF
      Tr(H_FRAMERATE));
  add(T_HANDHELD, "banjo_renut_render_height_handheld", false,
      {C("960x540", "540", "540"), C("1024x576", "576", "576"), C("1088x612", "612", "612"),
       C("1152x648", "648", "648"), C("1216x684", "684", "684"), C("1280x720", "720", "720")},
      5, Tr(H_HANDHELD));
  // rr6-nx (2026-11-22, the user: "a separate toggle for handheld and docked dynamic resolution"): each mode's switch
  // under its fixed resolution; the help says its range (banjo_renut_dynamic_*_low / _high, as set).
  const auto lines = [](const char *key) { return std::atoi(rex::cvar::GetFlagByName(key).c_str()); };
  add(T_DYN_HANDHELD, "banjo_renut_dynamic_resolution_handheld", false, on_off(), 1,
      TrDD(H_DYN_HANDHELD, lines("banjo_renut_dynamic_handheld_low"), lines("banjo_renut_dynamic_handheld_high")));
  add(T_DOCKED, "banjo_renut_render_height_docked", false,
      {C("1280x720", "720", "720"), C("1408x792", "792", "792"), C("1536x864", "864", "864"),
       C("1600x900", "900", "900"), C("1664x936", "936", "936"), C("1728x972", "972", "972"),
       C("1792x1008", "1008", "1008"), C("1920x1080", "1080", "1080")},
      5, Tr(H_DOCKED));
  add(T_DYN_DOCKED, "banjo_renut_dynamic_resolution_docked", false, on_off(), 0,
      TrDD(H_DYN_DOCKED, lines("banjo_renut_dynamic_docked_low"), lines("banjo_renut_dynamic_docked_high")));
  // lp3-nx (2026-12-10, t88, the user): ONE rumble row (OFF, 25 to 100 %) instead of on/off: input_rumble_strength (sdk
  // input_system.cpp). input_rumble = false reads as OFF (CurrentRaw); a choice here makes input_rumble true again in memory
  // (Apply) and drops the line from the file (Save). The help is the table's "Controller vibration." in every language.
  add(T_RUMBLE, "input_rumble_strength", false,
      {C(kOff, "0", "0"), C("25%", "25", "25"), C("50%", "50", "50"), C("75%", "75", "75"), C("100%", "100", "100")}, 4,
      Tr(H_RUMBLE));
  // lp3-nx (2026-12-11, players' request, the user: "as gears-nx"): gyro aiming (lp3_gyro.cpp), off by default.
  auto row = [&](const char* label, const char* key, std::vector<Choice> choices, int def, std::string help) {
    if (!rex::cvar::GetFlagInfo(key))
      return;
    Setting x;
    x.label = label;
    x.key = key;
    x.choices = std::move(choices);
    x.default_choice = def;
    x.help = std::move(help);
    s.push_back(std::move(x));
  };
  row("GYRO AIMING", "lp3_gyro_aiming", {Q(kOff, "off"), Q("WHILE AIMING (ZL)", "aim"), Q("ALWAYS", "always")}, 0,
      "TURN THE VIEW BY MOVING THE CONSOLE OR THE CONTROLLER (HANDHELD, PRO CONTROLLER OR THE RIGHT JOY-CON)");
  row("GYRO SENSITIVITY", "lp3_gyro_sensitivity",
      {C("50%", "50", "50"), C("75%", "75", "75"), C("100%", "100", "100"), C("125%", "125", "125"),
       C("150%", "150", "150"), C("200%", "200", "200"), C("300%", "300", "300")},
      2, "HOW FAR THE VIEW TURNS FOR EACH MOVE OF THE CONTROLLER");
  row("GYRO INVERT HORIZONTAL", "lp3_gyro_invert_x", OnOff(), 1, "REVERSES THE GYRO'S LEFT AND RIGHT");
  row("GYRO INVERT VERTICAL", "lp3_gyro_invert_y", OnOff(), 1, "REVERSES THE GYRO'S UP AND DOWN");
  add(T_SMAA, "banjo_renut_smaa", false, on_off(), 0, Tr(H_SMAA));
  add(T_MSAA, "msaa_level", false, {C(kOff, "1", "1"), C("2x", "2", "2"), C("4x", "4", "4")}, 0, Tr(H_MSAA));  // lp3-nx (t50): OFF
  // blur-nx (2026-11-18, the user: "make 4 core mode an option ... on by default and a warning that it is highly
  // reccomended to be left on").
  add(T_FOURCORE, "four_core_mode", true, on_off(), 0, Tr(H_FOURCORE));
  add(T_XBOXLAYOUT, "input_xbox_layout", false, on_off(), 0, Tr(H_XBOXLAYOUT));
  add(T_SIDEWAYS, "input_joycon_sideways", false, on_off(), 0, Tr(H_SIDEWAYS));
  add(T_SIDEWAYS_STICK, "input_joycon_sideways_stick", false, on_off(), 0, Tr(H_SIDEWAYS_STICK));
  // blur-nx (2026-11-18, the user: "add an option to the config please exposed to the user to change the button config
  // combo to open the menu"): input_menu_combo; any other set in the file shows as it is written.
  add(T_MENUBUTTONS, "input_menu_combo", false,
      {Q("(+)+(-)", "PLUS+MINUS"), Q("A+B+X+Y+L+R", "A+B+X+Y+L+R"), Q("L+R+(-)", "L+R+MINUS"), Q("L+R+(+)", "L+R+PLUS"),
       Q("ZL+ZR+(-)", "ZL+ZR+MINUS"), Q(Tr(C_STICKS), "LSTICK+RSTICK")},
      0, TrS(H_MENUBUTTONS, file.c_str()));
  // blur-nx (2026-11-18, the user's requests): the menu's colour and font, both at once.
  add(T_MENUCOLOR, "menu_color", false,
      {Q(Tr(C_GREEN), "Green"), Q(Tr(C_YELLOW), "Yellow"), Q(Tr(C_RED), "Red"), Q(Tr(C_BLUE), "Blue"),
       Q(Tr(C_PURPLE), "Purple"), Q(Tr(C_PINK), "Pink"), Q(Tr(C_ORANGE), "Orange"), Q(Tr(C_WHITE), "White"),
       Q(Tr(C_RAINBOW), "Rainbow")},
      0, Tr(H_MENUCOLOR));
  for (Setting& x : s)  // the render targets are made anew for these: once, when the menu closes
    if (x.key == "banjo_renut_render_height_handheld" || x.key == "banjo_renut_render_height_docked" ||
        x.key == "banjo_renut_dynamic_resolution_handheld" || x.key == "banjo_renut_dynamic_resolution_docked" ||
        x.key == "msaa_level")
      x.apply_on_close = true;
  add(T_MENUFONT, "menu_font", false,
      {Q(Tr(C_SYSTEM), "System"), Q(Tr(C_PIXEL), "Pixel"), Q("Roboto", "Roboto"), Q("Karla", "Karla"),
       Q("Cousine", "Cousine")},
      0, Tr(H_MENUFONT));
  // Port 180 (the user, 2026-11-18): menu_background_opacity, under the colour and the font; Right: more solid.
  {
    std::vector<Choice> opacity;
    for (int p = 0; p <= 100; p += 10)
      opacity.push_back(C(std::to_string(p) + " %", std::to_string(p), std::to_string(p)));
    add(T_MENUOPACITY, "menu_background_opacity", false, std::move(opacity), 8, Tr(H_MENUOPACITY));  // 80 %
  }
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
  // lp3-nx (2026-11-28, shader notice): the shader compile notice (lp3_overlay.h). English only, as the FPS counter row.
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
  // lp3-nx (2026-11-29, t49): the clock rows, in XMOW 0.1.35d's style (labels, value lists, upper-case help; xmow_menu_tabelas.h
  // kGpuOptions / kCpuMhz): FACTORY BOOST = the apm profile (XMOW's OFFICIAL GPU BOOST), GPU BOOST and CPU BOOST = the
  // on-demand ceilings (lp3_bench_impl.h). English only, live, saved like the other rows.
  // lp3-nx (2026-11-29, t50, like XMOW 0.1.35d): the rows of XMOW's menu, in its advanced menu's order (xmow_menu_tabelas.h
  // kGpuOptions: OFFICIAL GPU BOOST, BOOST WITH RAM 1600, CPU BOOST, GPU BOOST), labels, values and help; all live
  // (restart = false: no * and no restart note), saved like the other rows. GPU BOOST keeps the list the user approved.
  if (rex::cvar::GetFlagInfo("lp3_factory_boost")) {
    Setting x;
    x.label = "OFFICIAL GPU BOOST";
    x.key = "lp3_factory_boost";
    x.restart = false;
    x.choices = on_off();  // 0 ON, 1 OFF
    x.default_choice = 0;  // ON
    x.help = "HANDHELD ONLY. ASKS THE SYSTEM FOR ITS OFFICIAL 460 MHZ GPU MODE: MORE SPEED, MORE BATTERY AND HEAT. DOES NOTHING "
             "DOCKED. NO OVERCLOCK. ON BY DEFAULT. APPLIES LIVE.";
    s.push_back(std::move(x));
  }
  if (rex::cvar::GetFlagInfo("lp3_factory_ram1600")) {
    Setting x;
    x.label = "BOOST WITH RAM 1600";
    x.key = "lp3_factory_ram1600";
    x.restart = false;
    x.choices = on_off();  // 0 ON, 1 OFF
    x.default_choice = 0;  // ON
    x.help = "OFFICIAL HANDHELD MODE GPU 460 + RAM 1600 (USED BY COMMERCIAL GAMES). CLEAN AUDIO AT STOCK CPU. APPLIES LIVE.";
    s.push_back(std::move(x));
  }
  if (rex::cvar::GetFlagInfo("lp3_cpu_boost_mhz")) {
    Setting x;
    x.label = "CPU BOOST";
    x.key = "lp3_cpu_boost_mhz";
    x.restart = false;
    x.choices = {C("OFF", "0", "0"), C("UP TO 1224", "1224", "1224"), C("UP TO 1428", "1428", "1428"),
                 C("UP TO 1581", "1581", "1581"), C("UP TO 1785", "1785", "1785")};
    x.default_choice = 2;  // UP TO 1428 (the user's setting = the default, 2026-12-10)
    x.help = "THE CPU GOES UP TO THIS CLOCK WHEN ITS BUSIEST CORE IS AT 99 % LOAD FOR 1 S; EVERY 3 S THE LOAD IS CHECKED AGAIN AND "
             "IT COMES BACK BY ITSELF AS SOON AS THE NORMAL CLOCK WOULD BE ENOUGH (MORE HEAT AND BATTERY ONLY WHILE IT IS NEEDED). OFF = THE PORT NEVER TOUCHES THE CPU CLOCK. IF SYS-CLK OR HORIZONOC "
             "ALREADY SETS A CLOCK FOR THIS GAME, LEAVE IT OFF. APPLIES LIVE.";
    s.push_back(std::move(x));
  }
  if (rex::cvar::GetFlagInfo("lp3_gpu_boost_mhz")) {
    Setting x;
    x.label = "GPU BOOST";
    x.key = "lp3_gpu_boost_mhz";
    x.restart = false;
    x.choices = {C("OFF", "0", "0"), C("UP TO 614", "614", "614"), C("UP TO 768", "768", "768")};
    x.default_choice = 1;  // UP TO 614
    x.help = "THE GPU GOES UP TO THIS CLOCK FROM THE ONE IT HAS (THE OFFICIAL GPU BOOST'S 460, STOCK OR A CLOCK TOOL'S) WHEN ITS "
             "LOAD IS 99 % FOR 1 S; EVERY 3 S THE LOAD IS CHECKED AGAIN AND IT COMES BACK BY ITSELF AS SOON AS THE NORMAL CLOCK "
             "WOULD BE ENOUGH. 614 BY DEFAULT IN HANDHELD; 768 IS "
             "THE DOCKED CLOCK. DOCKED IT ONLY ACTS ABOVE THE DOCKED CLOCK. OFF = THE PORT KEEPS THE GPU WHERE IT IS. APPLIES "
             "LIVE.";
    s.push_back(std::move(x));
  }
  // lp3-nx (2026-11-29, the user's request): the shader-compile boost (banjo_deko3d_compile_wait_boost, read live by deko3d)
  // next to the clock rows.
  if (rex::cvar::GetFlagInfo("banjo_deko3d_compile_wait_boost")) {
    Setting x;
    x.label = "LOAD BOOST";
    x.key = "banjo_deko3d_compile_wait_boost";
    x.restart = false;
    x.choices = on_off();  // 0 ON, 1 OFF
    x.default_choice = 1;  // OFF (2026-12-01: it pulled the CPU BOOST down to the base clock)
    x.help = "WHILE THE GAME STOPS FOR A NEW SHADER (SHORT HITCHES) THE SYSTEM'S FAST LOAD MODE PUTS THE CPU AT 1785 MHZ AND "
             "THE GPU AT 76.8 MHZ, ONLY UNTIL THE SHADER IS READY: SHORTER HITCHES. OFF = THE CLOCKS STAY AS THEY ARE. APPLIES "
             "LIVE.";
    s.push_back(std::move(x));
  }
  // lp3-nx (2026-12-10, t88, the user): the smoke option, in the style of the LOAD BOOST row. English only, live (the cvar is
  // read each frame). OFF = -1 (the game's own setting: clean smoke), ON = 1 (UE3's low-res translucency buffer). A file
  // value of 0 shows as OFF (LoadValues) and is not rewritten unless the user changes the row.
  if (rex::cvar::GetFlagInfo("lp3_ue3_downsample_translucency")) {
    Setting x;
    x.label = "LOW-RES PARTICLES";
    x.key = "lp3_ue3_downsample_translucency";
    x.restart = false;
    x.choices = {C("OFF", "-1", "-1"), C("ON", "1", "1")};
    x.default_choice = 0;  // OFF
    x.help = "DRAWS SMOKE AND PARTICLES AT HALF RESOLUTION: SOME MORE SPEED IN EXPLOSIONS, BUT SMOKE CAN LOOK BLOCKY AND THE GAME "
             "COMPILES OTHER SHADERS THE FIRST TIME. OFF = THE GAME'S OWN SETTING (CLEAN SMOKE). APPLIES LIVE.";
    s.push_back(std::move(x));
  }
  if (g_game_rows)  // banjo-nx (2026-11-19): the game's own rows (game_menu.h)
    g_game_rows(s, g_lang, file);
  // lp3-nx (2026-12-02): the restore rows, last (English only, as the clock rows).
  for (int factory = 0; factory < 2; ++factory) {
    Setting x;
    x.label = factory ? "FACTORY SETTINGS" : "RESTORE DEFAULTS";
    x.key = factory ? kFactoryKey : kRestoreKey;
    x.choices = {C("PRESS A", "", "")};
    x.help = factory ? "PUTS EVERY SETTING OF THE MENU AND THE CONTROLS BACK TO THE PORT'S ORIGINAL VALUES (NOT YOUR DEFAULTS). "
                       "PRESS A TWICE. SAVED WHEN THE MENU CLOSES; * ROWS APPLY AFTER A RESTART."
                     : "PUTS EVERY SETTING OF THE MENU AND THE CONTROLS BACK TO THE DEFAULTS (LP3_PADRAO.TOML BESIDE LP3.TOML). "
                       "PRESS A TWICE. SAVED WHEN THE MENU CLOSES; * ROWS APPLY AFTER A RESTART.";
    s.push_back(std::move(x));
  }
  // lp3-nx t91 (2026-12-12, modelo-menu-port 1.1, the XMOW order): SETTINGS keeps the rows a player changes often (language,
  // fps, resolutions, rumble, layout, AA, smoke, FPS counter, boosts, restore); the finer ones go to a topic tab.
  for (Setting& x : s) {
    const std::string& k = x.key;
    if (k.rfind("lp3_gyro_", 0) == 0 || k == "input_joycon_sideways" || k == "input_joycon_sideways_stick" ||
        k == "input_menu_combo")
      x.page = 1;  // INPUT
    else if (k == "four_core_mode" || k == "banjo_deko3d_compile_wait_boost")
      x.page = 2;  // SYSTEM
    else if (k == "menu_color" || k == "menu_font" || k == "menu_background_opacity" || k == "lp3_shader_notice")
      x.page = 3;  // MENU
  }
  return s;
}

struct XboxButton {
  const char* label;      // as it is (A, LB, ...), or
  int label_id;           // the table's (-1: none)
  const char* suffix;     // input_pN_<suffix>
  const char* by_letter;  // the default Switch button (as the file names it), by letter / by position
  const char* by_position;
};
const XboxButton kXboxButtons[] = {
    {"A", -1, "a", "A", "B"},
    {"B", -1, "b", "B", "A"},
    {"X", -1, "x", "X", "Y"},
    {"Y", -1, "y", "Y", "X"},
    {"LB", -1, "lb", "L", "L"},
    {"RB", -1, "rb", "R", "R"},
    {"LT", -1, "lt", "ZL", "ZL"},
    {"RT", -1, "rt", "ZR", "ZR"},
    {nullptr, X_START, "start", "PLUS", "PLUS"},
    {nullptr, X_BACK, "back", "MINUS", "MINUS"},
    {nullptr, X_LS, "ls", "LSTICK", "LSTICK"},
    {nullptr, X_RS, "rs", "RSTICK", "RSTICK"},
    {nullptr, C_DPAD_UP, "up", "UP", "UP"},
    {nullptr, C_DPAD_DOWN, "down", "DOWN", "DOWN"},
    {nullptr, C_DPAD_LEFT, "left", "LEFT", "LEFT"},
    {nullptr, C_DPAD_RIGHT, "right", "RIGHT", "RIGHT"},
};
constexpr const char* kResetKey = "#reset";

const char* XboxButtonName(const XboxButton& b) { return b.label ? b.label : Tr(b.label_id); }

std::vector<Setting> MakeControls(int player) {
  std::vector<Choice> buttons = {Q(Tr(C_DEFAULT), "")};
  for (const char* raw : {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "LSTICK", "RSTICK", "UP", "DOWN",
                          "LEFT", "RIGHT", "SL", "SR", "NONE"})
    buttons.push_back(Q(ButtonName(raw), raw));
  std::vector<Setting> s;
  for (const XboxButton& b : kXboxButtons) {
    Setting x;
    x.label = std::string("Xbox ") + XboxButtonName(b);
    x.key = "input_p" + std::to_string(player + 1) + "_" + b.suffix;
    x.restart = false;
    x.always_in_file = false;
    x.choices = buttons;
    x.default_choice = 0;
    x.help = TrSD(H_CONTROL, XboxButtonName(b), player + 1);
    s.push_back(std::move(x));
  }
  Setting reset;
  reset.label = Tr(R_RESET);
  reset.key = kResetKey;
  reset.choices = {C(Tr(R_PRESS), "", "")};
  reset.help = TrD(H_RESET, player + 1);
  s.push_back(std::move(reset));
  return s;
}

int FindChoice(const Setting& s, const std::string& raw) {
  for (size_t i = 0; i < s.choices.size(); ++i)
    if (rex::string::compare_case(s.choices[i].raw.c_str(), raw.c_str()) == 0)
      return int(i);
  return -1;
}

std::string CurrentRaw(const Setting& s) {
  if (s.key == "frame_cap") {
    const int fps = BlurFrameCapNow();
    return fps <= 0 ? "Off" : std::to_string(fps);
  }
  // lp3-nx (2026-12-10, t88): input_rumble = false (an old config) reads as OFF of the strength row.
  if (s.key == "input_rumble_strength" && rex::cvar::GetFlagByName("input_rumble") == "false")
    return "0";
  // lp3-nx (2026-12-10, t88): a file value of 0 (both buffers off) shows as OFF of the smoke row; the file stays as it is
  // until the user changes the row.
  if (s.key == "lp3_ue3_downsample_translucency" && rex::cvar::GetFlagByName(s.key) == "0")
    return "-1";
  return rex::cvar::GetFlagByName(s.key);
}

const ImGuiKey kGamepadKeys[] = {
    ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadFaceUp,   ImGuiKey_GamepadFaceLeft,
    ImGuiKey_GamepadDpadUp,   ImGuiKey_GamepadDpadDown,  ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
    ImGuiKey_GamepadL1,       ImGuiKey_GamepadR1,        ImGuiKey_GamepadL2,       ImGuiKey_GamepadR2,
    ImGuiKey_GamepadStart,    ImGuiKey_GamepadBack,      ImGuiKey_GamepadL3,       ImGuiKey_GamepadR3,
    ImGuiKey_Escape,          ImGuiKey_F8,               ImGuiKey_Enter,
};

bool Pressed(ImGuiKey a, ImGuiKey b = ImGuiKey_None, ImGuiKey c = ImGuiKey_None, bool repeat = true) {
  return ImGui::IsKeyPressed(a, repeat) || (b != ImGuiKey_None && ImGui::IsKeyPressed(b, repeat)) ||
         (c != ImGuiKey_None && ImGui::IsKeyPressed(c, repeat));
}

// lp3-nx (2026-12-10, t88, the user): Lost Planet 3 has no local co-op, so only player 1's controls tab is shown. Set this to
// the number of local players the game supports; more tabs only when the game needs them. The enum keeps all four tabs
// (and controls_[4], the p2-p4 keys of the file): the tab indices 2..5 are kP1..kP4, those from 2 + kLocalPlayers are hidden.
constexpr int kLocalPlayers = 1;
bool TabHidden(int i) { return i >= 2 + kLocalPlayers && i <= 5; }

// lp3-nx t91 (2026-12-12, modelo-menu-port 1.1): the tabs on screen: SETTINGS, Achievements, the controls, the topic tabs
// (INPUT, SYSTEM, MENU, PROFILE), Tests last. The values are GameMenuDialog::Tab's.
constexpr int kTabOrder[] = {0, 1, 2, 3, 4, 5, 8, 9, 10, 7, 6};
constexpr int kTabOrderCount = int(std::size(kTabOrder));
int TabPos(int tab) {
  for (int i = 0; i < kTabOrderCount; ++i)
    if (kTabOrder[i] == tab)
      return i;
  return 0;
}
// The settings_ page a tab shows, or -1.
int PageOfTab(int tab) { return tab == 0 ? 0 : tab >= 8 && tab <= 10 ? tab - 7 : -1; }

// The tabs' names in the menu's language (DrawTabs).
std::string TabName(int i) {
  if (i == 0) return Tr(T_TAB_SETTINGS);
  if (i == 1) return Tr(T_TAB_ACHIEVEMENTS);
  if (i == 8) return "Input";   // lp3-nx t91: the topic tabs (English only, as Tests)
  if (i == 9) return "System";
  if (i == 10) return "Menu";
  if (i == 7) return "Profile";  // lp3-nx t73: kProfile (English only, as Tests)
  if (i == 6) return "Tests";  // lp3-nx (2026-11-28, bench): kTests (English only: a test tool)
  return TrD(T_TAB_CONTROLS, i - 1);
}

}  // namespace

const char* GameMenuText(int id) { return Tr(id); }  // banjo-nx (2026-11-19): game_menu.h
std::vector<GameMenuDialog::Setting> GameMenuSettingsRows(int language_row, const std::string& file) {
  const int saved = g_lang;
  g_lang = language_row >= 0 && language_row < kMenuLanguages ? language_row : 0;
  std::vector<GameMenuDialog::Setting> rows = MakeSettings(file);
  g_lang = saved;
  return rows;
}
std::string GameMenuCurrentRaw(const GameMenuDialog::Setting& s) { return CurrentRaw(s); }

// ---- Fonts ----------------------------------------------------------------------------------------------------------

void AddGameMenuFonts(ImFontAtlas* atlas) {
  if (!atlas)
    return;
  // blur-nx (2026-11-18, the user: "add a couple font options as well for the UI including the debug pixelly font but
  // keep the current as default"): menu_font, baked at start (the Switch's drawer has a fixed atlas). The others are
  // Dear ImGui's own (misc/fonts: game_menu_fonts.h, made by CMake), kept in the NRO.
  // The glyphs: Latin (with Latin Extended-A), Cyrillic, punctuation and the CJK forms the texts use; every character
  // of the menu's texts in its language at start (the language key, "System" the console's) and the languages' own
  // names; Japanese and Chinese: their common characters too (the game's achievements in them).
  static ImVector<ImWchar> s_ranges;
  {
    static const ImWchar kBase[] = {0x0020, 0x017F, 0x0400, 0x045F, 0x2010, 0x2027, 0x2190, 0x2193, 0x25B2, 0x25C0,
                                    0x3000, 0x303F, 0xFF01, 0xFF5E, 0};
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(kBase);
    const int lang = RowOfXLanguage(rex::system::EffectiveLanguage());
    for (int i = 0; i < kMenuTextCount; ++i)
      if (kMenuTextTable[lang][i])
        builder.AddText(kMenuTextTable[lang][i]);
    for (const char* n : kMenuLanguageNames)
      builder.AddText(n);
    if (lang == 8)
      builder.AddRanges(atlas->GetGlyphRangesJapanese());
    if (lang == 10 || lang == 11)
      builder.AddRanges(atlas->GetGlyphRangesChineseSimplifiedCommon());
    s_ranges.clear();
    builder.BuildRanges(&s_ranges);
    g_cjk_sizes_once = lang >= 8;
  }
  const ImWchar* kRanges = s_ranges.Data;
  const std::string& name = REXCVAR_GET(menu_font);
  auto is = [&](const char* n) { return rex::string::compare_case(name.c_str(), n) == 0; };
  ImFontConfig config;
  config.FontDataOwnedByAtlas = false;  // static data, or the system's shared memory
  config.OversampleH = 2;
  config.OversampleV = 1;
  const void* data = nullptr;
  int size = 0;
  float sizes[4] = {22.0f, 33.0f, 18.0f, 27.0f};  // the rows' and the smaller text's, for 720 and 1080 lines
  if (is("Pixel")) {
    // ProggyTiny (10 px) at 2x and 3x, whole pixels (the debug overlay's font).
    data = kMenuFontProggyTiny;
    size = int(sizeof(kMenuFontProggyTiny));
    config.OversampleH = 1;
    config.PixelSnapH = true;
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 20.0f, sizes[3] = 30.0f;
  } else if (is("Roboto")) {
    data = kMenuFontRoboto, size = int(sizeof(kMenuFontRoboto));
  } else if (is("Karla")) {
    data = kMenuFontKarla, size = int(sizeof(kMenuFontKarla));
  } else if (is("Cousine")) {
    data = kMenuFontCousine, size = int(sizeof(kMenuFontCousine));
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 17.0f, sizes[3] = 25.0f;
  }
#if REX_PLATFORM_SWITCH
  plInitialize(0 /* PlServiceType_User */);  // for the shared fonts (System, and the merged ones)
  if (!data) {  // System (the default): the console's shared font
    BlurPlFontData font{};
    if (plGetSharedFontByType(&font, 0 /* PlSharedFontType_Standard */) == 0 && font.address && font.size) {
      data = font.address;
      size = int(font.size);
    }
  }
#endif
  if (!data) {  // no system font (the PC): Roboto
    data = kMenuFontRoboto;
    size = int(sizeof(kMenuFontRoboto));
  }
  void* bytes = const_cast<void*>(data);
  g_size_main[0] = sizes[0], g_size_main[1] = sizes[1], g_size_text[0] = sizes[2], g_size_text[1] = sizes[3];
  // The console's fonts merged in for the glyphs the chosen one lacks (Cyrillic, CJK, the languages' own names): the
  // standard (Latin, Cyrillic, Japanese), Korean, and the two Chinese ones.
  auto add = [&](float px) {
    ImFont* f = atlas->AddFontFromMemoryTTF(bytes, size, px, &config, kRanges);
#if REX_PLATFORM_SWITCH
    for (int type : {0 /* Standard */, 4 /* KO */, 1 /* ChineseSimplified */, 3 /* ChineseTraditional */}) {
      BlurPlFontData shared{};
      if (plGetSharedFontByType(&shared, type) != 0 || !shared.address || !shared.size || shared.address == data)
        continue;
      ImFontConfig merge = config;
      merge.MergeMode = true;
      merge.FontDataOwnedByAtlas = false;
      merge.PixelSnapH = false;
      merge.OversampleH = 2;
      atlas->AddFontFromMemoryTTF(shared.address, int(shared.size), px, &merge, kRanges);
    }
#endif
    return f;
  };
  // Japanese and Chinese (thousands of characters) at the 720-line sizes only; a 1080-line display scales them.
  g_font_small = add(sizes[0]);
  g_font_small_text = add(sizes[2]);
  g_font_large = g_cjk_sizes_once ? g_font_small : add(sizes[1]);
  g_font_large_text = g_cjk_sizes_once ? g_font_small_text : add(sizes[3]);
}

// ---- The dialog -----------------------------------------------------------------------------------------------------

GameMenuDialog::GameMenuDialog(rex::ui::ImGuiDrawer* drawer, std::filesystem::path config_path,
                               std::function<rex::Runtime*()> runtime,
                               std::function<rex::ui::ImmediateDrawer*()> immediate_drawer)
    : rex::ui::ImGuiDialog(drawer),
      config_path_(std::move(config_path)),
      runtime_(std::move(runtime)),
      immediate_drawer_(std::move(immediate_drawer)) {
  rex::ui::RegisterBind("bind_game_menu", "F8", "Open or close the game menu (+ and - together on the Switch)",
                        [this] { Toggle(); });
}

GameMenuDialog::~GameMenuDialog() {
  rex::ui::UnregisterBind("bind_game_menu");
  if (state_ != State::kClosed)
    rex::ui::SetGameInputBlocked(false);
}

void GameMenuDialog::Toggle() {
  if (state_ == State::kClosed)
    Open();
  else if (state_ == State::kOpening || state_ == State::kOpen)
    BeginClose();
}

void GameMenuDialog::Open() {
  // The menu's language: the game's (the language key's choice, "System" the console's), as the game shows it: its own
  // data's language for that one (English when the game lacks it). The rows take it at their first open, and again
  // when it differs (the game's data may load after a first open).
  const int lang = UiLanguage();
  if (!loaded_ || lang != g_lang) {
    g_lang = lang;
    if (loaded_)
      Relabel();
  }
  LoadValues();
  ReloadTests();  // lp3-nx (2026-11-28, bench)
  ach_card_ = false;  // lp3-nx (2026-12-10, t88): opens on the list
  g_restore_confirm = g_restore_done = nullptr;  // lp3-nx (2026-12-02): a pending restore is cancelled
  rex::ui::SetGameInputBlocked(true);
  state_ = State::kOpening;
  scroll_to_row_ = true;
  REXLOG_INFO("game menu: open");
}

void GameMenuDialog::BeginClose() {
  // The heavy live settings (the resolutions, MSAA) take their last choice now, once.
  for (Setting& s : settings_)
    if (s.apply_on_close && s.dirty)
      Apply(s);
  Save();
  state_ = State::kClosing;
  REXLOG_INFO("game menu: closed");
}

int GameMenuDialog::UiLanguage() const {
  uint32_t lang = rex::system::EffectiveLanguage();
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  if (runtime && runtime->kernel_state()) {
    const auto db = runtime->kernel_state()->title_xdbf();
    if (db.is_valid())
      lang = uint32_t(db.GetExistingLanguage(static_cast<rex::system::XLanguage>(lang)));
  }
  return RowOfXLanguage(lang);
}

void GameMenuDialog::Relabel() {
  auto copy = [](std::vector<Setting>& to, const std::vector<Setting>& from) {
    for (size_t i = 0; i < to.size() && i < from.size(); ++i) {
      to[i].label = from[i].label;
      to[i].help = from[i].help;
      for (size_t j = 0; j < to[i].choices.size() && j < from[i].choices.size(); ++j)
        to[i].choices[j].label = from[i].choices[j].label;
    }
  };
  copy(settings_, MakeSettings(config_path_.filename().string()));
  for (int p = 0; p < 4; ++p)
    copy(controls_[p], MakeControls(p));
}

void GameMenuDialog::LoadValues() {
  if (!loaded_) {
    settings_ = MakeSettings(config_path_.filename().string());
    profile_ = MakeProfile();
    for (int p = 0; p < 4; ++p)
      controls_[p] = MakeControls(p);
  }
  auto load = [&](Setting& s) {
    if (IsAction(s))
      return;
    // A * setting keeps what was chosen for the next start; the others show what the game runs with now.
    if (loaded_ && (s.restart || s.dirty))
      return;
    const std::string raw = CurrentRaw(s);
    if (IsTextKey(s.key))
      s.choices = {Q(raw, raw)};  // lp3-nx t73: the row's one choice is the tag (t84: or the server)
    s.value = FindChoice(s, raw);
    if (s.value < 0)
      s.custom = raw;
    if (!loaded_)
      s.running = s.value;
  };
  for (Setting& s : settings_)
    load(s);
  for (Setting& s : profile_)
    load(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      load(s);
  loaded_ = true;
}

void GameMenuDialog::Change(Setting& s, int step) {
  if (s.key == kRestoreKey || s.key == kFactoryKey) {  // lp3-nx (2026-12-02)
    if (g_restore_confirm != &s) {  // the first A: the second one runs it
      g_restore_confirm = &s;
      g_restore_done = nullptr;
      return;
    }
    g_restore_confirm = nullptr;
    const bool factory = s.key == kFactoryKey;
    const std::map<std::string, std::string> padrao =
        factory ? std::map<std::string, std::string>{} : ReadPadrao(config_path_.parent_path() / "lp3_padrao.toml");
    int changed = 0;
    auto restore = [&](Setting& b) {
      if (IsAction(b))
        return;
      int target = b.default_choice;  // the controls: their Default row
      if (b.key.rfind("input_p", 0) != 0) {
        const auto from_file = padrao.find(b.key);
        const char* user = factory ? nullptr : UserDefaultOf(b.key);
        const rex::cvar::FlagEntry* info = rex::cvar::GetFlagInfo(b.key);
        const std::string raw = from_file != padrao.end() ? from_file->second
                                : user                    ? std::string(user)
                                : info                    ? info->default_value
                                                          : std::string();
        target = FindChoice(b, raw);
        if (target < 0) {
          REXLOG_WARN("game menu: restore {}: \"{}\" is none of the row's values, left as it is", b.key, raw);
          return;
        }
      }
      if (b.value == target)
        return;
      b.value = target;
      b.dirty = true;
      ++changed;
      if (!b.apply_on_close)
        Apply(b);
    };
    for (Setting& b : settings_)
      restore(b);
    for (auto& player : controls_)
      for (Setting& b : player)
        restore(b);
    g_restore_done = &s;
    REXLOG_INFO("game menu: {}: {} setting(s) changed", factory ? "factory settings" : "restore defaults", changed);
    return;
  }
  g_restore_confirm = g_restore_done = nullptr;
  if (s.key == kXuidKey)
    return;  // lp3-nx t73: shown only
  if (s.key == kGamertagKey) {  // lp3-nx t73: the keyboard (blocks this frame until it closes)
    if (step == 0)  // A, or a touch anywhere on the row's value (its arrows too): the keyboard
      return;
    const std::string old = s.choices.empty() ? std::string("User") : s.choices[0].raw;
    std::u16string out;
    const auto r = rex::kernel::xam::ShowSwitchKeyboard(
        u"Gamertag", u"1-15 characters: a letter first, then letters, digits and single spaces",
        std::u16string(old.begin(), old.end()), 0, 15, out);
    if (r != rex::kernel::xam::SwitchKeyboardResult::kAccepted)
      return;
    std::string tag;
    for (char16_t c : out)
      tag.push_back(c < 0x80 ? char(c) : '?');
    if (!GamertagValid(tag)) {
      g_gamertag_refused = tag.empty() ? std::string("(EMPTY)") : tag;
      REXLOG_WARN("game menu: gamertag \"{}\" refused (Xenia's rule)", tag);
      return;
    }
    g_gamertag_refused.clear();
    if (tag == old)
      return;
    s.choices = {Q(tag, tag)};
    s.value = 0;
    s.running = -1;  // the * of a value for the next start
    s.dirty = true;
    REXLOG_INFO("game menu: gamertag \"{}\" (from the next start)", tag);
    return;
  }
  if (s.key == kServerKey) {  // lp3-nx t84: the server address on the keyboard, as the gamertag
    if (step == 0)
      return;
    const std::string old = s.choices.empty() ? std::string() : s.choices[0].raw;
    std::u16string out;
    const auto r = rex::kernel::xam::ShowSwitchKeyboard(
        u"Server", u"Room server address, e.g. https://xenia-netplay-2a0298c0e3f4.herokuapp.com/",
        std::u16string(old.begin(), old.end()), 0, 120, out);
    if (r != rex::kernel::xam::SwitchKeyboardResult::kAccepted)
      return;
    std::string addr;
    for (char16_t c : out)
      if (c > 0x20 && c < 0x7F && c != '"' && c != '\\')
        addr.push_back(char(c));  // no spaces, quotes or backslashes: the toml line stays valid
    if (addr.empty() || addr == old)
      return;
    s.choices = {Q(addr, addr)};
    s.value = 0;
    s.running = -1;
    s.dirty = true;
    REXLOG_INFO("game menu: online server \"{}\" (from the next start)", addr);
    return;
  }
  if (s.key == kResetKey) {
    for (auto& player : controls_)
      if (&player.back() == &s)
        for (Setting& b : player)
          if (b.key != kResetKey && b.value != b.default_choice) {
            b.value = b.default_choice;
            b.dirty = true;
            Apply(b);
          }
    return;
  }
  const int n = int(s.choices.size());
  if (n == 0)
    return;
  s.value = s.value < 0 ? (step > 0 ? 0 : n - 1) : (s.value + step % n + n) % n;
  s.dirty = true;
  if (!s.apply_on_close)
    Apply(s);
}

void GameMenuDialog::Apply(Setting& s) {
  if (s.restart || s.value < 0)
    return;  // read at start: written for the next one
  const Choice& c = s.choices[size_t(s.value)];
  if (s.key == "frame_cap") {
    BlurSetFrameCapLive(c.raw == "Off" ? 0 : std::atoi(c.raw.c_str()));
    return;
  }
  if (s.key == "menu_font") {  // the atlas made again before the next frame, with this font
    rex::cvar::SetFlagByName(s.key, c.raw);
    imgui_drawer()->RequestFontRebuild();
    return;
  }
  if (s.key == "input_menu_combo") {  // the driver's own copy (the key's string is read at start only), and the key
    rex::cvar::SetFlagByName(s.key, c.raw);  // (the row reads it back at the next opening: the first test showed the old)
#if REX_PLATFORM_SWITCH
    rex::input::nx::SetGameMenuCombo(c.raw);
#endif
    return;
  }
  if (s.key == "input_rumble_strength")  // lp3-nx (2026-12-10, t88): the strength carries the state now (0 = off)
    rex::cvar::SetFlagByName("input_rumble", "true");
  if (!rex::cvar::SetFlagByName(s.key, c.raw))
    REXLOG_WARN("game menu: {} = {} not taken", s.key, c.raw);
#if REX_PLATFORM_SWITCH
  if (s.key.rfind("input_p", 0) == 0)
    rex::input::nx::RebuildButtonMaps();
#endif
}

void GameMenuDialog::Save() {
  std::vector<FileEdit> edits;
  auto collect = [&](Setting& s) {
    if (!s.dirty || IsAction(s) || s.value < 0)
      return;
    s.dirty = false;
    FileEdit e;
    e.key = s.key;
    if (!s.always_in_file && s.value == s.default_choice)
      e.remove = true;
    else
      e.toml = s.choices[size_t(s.value)].toml;
    edits.push_back(std::move(e));
    if (s.key == "input_rumble_strength") {
      // lp3-nx (2026-12-10, t88): the strength row owns the state now: drop an old `input_rumble = false` line (Apply made it
      // true in memory), else the file would say off next start.
      FileEdit r;
      r.key = "input_rumble";
      r.remove = true;
      edits.push_back(std::move(r));
    }
  };
  for (Setting& s : settings_)
    collect(s);
  for (Setting& s : profile_)
    collect(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      collect(s);
  if (edits.empty())
    return;
  const bool ok = UpdateConfigFile(config_path_, edits);
  REXLOG_INFO("game menu: {} setting(s) written to {}{}", edits.size(), config_path_.string(), ok ? "" : ": FAILED");
#if REX_PLATFORM_SWITCH
  // The four-core option's file at once (the forwarder's NPDM), so the next start has the cores it says.
  for (const FileEdit& e : edits)
    if (e.key == "four_core_mode")
      REXLOG_INFO("game menu: four-core mode {}: {}", e.toml, RexSwitchApplyFourCoreMode(e.toml == "true" ? 1 : 0));
#endif
}

rex::system::AchievementManager* GameMenuDialog::Achievements() const {
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  return runtime && runtime->kernel_state() ? &runtime->kernel_state()->achievements() : nullptr;
}

bool GameMenuDialog::AnyButtonDown() const {
  for (ImGuiKey k : kGamepadKeys)
    if (ImGui::IsKeyDown(k))
      return true;
  return false;
}

std::vector<size_t> GameMenuDialog::PageRows(int tab) const {
  std::vector<size_t> rows;
  const int page = PageOfTab(tab);
  if (page >= 0)
    for (size_t i = 0; i < settings_.size(); ++i)
      if (settings_[i].page == page)
        rows.push_back(i);
  return rows;
}

GameMenuDialog::Setting* GameMenuDialog::SelectedSetting() {
  const int row = row_[tab_];
  if (tab_ == kProfile)
    return row >= 0 && row < int(profile_.size()) ? &profile_[size_t(row)] : nullptr;
  const std::vector<size_t> rows = PageRows(tab_);
  return row >= 0 && row < int(rows.size()) ? &settings_[rows[size_t(row)]] : nullptr;
}

int GameMenuDialog::RowCount() const {
  if (PageOfTab(tab_) >= 0)  // lp3-nx t91: SETTINGS and the topic tabs
    return int(PageRows(tab_).size());
  if (tab_ == kProfile)
    return int(profile_.size());
  if (tab_ == kAchievements) {
    rex::system::AchievementManager* manager = Achievements();
    return manager ? int(manager->ListAchievements().size()) : 0;
  }
  if (tab_ == kTests)  // lp3-nx (2026-11-28, bench)
    return std::max<int>(1, int(tests_.size()));
  return int(controls_[tab_ - kP1].size());
}

// lp3-nx (2026-11-28, bench): the tests of lp3_bench.toml beside the config file (/switch/lp3-nx/), read each time.
void GameMenuDialog::ReloadTests() {
  tests_error_.clear();
  tests_ = lp3::bench::List(config_path_.parent_path() / "lp3_bench.toml", &tests_error_);
}

void GameMenuDialog::OnDraw(ImGuiIO& io) {
  rex::ui::NoteGameInputBlockDrawn();  // lp3-nx (2026-11-25): the input block holds while the menu is drawn
  if (state_ == State::kClosed)
    return;
  if (state_ == State::kClosing) {
    // Nothing drawn; the game gets its controllers back once every button is up (the + that closed the menu too).
    if (!AnyButtonDown()) {
      rex::ui::SetGameInputBlocked(false);
      state_ = State::kClosed;
    }
    return;
  }
  if (state_ == State::kOpening && !AnyButtonDown())
    state_ = State::kOpen;  // the six buttons that opened it are up: from now on the presses are the menu's

  ImFont* font = MenuFont(io);
  if (font)
    ImGui::PushFont(font, MenuFontSize(io));
  const float scale = font ? 1.0f : std::max(1.0f, io.DisplaySize.y / 720.0f) * 1.55f;

  // ---- Input (the menu's own: the window takes no ImGui navigation) ----
  const int before_tab = tab_;
  if (state_ == State::kOpen) {
    if (Pressed(ImGuiKey_GamepadStart, ImGuiKey_Escape, ImGuiKey_None, false)) {
      if (font)
        ImGui::PopFont();
      BeginClose();
      return;
    }
    // lp3-nx (2026-12-10, t88): L/R skip the hidden player tabs (kLocalPlayers).
    if (Pressed(ImGuiKey_GamepadL1, ImGuiKey_PageUp, ImGuiKey_None, false)) {
      int pos = TabPos(tab_);  // lp3-nx t91: in kTabOrder
      do pos = (pos + kTabOrderCount - 1) % kTabOrderCount; while (TabHidden(kTabOrder[pos]));
      tab_ = kTabOrder[pos];
    }
    if (Pressed(ImGuiKey_GamepadR1, ImGuiKey_PageDown, ImGuiKey_None, false)) {
      int pos = TabPos(tab_);
      do pos = (pos + 1) % kTabOrderCount; while (TabHidden(kTabOrder[pos]));
      tab_ = kTabOrder[pos];
    }
    if (tab_ == kTests && tab_ != before_tab)  // lp3-nx (2026-11-28, bench)
      ReloadTests();
    const int rows = RowCount();
    int& row = row_[tab_];
    if (tab_ != before_tab)
      ach_card_ = false;  // lp3-nx (2026-12-10, t88): leaving the tab closes the card
    const bool card = tab_ == kAchievements && ach_card_;  // lp3-nx (2026-12-10, t88): the card takes Left/Right and B
    if (rows > 0) {
      if (!card && Pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow)) {
        row = (row + rows - 1) % rows;
        scroll_to_row_ = true;
      }
      if (!card && Pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow)) {
        row = (row + 1) % rows;
        scroll_to_row_ = true;
      }
      row = std::clamp(row, 0, rows - 1);
      // Confirm by the layout, as ImGui's own (ApplyEntry): the bottom button with the Xbox layout, else A.
      const ImGuiKey confirm = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
      if (tab_ != kAchievements && tab_ != kTests) {
        Setting* picked = SelectedSetting();  // lp3-nx t91: SETTINGS, the topic tabs, PROFILE
        Setting& s = picked ? *picked : controls_[tab_ - kP1][size_t(row)];
        // lp3-nx (2026-12-03): an action row (RESTORE DEFAULTS, FACTORY SETTINGS, the controls' reset) answers A only.
        // Left and Right repeat while held: 0.3 s on FACTORY SETTINGS was its two presses.
        // lp3-nx t73: the GAMERTAG row too (Left/Right held would open the keyboard again as it closes).
        const bool action = IsAction(s) || IsTextKey(s.key);
        if (!action && Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow))
          Change(s, -1);
        if ((!action && Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow)) ||
            Pressed(confirm, ImGuiKey_Enter, ImGuiKey_None, false))
          Change(s, +1);
      } else if (tab_ == kAchievements) {
        // lp3-nx (2026-12-10, t88, the model's detail card, modelo-menu-port LEIA-ME): A on the selected achievement opens its
        // card; there Left/Right = the previous/next one, B = back to the list (same selection).
        const ImGuiKey back = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
        if (!card) {
          if (Pressed(confirm, ImGuiKey_Enter, ImGuiKey_None, false))
            ach_card_ = true;
        } else if (Pressed(back, ImGuiKey_Backspace, ImGuiKey_None, false)) {
          ach_card_ = false;
          scroll_to_row_ = true;
        } else if (Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow)) {
          row = (row + rows - 1) % rows;
        } else if (Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow)) {
          row = (row + 1) % rows;
        }
      } else if (tab_ == kTests && Pressed(confirm, ImGuiKey_Enter, ImGuiKey_None, false)) {
        // lp3-nx (2026-11-28, bench): A starts the selected test (the menu closes); A while one runs stops it.
        if (lp3::bench::Active()) {
          lp3::bench::Abort("stopped from the menu");
          tests_note_ = "THE TEST WAS STOPPED; RESULTS IN THE LOG";
        } else if (row < int(tests_.size())) {
          const lp3::bench::Entry& e = tests_[size_t(row)];
          std::string err = e.error;
          if (err.empty() && lp3::bench::Start(config_path_.parent_path() / "lp3_bench.toml", e.id, &err)) {
            REXLOG_WARN("[LP3 bench] menu: test {} started", e.id);
            if (font)
              ImGui::PopFont();
            BeginClose();
            return;
          }
          tests_note_ = "TEST " + std::to_string(e.id) + " CANNOT RUN: " + err;
        }
      }
    }
  }
  if (tab_ != before_tab)
    scroll_to_row_ = true;

  // ---- The window ----
  // Sized to its contents (the user: "get rid of some white space at the bottom"): the tabs, the list in whole rows, the
  // footer; centred. The same height on every tab.
  SetTheme(REXCVAR_GET(menu_color), ImGui::GetTime());
  const float font_px = font ? MenuFontSize(io) : ImGui::GetFontSize() * scale;
  row_height_ = font_px * 1.75f;
  PickTextFont(io);
  const ImVec2 pad(22.0f, 12.0f);
  const float win_w = std::floor(io.DisplaySize.x * 0.88f);
  const float tabs_h = font_px * 2.4f + 6.0f;  // DrawTabs: the bar, the line under it, a gap
  const float footer = FooterHeight(win_w - 2.0f * pad.x);
  const float room = io.DisplaySize.y * 0.92f - 2.0f * pad.y - tabs_h - footer;
  const float list = std::max(row_height_, std::floor(room / row_height_) * row_height_);
  const float win_h = 2.0f * pad.y + tabs_h + list + footer + 2.0f;
  ImGui::SetNextWindowPos(ImVec2(std::floor((io.DisplaySize.x - win_w) * 0.5f), std::floor((io.DisplaySize.y - win_h) * 0.5f)),
                          ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(win_w, win_h), ImGuiCond_Always);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleColor(ImGuiCol_WindowBg, BackgroundBlack());  // port 180: menu_background_opacity
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, kPanel);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kAccentDim);
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kAccent);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, kAccentDark);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::Begin("##blur_game_menu", nullptr, flags)) {
    if (!font)
      ImGui::SetWindowFontScale(scale);
    const float width = ImGui::GetContentRegionAvail().x;
    DrawTabs(width);
    // The Achievements tab has no help: its list takes the footer's help space (the window's height stays).
    const float footer_here = tab_ == kAchievements ? FooterKeysHeight() : footer;
    ImGui::BeginChild("##list", ImVec2(0.0f, list + footer - footer_here), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
    if (!font)
      ImGui::SetWindowFontScale(scale);
    if (PageOfTab(tab_) >= 0) {  // lp3-nx t91: SETTINGS and the topic tabs
      const std::vector<size_t> page = PageRows(tab_);
      DrawSettingsRows(settings_, false, 0, &page);
    } else if (tab_ == kAchievements)
      DrawAchievements();
    else if (tab_ == kProfile)  // lp3-nx t73
      DrawSettingsRows(profile_, false, 0);
    else if (tab_ == kTests)  // lp3-nx (2026-11-28, bench): before the controls' else, which indexes controls_[tab_ - kP1]
      DrawTests();
    else
      DrawSettingsRows(controls_[tab_ - kP1], true, tab_ - kP1);
    ImGui::EndChild();
    DrawFooter(footer_here);
  }
  ImGui::End();
  ImGui::PopStyleVar(4);
  ImGui::PopStyleColor(8);
  if (font)
    ImGui::PopFont();
}

void GameMenuDialog::DrawTabs(float width) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float font = ImGui::GetFontSize();
  const float height = font * 1.9f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  // L and R at the ends, the tabs between them, as the mockup: names split by bars. The names in the rows' font when
  // they fit between L and R, else in the smaller text's (the console's first test: P3 and P4 ran off the right).
  const float hint_w = font * 1.6f;
  auto hint = [&](float x, const char* t) {
    const ImVec2 a(x, origin.y + height * 0.14f), b(x + hint_w, origin.y + height * 0.86f);
    dl->AddRect(a, b, U32(kAccentDim), 5.0f, 0, 2.0f);
    const ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText(ImVec2(a.x + (hint_w - ts.x) * 0.5f, origin.y + (height - ts.y) * 0.5f), U32(kTextDim), t);
  };
  hint(origin.x, "L");
  hint(origin.x + width - hint_w, "R");
  const float room = width - 2.0f * (hint_w + font * 0.6f);
  ImFont* tab_font = ImGui::GetFont();
  float tab_size = font;
  float sep = font * 1.1f, pad = font * 0.45f;
  auto total_of = [&](ImFont* f, float size, float s) {
    float total = 0.0f;
    bool first = true;  // lp3-nx (2026-12-10, t88): the hidden player tabs take no room
    for (const int i : kTabOrder) {  // lp3-nx t91: the order on screen
      if (TabHidden(i))
        continue;
      total += f->CalcTextSizeA(size, FLT_MAX, 0.0f, TabName(i).c_str()).x + (first ? 0.0f : s);
      first = false;
    }
    return total;
  };
  if (total_of(tab_font, tab_size, sep) > room) {
    tab_font = g_text_font;
    tab_size = g_text_size;
    sep = tab_size * 1.1f;
    pad = tab_size * 0.45f;
  }
  const float total = total_of(tab_font, tab_size, sep);
  float x = origin.x + hint_w + font * 0.6f + std::max(0.0f, (room - total) * 0.5f);
  bool first_tab = true;
  for (const int i : kTabOrder) {  // lp3-nx t91: the order on screen
    if (TabHidden(i))  // lp3-nx (2026-12-10, t88): no drawing and no touch target for a hidden player tab
      continue;
    if (!first_tab) {
      const ImVec2 bar(x + sep * 0.5f, origin.y + height * 0.22f);
      dl->AddLine(bar, ImVec2(bar.x, origin.y + height * 0.78f), U32(kAccentDim), 2.0f);
      x += sep;
    }
    first_tab = false;
    const std::string name = TabName(i);
    const ImVec2 ts = tab_font->CalcTextSizeA(tab_size, FLT_MAX, 0.0f, name.c_str());
    const ImVec2 a(x - pad, origin.y + height * 0.1f), b(x + ts.x + pad, origin.y + height * 0.9f);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(i);
    ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, b.y - a.y));
    if (ImGui::IsItemClicked() && state_ == State::kOpen && tab_ != i) {
      tab_ = i;
      ach_card_ = false;  // lp3-nx (2026-12-10, t88)
      scroll_to_row_ = true;
      if (tab_ == kTests)  // lp3-nx (2026-11-28, bench)
        ReloadTests();
    }
    ImGui::PopID();
    if (i == tab_)
      dl->AddRectFilled(a, b, U32(kAccent), 6.0f);
    dl->AddText(tab_font, tab_size, ImVec2(x, origin.y + (height - ts.y) * 0.5f),
                i == tab_ ? U32(kBlack, 1.0f / kBlack.w) : U32(kText), name.c_str());
    x += ts.x;
  }
  // The thick line under the tabs (with Rainbow, the hues along it, turning).
  if (g_rainbow) {
    constexpr int kParts = 12;
    const float x0 = origin.x - 4.0f, w = width + 8.0f;
    for (int i = 0; i < kParts; ++i) {
      const ImU32 c0 = U32(Hue(g_rainbow_hue + float(i) / kParts)), c1 = U32(Hue(g_rainbow_hue + float(i + 1) / kParts));
      dl->AddRectFilledMultiColor(ImVec2(x0 + w * i / kParts, origin.y + height + 2.0f),
                                  ImVec2(x0 + w * (i + 1) / kParts, origin.y + height + 6.0f), c0, c1, c1, c0);
    }
  } else {
    dl->AddRectFilled(ImVec2(origin.x - 4.0f, origin.y + height + 2.0f),
                      ImVec2(origin.x + width + 4.0f, origin.y + height + 6.0f), U32(kAccent));
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + 6.0f + font * 0.5f));
  ImGui::Dummy(ImVec2(width, 0.0f));
}

void GameMenuDialog::DrawSettingsRows(std::vector<Setting>& rows, bool controls, int player,
                                      const std::vector<size_t>* only) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  const float value_x = width * 0.52f;
  const float value_w = width - value_x - pad;
  const float arrow_w = font * 1.6f;
  const bool by_position = rex::cvar::GetFlagByName("input_xbox_layout") == "true";
  int& selected = row_[tab_];
  const size_t count = only ? only->size() : rows.size();  // lp3-nx t91: a topic tab shows only its rows
  for (size_t i = 0; i < count; ++i) {
    Setting& s = rows[only ? (*only)[i] : i];
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##row", ImVec2(width, row_height_));
    if (ImGui::IsItemClicked() && state_ == State::kOpen) {
      const float mx = ImGui::GetIO().MousePos.x - p.x;
      if (!IsAction(s) && mx >= value_x && mx < value_x + arrow_w)
        Change(s, -1);
      else if (mx >= value_x + value_w - arrow_w || (sel && mx >= value_x) || IsAction(s) ||
               IsTextKey(s.key))  // lp3-nx t73: a touch anywhere on the name box opens the keyboard (t84: server)
        Change(s, +1);
      selected = int(i);
    }
    if (sel && scroll_to_row_) {
      // Whole rows: the chosen one in the middle where the list allows.
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_height_ + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(count) - visible));
      ImGui::SetScrollY(float(first) * row_height_);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    // The row: a band and a bar for the chosen one, a thin line under the others.
    const ImVec2 a(p.x, p.y + 2.0f), b(p.x + width, p.y + row_height_ - 2.0f);
    if (sel) {
      dl->AddRectFilled(a, b, U32(kAccentDark), 6.0f);
      dl->AddRectFilled(a, ImVec2(a.x + 5.0f, b.y), U32(kAccent), 2.0f);
    } else {
      dl->AddLine(ImVec2(a.x + pad, b.y + 1.0f), ImVec2(b.x - pad, b.y + 1.0f), U32(kAccentDim, 0.35f), 1.0f);
    }
    const float ty = p.y + (row_height_ - font) * 0.5f;
    std::string label = s.label;
    dl->AddText(ImVec2(p.x + pad * 1.6f, ty), U32(sel ? kText : kTextDim), label.c_str());
    if (s.restart) {
      const float lw = ImGui::CalcTextSize(label.c_str()).x;
      dl->AddText(ImVec2(p.x + pad * 1.6f + lw + font * 0.15f, ty), U32(kAccent), "*");
    }
    // The value, between its arrows.
    std::string value;
    if (s.key == kGamertagKey && !sel)
      g_gamertag_refused.clear();  // lp3-nx t73: moved away
    if (&s == g_restore_confirm && !sel)
      g_restore_confirm = nullptr;  // lp3-nx (2026-12-02): moved away, the restore is cancelled
    if (&s == g_restore_confirm) {
      value = "PRESS A AGAIN TO CONFIRM";
    } else if (&s == g_restore_done) {
      value = "DONE (SAVED ON CLOSE)";
    } else if (s.key == kGamertagKey && !g_gamertag_refused.empty()) {
      value = "NOT VALID: " + g_gamertag_refused;  // lp3-nx t73: Xenia's rule refused it; the old name stays
    } else if (IsAction(s)) {
      value = s.choices[0].label;
    } else if (s.value < 0) {
      value = s.custom;
    } else if (controls && s.value == 0) {
      // "Default (B)": the Switch button the layout gives this Xbox button.
      const XboxButton& xb = kXboxButtons[i < std::size(kXboxButtons) ? i : 0];
      value = TrS(C_DEFAULT_OF, ButtonName(by_position ? xb.by_position : xb.by_letter).c_str());
    } else {
      value = s.choices[size_t(s.value)].label;
      // lp3-nx (2026-11-29, t50, like XMOW 0.1.35d gow2_menu.cpp kCpuReloj / kGpuTetoFila): a boost row shows its state.
      if (!controls && s.value > 0 && (s.key == "lp3_cpu_boost_mhz" || s.key == "lp3_gpu_boost_mhz")) {
        const bool cpu = s.key == "lp3_cpu_boost_mhz";
        if (cpu ? lp3::clock::CpuPaused() : lp3::clock::GpuPaused())
          value += " (PAUSED: ANOTHER TOOL)";
        else if (cpu ? lp3::clock::CpuActive() : lp3::clock::GpuActive())
          value += " (ACTIVE)";
      }
    }
    const bool pending = s.restart && s.value != s.running;
    const bool warn = s.key == "four_core_mode" && s.value != s.default_choice;  // Off: the warning's colour
    const ImVec2 vs = ImGui::CalcTextSize(value.c_str());
    const float vx = p.x + value_x + (value_w - vs.x) * 0.5f;
    dl->AddText(ImVec2(vx, ty), U32(warn ? kWarn : pending ? kPending : (sel ? kAccent : kText)), value.c_str());
    if (sel && !IsAction(s)) {
      const float cy = p.y + row_height_ * 0.5f, h = font * 0.32f;
      const float lx = p.x + value_x + arrow_w * 0.35f, rx = p.x + value_x + value_w - arrow_w * 0.35f;
      dl->AddTriangleFilled(ImVec2(lx, cy), ImVec2(lx + h * 1.3f, cy - h), ImVec2(lx + h * 1.3f, cy + h), U32(kAccent));
      dl->AddTriangleFilled(ImVec2(rx, cy), ImVec2(rx - h * 1.3f, cy - h), ImVec2(rx - h * 1.3f, cy + h), U32(kAccent));
    }
    if (pending) {
      const char* tag = Tr(F_NEXT);
      const ImVec2 tsz = TextSize(tag);
      const float tx = std::min(vx + vs.x + font * 0.6f, p.x + width - tsz.x - pad);
      dl->AddText(g_text_font, g_text_size, ImVec2(tx, ty + (font - g_text_size) * 0.7f), U32(kPending, 0.85f), tag);
    }
  }
  (void)player;
}

// lp3-nx (2026-11-28, bench): the Tests tab, rows drawn as DrawSettingsRows draws them (no value, no arrows).
void GameMenuDialog::DrawTests() {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  int& selected = row_[tab_];
  // A line of text in a row's height, below or above the rows.
  auto line = [&](const std::string& text, ImU32 color) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, row_height_));
    dl->AddText(ImVec2(p.x + pad * 1.6f, p.y + (row_height_ - font) * 0.5f), color, text.c_str());
  };
  if (lp3::bench::Active())
    line("A TEST IS RUNNING: A STOPS IT", U32(kAccent));
  if (tests_.empty())
    line(tests_error_.empty() ? std::string("NO TESTS IN THE FILE") : tests_error_, U32(kWarn));
  for (size_t i = 0; i < tests_.size(); ++i) {
    const lp3::bench::Entry& e = tests_[i];
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##test", ImVec2(width, row_height_));
    if (ImGui::IsItemClicked() && state_ == State::kOpen)
      selected = int(i);
    if (sel && scroll_to_row_) {
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_height_ + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(tests_.size()) - visible));
      ImGui::SetScrollY(float(first) * row_height_);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    const ImVec2 a(p.x, p.y + 2.0f), b(p.x + width, p.y + row_height_ - 2.0f);
    if (sel) {
      dl->AddRectFilled(a, b, U32(kAccentDark), 6.0f);
      dl->AddRectFilled(a, ImVec2(a.x + 5.0f, b.y), U32(kAccent), 2.0f);
    } else {
      dl->AddLine(ImVec2(a.x + pad, b.y + 1.0f), ImVec2(b.x - pad, b.y + 1.0f), U32(kAccentDim, 0.35f), 1.0f);
    }
    std::string label = std::to_string(e.id) + " " + e.name + " (~" +
                        std::to_string(std::max(1, int(std::ceil(e.seconds / 60.0)))) + " MIN)";
    if (!e.error.empty())
      label += " !";
    dl->AddText(ImVec2(p.x + pad * 1.6f, p.y + (row_height_ - font) * 0.5f),
                U32(!e.error.empty() ? kWarn : sel ? kText : kTextDim), label.c_str());
  }
  if (!tests_note_.empty())
    line(tests_note_, U32(kAccent));
  const std::string status = lp3::bench::LastStatus();
  if (!status.empty())
    line(status, U32(kTextDim));
}

void GameMenuDialog::DrawAchievements() {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  rex::system::AchievementManager* manager = Achievements();
  if (!manager) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NOT_LOADED));
    return;
  }
  if (!icons_) {
    rex::ui::ImmediateDrawer* immediate = immediate_drawer_ ? immediate_drawer_() : nullptr;
    rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
    if (immediate && runtime)
      icons_ = std::make_unique<rex::ui::AchievementIconCache>(immediate, runtime);
  }
  const auto list = manager->ListAchievements();
  int unlocked = 0, earned = 0, total = 0;
  for (const auto& a : list) {
    total += int(a.gamerscore);
    if (manager->IsUnlocked(a.id)) {
      ++unlocked;
      earned += int(a.gamerscore);
    }
  }
  if (list.empty()) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NONE));
    return;
  }
  // lp3-nx (2026-12-10, t88, the user; modelo-menu-port LEIA-ME "Cartao de detalhe", the Dragon Ball B3 card): the selected
  // achievement's detail card in place of the list: the icon large (about 96 px at the 720-line font, scaled with it), the name,
  // the gamerscore, the state, the description (the game's "locked" one while locked) and "ACHIEVEMENT n OF m". A opens it,
  // Left/Right = previous/next, B = the list again (OnDraw); touch: the left / right fifth = previous / next, elsewhere = back.
  if (ach_card_) {
    int& sel_row = row_[tab_];
    sel_row = std::clamp(sel_row, 0, int(list.size()) - 1);
    const auto& a = list[size_t(sel_row)];
    const bool got = manager->IsUnlocked(a.id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##card", ImVec2(avail.x, std::max(1.0f, avail.y)));
    if (ImGui::IsItemClicked() && state_ == State::kOpen) {
      const float mx = ImGui::GetIO().MousePos.x - p.x;
      if (mx < avail.x * 0.2f)
        sel_row = (sel_row + int(list.size()) - 1) % int(list.size());
      else if (mx > avail.x * 0.8f)
        sel_row = (sel_row + 1) % int(list.size());
      else {
        ach_card_ = false;
        scroll_to_row_ = true;
      }
    }
    const float left = p.x + pad * 2.6f, right = p.x + avail.x - pad * 2.6f;
    float y = p.y + font * 0.3f;
    char head[64];
    std::snprintf(head, sizeof(head), "ACHIEVEMENT %d OF %d", sel_row + 1, int(list.size()));
    dl->AddText(ImVec2(left, y), U32(kAccent), head);
    y += font * 1.7f;
    const float icon = std::clamp(std::floor(font * (96.0f / 22.0f)), font * 2.0f, std::max(font * 2.0f, avail.y * 0.42f));
    const ImVec2 ia(left, y), ib(left + icon, y + icon);
    rex::ui::ImmediateTexture* tex = icons_ ? icons_->GetIcon(a) : nullptr;
    if (tex)
      dl->AddImage(reinterpret_cast<ImTextureID>(tex), ia, ib, ImVec2(0, 0), ImVec2(1, 1),
                   got ? IM_COL32_WHITE : IM_COL32(90, 110, 95, 255));
    dl->AddRect(ia, ib, U32(got ? kAccent : kAccentDim), 4.0f, 0, got ? 2.0f : 1.0f);
    const float tx = ib.x + pad * 1.4f;
    const float name_w = right - tx;
    const ImVec2 ns = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, name_w, a.label.c_str());
    dl->AddText(ImGui::GetFont(), font, ImVec2(tx, y), U32(got ? kText : kTextDim), a.label.c_str(), nullptr, name_w);
    char score[24];
    std::snprintf(score, sizeof(score), "%uG", a.gamerscore);
    const float line = font * 1.45f;
    dl->AddText(ImVec2(tx, y + ns.y + font * 0.25f), U32(got ? kAccent : kTextDim), score);
    dl->AddText(ImVec2(tx, y + ns.y + font * 0.25f + line), U32(got ? kAccent : kTextDim),
                got ? Tr(A_UNLOCKED) : "LOCKED");
    y += std::max(icon, ns.y + font * 0.25f + 2.0f * line) + font * 0.9f;
    const std::string& desc = got ? a.description : a.unachieved_description;
    dl->AddText(g_text_font, g_text_size, ImVec2(left, y), U32(kText, got ? 1.0f : 0.8f), desc.c_str(), nullptr, right - left);
    // The arrows at the sides: the previous and the next one.
    const float cy = p.y + avail.y * 0.5f, h = font * 0.32f;
    const float lx = p.x + pad * 0.9f, rx = p.x + avail.x - pad * 0.9f;
    dl->AddTriangleFilled(ImVec2(lx, cy), ImVec2(lx + h * 1.3f, cy - h), ImVec2(lx + h * 1.3f, cy + h), U32(kAccent));
    dl->AddTriangleFilled(ImVec2(rx, cy), ImVec2(rx - h * 1.3f, cy - h), ImVec2(rx - h * 1.3f, cy + h), U32(kAccent));
    return;
  }
  // The summary and its bar.
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    char line[96];
    std::snprintf(line, sizeof(line), "%s", TrDD(A_UNLOCKED_OF, unlocked, int(list.size())).c_str());
    dl->AddText(ImVec2(p.x + pad, p.y), U32(kText), line);
    std::snprintf(line, sizeof(line), "%dG / %dG", earned, total);
    const float gw = ImGui::CalcTextSize(line).x;
    dl->AddText(ImVec2(p.x + width - pad - gw, p.y), U32(kAccent), line);
    const float by = p.y + font * 1.35f, bh = font * 0.32f;
    dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + width - pad, by + bh), U32(kAccentDark), bh * 0.5f);
    const float frac = float(unlocked) / float(list.size());
    if (frac > 0.0f)
      dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + pad + (width - 2.0f * pad) * frac, by + bh), U32(kAccent),
                        bh * 0.5f);
    ImGui::Dummy(ImVec2(width, font * 2.1f));
  }
  const float row_h = font * 2.9f;
  const float icon = row_h - font * 0.6f;
  int& selected = row_[tab_];
  ImGui::BeginChild("##ach", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
  ImDrawList* cl = ImGui::GetWindowDrawList();
  const float cw = ImGui::GetContentRegionAvail().x;
  for (size_t i = 0; i < list.size(); ++i) {
    const auto& a = list[i];
    const bool got = manager->IsUnlocked(a.id);
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##a", ImVec2(cw, row_h));
    if (ImGui::IsItemClicked() && state_ == State::kOpen) {
      if (selected == int(i))
        ach_card_ = true;  // lp3-nx (2026-12-10, t88): a touch on the selected one opens its card (the first touch selects)
      selected = int(i);
    }
    if (sel && scroll_to_row_) {
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_h + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(list.size()) - visible));
      ImGui::SetScrollY(float(first) * row_h);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    const ImVec2 ra(p.x, p.y + 2.0f), rb(p.x + cw, p.y + row_h - 2.0f);
    if (sel) {
      cl->AddRectFilled(ra, rb, U32(kAccentDark), 6.0f);
      cl->AddRectFilled(ra, ImVec2(ra.x + 5.0f, rb.y), U32(kAccent), 2.0f);
    } else if (got) {
      cl->AddRectFilled(ra, rb, U32(kPanel), 6.0f);
    }
    // The game's own image (its default.xex's), dimmed while locked.
    const ImVec2 ia(p.x + pad * 1.4f, p.y + (row_h - icon) * 0.5f), ib(ia.x + icon, ia.y + icon);
    rex::ui::ImmediateTexture* tex = icons_ ? icons_->GetIcon(a) : nullptr;
    if (tex)
      cl->AddImage(reinterpret_cast<ImTextureID>(tex), ia, ib, ImVec2(0, 0), ImVec2(1, 1),
                   got ? IM_COL32_WHITE : IM_COL32(90, 110, 95, 255));
    else
      cl->AddRect(ia, ib, U32(kAccentDim), 4.0f, 0, 2.0f);
    cl->AddRect(ia, ib, U32(got ? kAccent : kAccentDim), 4.0f, 0, got ? 2.0f : 1.0f);
    const float tx = ib.x + pad;
    const float text_w = p.x + cw - pad - tx;
    char score[16];
    std::snprintf(score, sizeof(score), "%uG", a.gamerscore);
    const float sw = ImGui::CalcTextSize(score).x;
    cl->AddText(ImVec2(p.x + cw - pad - sw, p.y + font * 0.35f), U32(got ? kAccent : kTextDim), score);
    cl->AddText(ImVec2(tx, p.y + font * 0.35f), U32(got ? kText : kTextDim), a.label.c_str());
    const std::string& desc = got ? a.description : a.unachieved_description;
    const char* tag = got ? Tr(A_UNLOCKED) : nullptr;
    const float tw = tag ? TextSize(tag).x + pad : 0.0f;
    cl->AddText(g_text_font, g_text_size, ImVec2(tx, p.y + font * 1.55f), U32(kTextDim, got ? 1.0f : 0.8f), desc.c_str(),
                nullptr, text_w - tw);
    if (tag)
      cl->AddText(g_text_font, g_text_size, ImVec2(p.x + cw - pad - TextSize(tag).x, p.y + font * 1.55f), U32(kAccent), tag);
  }
  ImGui::EndChild();
}

namespace {
// The footer's texts, in the menu's language.
#define kNote Tr(F_NOTE)
#define kKeysList Tr(F_KEYS)
#define kKeysScroll Tr(F_KEYS_SCROLL)
}  // namespace

// The chosen row's help (and whether it is the four-core warning).
static const std::string* HelpOf(int tab, const int* rows, const std::vector<GameMenuDialog::Setting>& settings,
                                 const std::vector<GameMenuDialog::Setting>* controls, bool* warning) {
  if (warning)
    *warning = false;
  (void)settings;  // lp3-nx t91: the settings tabs' help is SelectedSetting's (DrawFooter)
  if (tab >= 2 && tab < 6 && rows[tab] < int(controls[tab - 2].size()))
    return &controls[tab - 2][size_t(rows[tab])].help;
  return nullptr;
}

// The footer: the chosen row's help, then the * note (the Settings tab) and the buttons, on one line when they fit
// side by side, else on two. Its height is the same on every tab (the window's too): the tallest help of any row, and
// the note's line whether shown or not. Little padding (the user: "get rid of some white space at the bottom").
float GameMenuDialog::FooterHeight(float width) const {
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  // lp3-nx (2026-12-03): measured once per layout, not per frame. It word-wrapped every row's help (about 44 strings)
  // on each frame the menu was open, on the UI thread. The key: the width, the sizes, and the helps' count and total
  // length (a language change rebuilds the rows with other texts).
  size_t helps = 0, letters = 1469598103934665603ull;  // `letters`: FNV-1a of every help's text
  for (const std::vector<Setting>* rows : {&settings_, &controls_[0], &profile_})
    for (const Setting& s : *rows)
      if (!s.help.empty()) {
        ++helps;
        for (const char c : s.help)
          letters = (letters ^ uint8_t(c)) * 1099511628211ull;
      }
  static float cached_width = -1.0f, cached_font = 0.0f, cached_text = 0.0f, cached_height = 0.0f;
  static size_t cached_helps = 0, cached_letters = 0;
  if (width == cached_width && font == cached_font && g_text_size == cached_text && helps == cached_helps &&
      letters == cached_letters)
    return cached_height;
  float help_h = line;
  auto taller = [&](const std::vector<Setting>& rows) {
    for (const Setting& s : rows)
      if (!s.help.empty())
        help_h = std::max(help_h, TextSize(s.help.c_str(), width - font * 0.6f).y + g_text_size * 0.3f);
  };
  taller(settings_);
  taller(controls_[0]);
  taller(profile_);
  const bool one_line = TextSize(kNote).x + TextSize(kKeysList).x + font * 1.5f <= width;
  cached_width = width;
  cached_font = font;
  cached_text = g_text_size;
  cached_helps = helps;
  cached_letters = letters;
  cached_height = font * 0.55f + help_h + line * (one_line ? 1.0f : 2.0f);
  return cached_height;
}

float GameMenuDialog::FooterKeysHeight() const {
  return ImGui::GetFontSize() * 0.55f + g_text_size * 1.3f;
}

void GameMenuDialog::DrawFooter(float height) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  dl->AddLine(ImVec2(p.x - 4.0f, p.y + font * 0.2f), ImVec2(p.x + width + 4.0f, p.y + font * 0.2f), U32(kAccentDim), 2.0f);
  bool warning = false;
  const std::string* help = HelpOf(tab_, row_, settings_, controls_, &warning);
  const Setting* chosen = SelectedSetting();  // lp3-nx t91: SETTINGS, the topic tabs and PROFILE (t73)
  if (chosen) {
    help = &chosen->help;
    warning = chosen->key == "four_core_mode";
  }
  std::string tests_help;  // lp3-nx (2026-11-28, bench): the selected test's help (or why it cannot run)
  if (tab_ == kTests && row_[kTests] >= 0 && row_[kTests] < int(tests_.size())) {
    const lp3::bench::Entry& e = tests_[size_t(row_[kTests])];
    tests_help = e.error.empty() ? e.help : e.error;
    warning = !e.error.empty();
    help = &tests_help;
  }
  if (help && !help->empty())
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, p.y + font * 0.45f),
                U32(warning ? kWarn : kTextDim), help->c_str(), nullptr, width - font * 0.6f);
  // The * note and the buttons, at the bottom.
  // lp3-nx (2026-12-10, t88): the Achievements tab's hints say A opens the card; in the card Left/Right and B (English only,
  // as the card's own texts).
  const std::string keys_text = tab_ != kAchievements ? std::string(kKeysList)
                                : ach_card_           ? std::string("Left/Right: previous/next   B: back   L/R: tabs   +: close")
                                                      : std::string(kKeysScroll) + "   A: details";
  const char* keys = keys_text.c_str();
  // lp3-nx (2026-11-29, t50, like XMOW 0.1.35d: only (R) rows say they need a restart, the others apply live): the *
  // note only while the selected row is a * one.
  const bool note = chosen && chosen->restart;  // lp3-nx t91: any settings tab (t73: PROFILE)
  const bool one_line = TextSize(kNote).x + TextSize(kKeysList).x + font * 1.5f <= width;
  const float keys_y = p.y + height - line + (line - g_text_size) * 0.5f;
  dl->AddText(g_text_font, g_text_size, ImVec2(p.x + width - TextSize(keys).x - font * 0.3f, keys_y), U32(kTextDim),
              keys);
  if (note)
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, one_line ? keys_y : keys_y - line), U32(kAccent),
                kNote);
  ImGui::Dummy(ImVec2(width, height));
}

}  // namespace blur
