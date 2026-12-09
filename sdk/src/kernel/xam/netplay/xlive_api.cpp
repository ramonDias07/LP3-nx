/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * lp3-nx netplay (2026-12-03): ported from Xenia Canary Netplay XLiveAPI.cpp,
 * user_property.cc and user_data.cc. Synchronous HTTP, one request at a time
 * per caller thread; libcurl on Switch only.
 */

#include "xlive_api.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <condition_variable>
#include <deque>
#include <thread>

#include <nlohmann/json.hpp>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/net/socket.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>

#include "upnp.h"

#if defined(__SWITCH__)
#include <curl/curl.h>
#include <switch.h>
#endif

// lp3-nx t84: Xenia Canary Netplay's public server by default, and netplay_online to turn it all off (the menu's
// PROFILE tab has both).
REXCVAR_DEFINE_STRING(netplay_api_address, "https://xenia-netplay-2a0298c0e3f4.herokuapp.com/", "Kernel",
                      "lp3-nx netplay: Xenia-WebServices address (e.g. http://192.168.0.10:36000). Empty: no "
                      "network activity, the game runs offline as before");
REXCVAR_DEFINE_BOOL(netplay_online, true, "Kernel",
                    "lp3-nx netplay: play online through netplay_api_address. false: no network activity");
REXCVAR_DEFINE_BOOL(netplay_log, true, "Kernel", "lp3-nx netplay: [NET] lines for requests, sessions and addresses");

namespace rex::kernel::xam::netplay {

using json = nlohmann::json;

#define NET_LOG(...)                       \
  do {                                     \
    if (LogEnabled()) REXKRNL_INFO(__VA_ARGS__); \
  } while (0)

namespace {

std::once_flag g_init_once;
std::atomic<bool> g_connected{false};
std::atomic<bool> g_initializing{false};
std::string g_base;  // address with a trailing '/'
uint64_t g_mac = 0;
uint32_t g_online_ip = 0;
uint32_t g_local_ip = 0;

std::mutex g_state_mutex;  // properties, ports, caches
std::map<uint32_t, Property> g_properties;
std::map<uint16_t, uint16_t> g_connect_ports;
std::map<uint16_t, uint16_t> g_bind_ports;
std::map<uint32_t, uint64_t> g_mac_cache;
std::map<uint32_t, uint64_t> g_session_cache;
std::map<uint64_t, std::vector<uint8_t>> g_qos_cache;
uint64_t g_systemlink_id = 0;

std::string Hex(uint64_t v, int digits, bool upper) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), upper ? "%0*llX" : "%0*llx", digits, static_cast<unsigned long long>(v));
  return buf;
}

uint64_t ParseHex(const std::string& s) {
  if (s.empty()) return 0;
  return std::strtoull(s.c_str(), nullptr, 16);
}

std::string JStr(const json& o, const char* key) {
  if (!o.is_object()) return {};
  auto it = o.find(key);
  if (it == o.end() || !it->is_string()) return {};
  return it->get<std::string>();
}

int64_t JInt(const json& o, const char* key) {
  if (!o.is_object()) return 0;
  auto it = o.find(key);
  if (it == o.end()) return 0;
  if (it->is_number_integer()) return it->get<int64_t>();
  if (it->is_number()) return static_cast<int64_t>(it->get<double>());
  if (it->is_string()) return std::strtoll(it->get<std::string>().c_str(), nullptr, 10);
  if (it->is_boolean()) return it->get<bool>() ? 1 : 0;
  return 0;
}

uint64_t JHex(const json& o, const char* key) { return ParseHex(JStr(o, key)); }

// --- base64 (fork uses av_base64) -----------------------------------------------------------------------------------

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const std::vector<uint8_t>& in) {
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += kB64[v & 63];
  }
  if (i + 1 == in.size()) {
    const uint32_t v = in[i] << 16;
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += "==";
  } else if (i + 2 == in.size()) {
    const uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += '=';
  }
  return out;
}

std::vector<uint8_t> Base64Decode(const std::string& in) {
  std::vector<uint8_t> out;
  uint32_t acc = 0;
  int bits = 0;
  for (char c : in) {
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+') v = 62;
    else if (c == '/') v = 63;
    else continue;  // '=' and whitespace
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
    }
  }
  return out;
}

uint32_t LoadBe32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

// --- HTTP (fork XLiveAPI::Get / Post / Delete) ------------------------------------------------------------------

struct HttpResult {
  long status = 0;
  std::string body;
};

#if defined(__SWITCH__)
size_t CurlWrite(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* out = static_cast<std::string*>(user);
  out->append(ptr, size * nmemb);
  return size * nmemb;
}
#endif

bool TryReconnect();  // t69

// method: GET / POST / DELETE. raw: QoS bytes (fork Post with a size: no JSON headers).
HttpResult Request(const char* method, const std::string& route, const std::string* body, bool raw = false) {
  HttpResult result;
  if (!g_connected.load() && !g_initializing.load() && !TryReconnect()) {
    NET_LOG("[NET] {} {} skipped (server not reachable)", method, route);
    return result;
  }
#if defined(__SWITCH__)
  const auto start = std::chrono::steady_clock::now();
  CURL* curl = curl_easy_init();
  if (!curl) return result;
  const std::string url = g_base + route;
  curl_slist* headers = nullptr;
  if (!raw) {
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, "charset: utf-8");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  }
  // t84: HTTPS (the public server) adds a TLS handshake over the internet: longer limits than the LAN tests
  char errbuf[CURL_ERROR_SIZE] = {};
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 15000L);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "xenia");
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWrite);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &result.body);
  if (std::strcmp(method, "POST") == 0) {
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body->data() : "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, body ? static_cast<long>(body->size()) : 0L);
  } else {
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
  }
  const CURLcode code = curl_easy_perform(curl);
  long os_errno = 0;  // t68: the system error behind a failed connect/receive
  if (code == CURLE_OK) {
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
  } else {
    curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_errno);
  }
  curl_easy_cleanup(curl);
  if (headers) curl_slist_free_all(headers);
  const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  if (code == CURLE_OK) {
    NET_LOG("[NET] {} {} -> {} {}ms", method, route, result.status, ms);
  } else {
    NET_LOG("[NET] {} {} -> curl error {} ({}: {}) os errno {} ({}) {}ms", method, route, static_cast<int>(code),
            curl_easy_strerror(code), errbuf, os_errno, std::strerror(static_cast<int>(os_errno)), ms);
  }
#else
  static std::once_flag once;
  std::call_once(once, [] { REXKRNL_WARN("[NET] HTTP is not compiled in this build (Switch only); netplay is idle"); });
  (void)method;
  (void)route;
  (void)body;
  (void)raw;
#endif
  return result;
}

HttpResult Get(const std::string& route) { return Request("GET", route, nullptr); }
HttpResult Delete(const std::string& route) { return Request("DELETE", route, nullptr); }
HttpResult PostJson(const std::string& route, const json& j) {
  const std::string body = j.dump();
  return Request("POST", route, &body);
}

json ParseBody(const HttpResult& r) {
  if (r.body.empty()) return json();
  json j = json::parse(r.body, nullptr, false);
  if (j.is_discarded()) return json();
  return j;
}

std::string TitleRoute() {
  return "title/" + Hex(REX_KERNEL_STATE()->title_id(), 8, true) + "/";
}
std::string SessionRoute(uint64_t session_id) { return TitleRoute() + "sessions/" + Hex(session_id, 16, false); }

// fork XLiveAPI::Heartbeat: HEAD on the base address, 2xx/3xx = up.
bool Heartbeat() {
#if defined(__SWITCH__)
  CURL* curl = curl_easy_init();
  if (!curl) return false;
  const auto start = std::chrono::steady_clock::now();
  char errbuf[CURL_ERROR_SIZE] = {};  // t84: TLS errors spelled out
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
  curl_easy_setopt(curl, CURLOPT_URL, g_base.c_str());
  curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  // t84: a sleeping free Heroku server takes several seconds to wake up
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 25000L);
  const CURLcode code = curl_easy_perform(curl);
  long status = 0;
  long os_errno = 0;  // t69
  if (code == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
  else curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_errno);
  curl_easy_cleanup(curl);
  const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  NET_LOG("[NET] HEAD {} -> {} (curl {} {}, os errno {}) {}ms", g_base, status, static_cast<int>(code), errbuf, os_errno,
          ms);
  return code == CURLE_OK && status >= 200 && status < 400;
#else
  Request("HEAD", "", nullptr);  // logs once that HTTP is not compiled
  return false;
#endif
}

std::filesystem::path MacFilePath() {
  auto* ks = REX_KERNEL_STATE();
  if (ks && ks->emulator()) return ks->emulator()->user_data_root() / "netplay_mac.txt";
  return "netplay_mac.txt";
}

// Random locally administered unicast MAC, kept in user_data_root()/netplay_mac.txt.
void LoadOrCreateMac() {
  const auto path = MacFilePath();
  {
    std::ifstream in(path);
    std::string s;
    if (in && (in >> s) && s.size() == 12) {
      const uint64_t v = ParseHex(s) & 0xFFFFFFFFFFFFull;
      if (v) {
        g_mac = v;
        return;
      }
    }
  }
  std::random_device rd;
  std::mt19937_64 gen((uint64_t(rd()) << 32) ^ rd() ^ uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()));
  uint64_t v = gen() & 0xFFFFFFFFFFFFull;
  // First octet: locally administered (bit 1) and unicast (bit 0 clear).
  v = (v & ~(0x03ull << 40)) | (0x02ull << 40);
  g_mac = v;
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::trunc);
  if (out) out << MacToString(v, false) << "\n";
  NET_LOG("[NET] new console MAC {} saved to {}", MacToString(v, false), path.string());
}

uint32_t QueryLocalIp() {
#if defined(__SWITCH__)
  u32 ip = 0;
  if (R_SUCCEEDED(nifmGetCurrentIpAddress(&ip))) {
    // network order in memory -> host-order number
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&ip);
    return LoadBe32(b);
  }
#endif
  return 0;
}

// fork XLiveAPI::Getwhoami
uint32_t Whoami() {
  const auto r = Get("whoami");
  if (r.status != 200) return 0;
  return StringToIp(JStr(ParseBody(r), "address"));
}

// fork XLiveAPI::DownloadPortMappings
void DownloadPortMappings() {
  const auto r = Get(TitleRoute() + "ports");
  if (r.status != 200) return;
  const json j = ParseBody(r);
  std::lock_guard lock(g_state_mutex);
  for (const char* kind : {"connect", "bind"}) {
    if (!j.is_object() || !j.contains(kind) || !j[kind].is_array()) continue;
    auto& map = std::strcmp(kind, "connect") == 0 ? g_connect_ports : g_bind_ports;
    for (const auto& p : j[kind]) {
      const auto port = static_cast<uint16_t>(JInt(p, "port"));
      const auto mapped = static_cast<uint16_t>(JInt(p, "mappedTo"));
      if (port && mapped) {
        map[port] = mapped;
        NET_LOG("[NET] port map {} {} -> {}", kind, port, mapped);
      }
    }
  }
}

// fork XLiveAPI::RegisterPlayer (LAN: the profile's own XUID; settings empty).
void RegisterPlayer() {
  auto* ks = REX_KERNEL_STATE();
  auto* profile = ks ? ks->user_profile() : nullptr;
  if (!profile || !g_mac) return;
  json j;
  j["xuid"] = Hex(OnlineXuid(), 16, true);  // t73: the online XUID, as Xenia's GetOnlineXUID
  j["machineId"] = Hex(MachineIdFromMac(g_mac), 16, false);
  j["hostAddress"] = IpToString(g_online_ip);
  j["gamertag"] = profile->name();
  j["macAddress"] = Hex(g_mac, 12, false);
  j["settings"] = json::object();
  const auto r = PostJson("players", j);
  if (r.status != 201) {
    REXKRNL_WARN("[NET] player registration failed ({})", r.status);
  }
}

// fork XLiveAPI::DeleteAllSessionsByMac
void DeleteSessionsByMac() { Delete("DeleteSessions/" + MacToString(g_mac, true)); }

void DoInit() {
  g_initializing = true;
  std::string address = REXCVAR_GET(netplay_api_address);
  // t84: no scheme: a LAN server (host:port) is plain HTTP, a bare name is HTTPS (the public server answers http
  // with a redirect, which these requests do not follow)
  if (address.find("://") == std::string::npos)
    address = (address.find(':') == std::string::npos ? "https://" : "http://") + address;
  if (address.back() != '/') address += '/';
  g_base = address;
  const bool sockets = rex::net::socket_service_init();
#if defined(__SWITCH__)
  curl_global_init(CURL_GLOBAL_DEFAULT);
#endif
  LoadOrCreateMac();
  g_local_ip = QueryLocalIp();
  const bool up = Heartbeat();
  if (up) {
    g_connected = true;  // routes below go out
    const uint32_t ip = Whoami();
    g_online_ip = ip ? ip : g_local_ip;
    DownloadPortMappings();
    RegisterPlayer();
    DeleteSessionsByMac();
  } else {
    g_online_ip = g_local_ip;
  }
  UpnpStart();  // t84: router forwarding for hosting over the internet
  g_initializing = false;
  REXKRNL_INFO("[NET] netplay {} at {} (sockets {}, local {}, online {}, mac {}, machine {:016X})",
               up ? "connected" : "NOT connected", g_base, sockets ? "up" : "down", IpToString(g_local_ip),
               IpToString(g_online_ip), MacToString(g_mac, false), MachineIdFromMac(g_mac));
}

// t69: the boot try may come before the server (or the Wi-Fi) is up; t68 then skipped every route for the whole
// run. Ask again, at most every 5 s, from whichever route runs next.
std::mutex g_reconnect_mutex;
std::chrono::steady_clock::time_point g_last_reconnect{};
bool TryReconnect() {
  std::unique_lock lock(g_reconnect_mutex, std::try_to_lock);
  if (!lock.owns_lock()) return false;
  if (g_connected.load()) return true;
  const auto now = std::chrono::steady_clock::now();
  if (g_last_reconnect.time_since_epoch().count() != 0 && now - g_last_reconnect < std::chrono::seconds(5)) return false;
  g_last_reconnect = now;
  if (!Heartbeat()) return false;
  g_connected = true;
  const uint32_t ip = Whoami();
  if (ip) g_online_ip = ip;
  DownloadPortMappings();
  RegisterPlayer();
  DeleteSessionsByMac();
  REXKRNL_INFO("[NET] netplay reconnected at {} (online {})", g_base, IpToString(g_online_ip));
  return true;
}

}  // namespace

// --- Switches --------------------------------------------------------------------------------------------------------

bool Enabled() { return REXCVAR_GET(netplay_online) && !REXCVAR_GET(netplay_api_address).empty(); }
bool LogEnabled() { return REXCVAR_GET(netplay_log); }

bool EnsureInit() {
  if (!Enabled()) return false;
  std::call_once(g_init_once, DoInit);
  return g_connected.load();
}

// --- Identity --------------------------------------------------------------------------------------------------------

uint64_t MacUint64() { return g_mac; }

// lp3-nx t73: every Switch had the profile's 0xB13EBABEBABEBABE as its XUID on the network, so two Switches in one
// room would be one player. Xenia gives each profile an online XUID, 0009 + 31 random bits (profile_manager.h
// GenerateXuidOnline); one per console here, kept in user_data_root()/netplay_xuid.txt. The profile's own XUID (the
// saves' folder) stays.
uint64_t OnlineXuid() {
  static std::once_flag once;
  static uint64_t xuid = 0;
  std::call_once(once, [] {
    auto* ks = REX_KERNEL_STATE();
    const std::filesystem::path path =
        ks && ks->emulator() ? ks->emulator()->user_data_root() / "netplay_xuid.txt" : "netplay_xuid.txt";
    {
      std::ifstream in(path);
      std::string s;
      if (in && (in >> s) && s.size() == 16) {
        const uint64_t v = ParseHex(s);
        if ((v >> 48) == 0x0009 && (v & 0xFFFFFFFFull)) {
          xuid = v;
          return;
        }
      }
    }
    uint32_t r = 0;
#if defined(__SWITCH__)
    randomGet(&r, sizeof(r));
#else
    std::random_device rd;
    r = rd();
#endif
    xuid = (0x9ull << 48) + (r % (1u << 31));
    if (!(xuid & 0xFFFFFFFFull)) xuid |= 1;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (out) out << Hex(xuid, 16, true) << "\n";
    NET_LOG("[NET] new online XUID {:016X} saved to {}", xuid, path.string());
  });
  return xuid;
}
void MacBytes(uint8_t out[6]) {
  for (int i = 0; i < 6; ++i) out[i] = static_cast<uint8_t>(g_mac >> (40 - 8 * i));
}
uint64_t MachineIdFromMac(uint64_t mac) { return 0xFA00000000000000ull | (mac & 0xFFFFFFFFFFFFull); }
uint32_t OnlineIp() { return g_online_ip; }
uint32_t LocalIp() { return g_local_ip; }

std::string IpToString(uint32_t ip) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
  return buf;
}

uint32_t StringToIp(const std::string& s) {
  unsigned a, b, c, d;
  if (std::sscanf(s.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255) {
    return 0;
  }
  return (a << 24) | (b << 16) | (c << 8) | d;
}

std::string MacToString(uint64_t mac, bool upper) { return Hex(mac & 0xFFFFFFFFFFFFull, 12, upper); }

// fork XLiveAPI::IpGetConsoleXnAddr (logged in to Live: online IP in both fields, player port).
void IpGetConsoleXnAddr(X_XNADDR* out) {
  std::memset(out, 0, sizeof(X_XNADDR));
  out->ina = g_online_ip;
  out->inaOnline = g_online_ip;
  out->wPortOnline = kPlayerPort;
  out->abOnline[16] = 1;  // PLATFORM_TYPE::Xbox360
  MacBytes(out->abEnet);
}

void XnAddrFromSession(const SessionJson& session, X_XNADDR* out) {
  std::memset(out, 0, sizeof(X_XNADDR));
  const uint32_t ip = StringToIp(session.host_address);
  out->inaOnline = ip;
  out->ina = ip;
  for (int i = 0; i < 6; ++i) out->abEnet[i] = static_cast<uint8_t>(session.mac >> (40 - 8 * i));
  out->wPortOnline = session.port;
  out->abOnline[16] = 1;
}

void Uint64ToXnkid(uint64_t id, X_XNKID* out) {
  for (int i = 0; i < 8; ++i) out->ab[i] = static_cast<uint8_t>(id >> (56 - 8 * i));
}
uint64_t XnkidToUint64(const X_XNKID* id) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v = (v << 8) | id->ab[i];
  return v;
}
void GenerateIdentityExchangeKey(X_XNKEY* key) {
  for (int i = 0; i < 16; ++i) key->ab[i] = static_cast<uint8_t>(i);
}

// --- Properties ---------------------------------------------------------------------------------------------------

uint32_t ValidDataSize(uint32_t property_id, uint32_t size) {
  const uint8_t type = static_cast<uint8_t>((property_id >> 28) & 0xF);
  if (type == kTypeWString || type == kTypeBinary) return std::min(size, kMaxUserDataSize);
  if (size == 4 || size == 8) return size;
  switch (type) {
    case kTypeContext:
    case kTypeInt32:
    case kTypeFloat:
      return 4;
    default:
      return 8;
  }
}

Property::Property(uint32_t id, uint32_t size, const uint8_t* ptr)
    : id_(id), type_(static_cast<uint8_t>((id >> 28) & 0xF)) {
  if (!Extended()) {
    if (ptr) std::memcpy(data_, ptr, std::min<uint32_t>(8, size));
    return;
  }
  if (ptr && size) extended_.assign(ptr, ptr + size);
  StoreBe32(data_, static_cast<uint32_t>(extended_.size()));
}

Property Property::Context(uint32_t id, uint32_t value) {
  uint8_t be[4];
  StoreBe32(be, value);
  return Property(id, 4, be);
}

Property Property::Int64(uint32_t id, int64_t value) {
  uint8_t be[8];
  for (int i = 0; i < 8; ++i) be[i] = static_cast<uint8_t>(uint64_t(value) >> (56 - 8 * i));
  return Property(id, 8, be);
}

// UTF-16 big-endian with the terminator, as the guest stores wide strings.
Property Property::WString(uint32_t id, const std::string& utf8) {
  std::vector<uint8_t> bytes;
  const size_t max_chars = kMaxUserDataSize / 2 - 1;
  for (size_t i = 0; i < utf8.size() && bytes.size() / 2 < max_chars; ++i) {
    const uint8_t c = static_cast<uint8_t>(utf8[i]);
    const uint16_t ch = c < 0x80 ? c : '?';  // gamertags are ASCII
    bytes.push_back(static_cast<uint8_t>(ch >> 8));
    bytes.push_back(static_cast<uint8_t>(ch));
  }
  bytes.push_back(0);
  bytes.push_back(0);
  return Property(id, static_cast<uint32_t>(bytes.size()), bytes.data());
}

uint32_t Property::ContextValue() const { return LoadBe32(data_); }

// fork Property::Serialize: id (host little-endian) + X_USER_DATA (16 bytes) + extended bytes.
std::string Property::SerializeToBase64() const {
  std::vector<uint8_t> out(4 + 16 + (Extended() ? extended_.size() : 0), 0);
  out[0] = static_cast<uint8_t>(id_);
  out[1] = static_cast<uint8_t>(id_ >> 8);
  out[2] = static_cast<uint8_t>(id_ >> 16);
  out[3] = static_cast<uint8_t>(id_ >> 24);
  out[4] = type_;
  std::memcpy(&out[12], data_, 8);
  if (Extended() && !extended_.empty()) std::memcpy(&out[20], extended_.data(), extended_.size());
  return Base64Encode(out);
}

std::optional<Property> Property::DeserializeBase64(const std::string& b64) {
  const auto in = Base64Decode(b64);
  if (in.size() < 20) return std::nullopt;
  Property p;
  p.id_ = uint32_t(in[0]) | (uint32_t(in[1]) << 8) | (uint32_t(in[2]) << 16) | (uint32_t(in[3]) << 24);
  p.type_ = in[4];
  std::memcpy(p.data_, &in[12], 8);
  if (p.Extended()) {
    const uint32_t size = std::min<uint32_t>(LoadBe32(p.data_), kMaxUserDataSize);
    const size_t available = in.size() - 20;
    const size_t n = std::min<size_t>(size, available);
    p.extended_.assign(in.begin() + 20, in.begin() + 20 + n);
    StoreBe32(p.data_, static_cast<uint32_t>(n));
    StoreBe32(p.data_ + 4, 0);
  }
  return p;
}

void Property::WriteToGuest(X_XUSER_PROPERTY* out) const {
  out->property_id = id_;
  if (Extended()) {
    out->type = type_;
    StoreBe32(out->data, static_cast<uint32_t>(extended_.size()));
    const uint32_t guest_ptr = LoadBe32(out->data + 4);
    if (guest_ptr && !extended_.empty()) {
      std::memcpy(REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(guest_ptr), extended_.data(), extended_.size());
    }
    return;
  }
  out->type = type_;
  std::memset(out->pad2, 0, sizeof(out->pad2));
  std::memcpy(out->data, data_, 8);
}

void StoreProperty(const Property& property) {
  std::lock_guard lock(g_state_mutex);
  g_properties[property.id()] = property;
}

void StoreContext(uint32_t id, uint32_t value) { StoreProperty(Property::Context(id, value)); }

uint32_t GetContextValue(uint32_t id) {
  std::lock_guard lock(g_state_mutex);
  auto it = g_properties.find(id);
  if (it == g_properties.end()) return 0;
  return it->second.ContextValue();
}

// fork UserTracker::AddDefaultProperties / AddDefaultContexts subset. GAME_TYPE defaults to standard (no SPA here to
// say otherwise); a title's own XUserSetContext replaces it.
void AddDefaultProperties(uint64_t xuid, const std::string& gamertag) {
  std::lock_guard lock(g_state_mutex);
  g_properties[XPROPERTY_GAMER_PUID] = Property::Int64(XPROPERTY_GAMER_PUID, static_cast<int64_t>(xuid));
  g_properties[XPROPERTY_GAMER_HOSTNAME] = Property::WString(XPROPERTY_GAMER_HOSTNAME, gamertag);
  g_properties[XPROPERTY_PLATFORM_TYPE] = Property::Context(XPROPERTY_PLATFORM_TYPE, 1);  // int32 by id
  if (!g_properties.count(XCONTEXT_GAME_TYPE)) {
    g_properties[XCONTEXT_GAME_TYPE] = Property::Context(XCONTEXT_GAME_TYPE, 1);
  }
  if (!g_properties.count(XCONTEXT_GAME_MODE)) {
    g_properties[XCONTEXT_GAME_MODE] = Property::Context(XCONTEXT_GAME_MODE, 0);
  }
}

std::vector<Property> AllStoredProperties() {
  std::lock_guard lock(g_state_mutex);
  std::vector<Property> out;
  for (const auto& [id, p] : g_properties) out.push_back(p);
  return out;
}

// --- Ports ------------------------------------------------------------------------------------------------------------

uint16_t MapConnectPort(uint16_t port) {
  std::lock_guard lock(g_state_mutex);
  auto it = g_connect_ports.find(port);
  if (it != g_connect_ports.end()) return it->second;
  return port != 0 && port < 1024 ? static_cast<uint16_t>(port + kLowPortOffset) : port;  // t69
}

uint16_t MapBindPort(uint16_t port) {
  std::lock_guard lock(g_state_mutex);
  auto it = g_bind_ports.find(port);
  if (it != g_bind_ports.end()) return it->second;
  return port != 0 && port < 1024 ? static_cast<uint16_t>(port + kLowPortOffset) : port;  // t69
}

uint16_t UnmapPort(uint16_t port) {
  std::lock_guard lock(g_state_mutex);
  for (const auto* map : {&g_connect_ports, &g_bind_ports}) {
    for (const auto& [guest, host] : *map) {
      if (host == port) return guest;
    }
  }
  return port >= kLowPortOffset && port < kLowPortOffset + 1024 ? static_cast<uint16_t>(port - kLowPortOffset) : port;
}

// --- Routes -----------------------------------------------------------------------------------------------------------

namespace {
SessionJson ParseSession(const json& o) {
  SessionJson s;
  s.id = JHex(o, "id");
  s.xuid = JHex(o, "xuid");
  s.flags = static_cast<uint32_t>(JInt(o, "flags"));
  s.public_slots = static_cast<uint32_t>(JInt(o, "publicSlotsCount"));
  s.private_slots = static_cast<uint32_t>(JInt(o, "privateSlotsCount"));
  s.host_address = JStr(o, "hostAddress");
  s.mac = JHex(o, "macAddress");
  s.port = static_cast<uint16_t>(JInt(o, "port"));
  s.open_public = static_cast<uint32_t>(JInt(o, "openPublicSlotsCount"));
  s.open_private = static_cast<uint32_t>(JInt(o, "openPrivateSlotsCount"));
  s.filled_public = static_cast<uint32_t>(JInt(o, "filledPublicSlotsCount"));
  s.filled_private = static_cast<uint32_t>(JInt(o, "filledPrivateSlotsCount"));
  return s;
}

json XuidArray(const std::vector<uint64_t>& xuids) {
  json a = json::array();
  for (uint64_t x : xuids) a.push_back(Hex(x, 16, false));  // fork to_hex_string: 16 lowercase digits
  return a;
}
}  // namespace

bool FindPlayer(const std::string& ip, PlayerJson* out) {
  json j;
  j["hostAddress"] = ip;
  const auto r = PostJson("players/find", j);
  if (r.status != 201) return false;
  const json o = ParseBody(r);
  out->xuid = JHex(o, "xuid");
  out->machine_id = JHex(o, "machineId");
  out->host_address = JStr(o, "hostAddress");
  out->gamertag = JStr(o, "gamertag");
  out->mac = JHex(o, "macAddress");
  out->session_id = JHex(o, "sessionId");
  out->port = static_cast<uint16_t>(JInt(o, "port"));
  NET_LOG("[NET] player at {}: {} xuid {:016X} mac {} session {:016X}", ip, out->gamertag, out->xuid,
          MacToString(out->mac, false), out->session_id);
  return true;
}

// fork XLiveAPI::XSessionCreate (no XLast database: xlast_src empty). t76: title, media id and version as Xenia
// writes them for LP3 (server /sessions 06/12: "Lost Planet 3", 09C0B498, 0.0.0.5); empty ones made the PC skip ours.
void XSessionCreate(uint64_t session_id, const SessionCreateArgs& args) {
  json j;
  j["sessionId"] = Hex(session_id, 16, false);
  j["xuid"] = Hex(args.xuid, 16, true);
  j["title"] = "Lost Planet 3";
  j["mediaId"] = "09C0B498";
  j["version"] = "0.0.0.5";
  j["flags"] = args.flags;
  j["publicSlotsCount"] = args.public_slots;
  j["privateSlotsCount"] = args.private_slots;
  j["userIndex"] = args.user_index;
  j["hostAddress"] = IpToString(g_online_ip);
  j["macAddress"] = MacToString(g_mac, true);
  j["port"] = kPlayerPort;
  j["xlast_src"] = "";
  PostJson(TitleRoute() + "sessions", j);
}

SessionJson XSessionGet(uint64_t session_id) {
  const auto r = Get(SessionRoute(session_id));
  if (r.status != 200) return {};
  return ParseSession(ParseBody(r));
}

void DeleteSession(uint64_t session_id) {
  Delete(SessionRoute(session_id));
  ClearXnAddrCache();
  std::lock_guard lock(g_state_mutex);
  g_qos_cache.erase(session_id);
}

void SessionModify(uint64_t session_id, uint32_t flags, uint32_t public_slots, uint32_t private_slots) {
  json j;
  j["flags"] = flags;
  j["publicSlotsCount"] = public_slots;
  j["privateSlotsCount"] = private_slots;
  PostJson(SessionRoute(session_id) + "/modify", j);
}

std::vector<SessionJson> SessionSearch(uint32_t proc_index, uint32_t num_results, uint32_t num_users,
                                       uint64_t searcher_xuid, const std::vector<Property>& filters) {
  json j;
  j["searchIndex"] = proc_index;
  j["resultsCount"] = num_results;
  j["numUsers"] = num_users;
  if (searcher_xuid) j["searcher_xuid"] = Hex(searcher_xuid, 16, true);
  json arr = json::array();
  for (const auto& p : filters) arr.push_back(p.SerializeToBase64());
  j["filters"] = arr;
  const auto r = PostJson(TitleRoute() + "sessions/search", j);
  std::vector<SessionJson> out;
  if (r.status != 201) return out;
  const json a = ParseBody(r);
  if (!a.is_array()) return out;
  for (const auto& o : a) out.push_back(ParseSession(o));
  NET_LOG("[NET] search {} -> {} session(s)", proc_index, out.size());
  return out;
}

bool SessionMigrate(uint64_t session_id, uint64_t xuid, SessionJson* out) {
  json j;
  j["xuid"] = Hex(xuid, 16, true);
  j["hostAddress"] = IpToString(g_online_ip);
  j["macAddress"] = MacToString(g_mac, true);
  j["port"] = kPlayerPort;
  const auto r = PostJson(SessionRoute(session_id) + "/migrate", j);
  if (r.status != 201) return false;
  *out = ParseSession(ParseBody(r));
  return true;
}

std::vector<ArbitrationMachine> SessionArbitration(uint64_t session_id) {
  std::vector<ArbitrationMachine> out;
  const auto r = Get(SessionRoute(session_id) + "/arbitration");
  if (r.status != 200) return out;
  const json o = ParseBody(r);
  if (!o.is_object() || !o.contains("machines") || !o["machines"].is_array()) return out;
  for (const auto& m : o["machines"]) {
    ArbitrationMachine machine;
    machine.machine_id = JHex(m, "id");
    if (m.is_object() && m.contains("players") && m["players"].is_array()) {
      for (const auto& p : m["players"]) machine.xuids.push_back(JHex(p, "xuid"));
    }
    out.push_back(std::move(machine));
  }
  return out;
}

// fork XLiveAPI::SessionPropertiesSet. Xenia sends only the SPA matchmaking ids (XMAT filter) plus PUID and HOSTNAME;
// its GET /properties gives the searcher every stored one, so extra ids made Xenia's search drop our sessions (t73:
// Xenia's LP3 session holds these five, ours held ~60 custom ids + presence). No SPA here: the same ids by hand.
// t75: Xenia's LP3 *game* session (flags 0x2D) also holds the matchmaking customs 0x1000000A-0x10000017, 0x1000003E
// and 0x1000003F (server.log 06/12 02:45); with only five ids the PC dropped our game session in t74.
static bool IsXeniaMatchmakingId(uint32_t id) {
  if (id == XPROPERTY_GAMER_PUID || id == XPROPERTY_GAMER_HOSTNAME || id == XPROPERTY_PLATFORM_TYPE ||
      id == XCONTEXT_GAME_TYPE || id == XCONTEXT_GAME_MODE)
    return true;
  return (id >= 0x1000000Au && id <= 0x10000017u) || id == 0x1000003Eu || id == 0x1000003Fu;
}

bool SessionPropertiesSet(uint64_t session_id) {
  json arr = json::array();
  for (const auto& p : AllStoredProperties()) {
    if (IsXeniaMatchmakingId(p.id())) arr.push_back(p.SerializeToBase64());
  }
  json j;
  j["properties"] = arr;
  // lp3-nx t86: the title re-sets the same contexts/properties almost every frame; a host kept the public server
  // busy with ~1 identical POST a second. Only a change (or a new session, or a failed last POST) is sent.
  static std::mutex last_mutex;
  static uint64_t last_session = 0;
  static std::string last_body;
  std::string body = j.dump();
  {
    std::lock_guard<std::mutex> lock(last_mutex);
    if (session_id == last_session && body == last_body) return true;
  }
  const bool ok = PostJson(SessionRoute(session_id) + "/properties", j).status == 201;
  std::lock_guard<std::mutex> lock(last_mutex);
  if (ok) {
    last_session = session_id;
    last_body = std::move(body);
  } else if (session_id == last_session) {
    last_body.clear();
  }
  return ok;
}

std::vector<Property> SessionPropertiesGet(uint64_t session_id, uint32_t query_id) {
  std::vector<Property> out;
  const auto r = Get(SessionRoute(session_id) + "/properties/" + std::to_string(query_id));
  if (r.status != 200) return out;
  const json o = ParseBody(r);
  if (!o.is_object() || !o.contains("properties") || !o["properties"].is_array()) return out;
  for (const auto& s : o["properties"]) {
    if (!s.is_string()) continue;
    auto p = Property::DeserializeBase64(s.get<std::string>());
    if (p) out.push_back(*p);
  }
  return out;
}

void SessionJoinRemote(uint64_t session_id, const std::unordered_map<uint64_t, bool>& members) {
  json xuids = json::array();
  json slots = json::array();
  for (const auto& [xuid, is_private] : members) {
    xuids.push_back(Hex(xuid, 16, false));
    slots.push_back(is_private);
  }
  json j;
  j["xuids"] = xuids;
  j["privateSlots"] = slots;
  PostJson(SessionRoute(session_id) + "/join", j);
}

void SessionLeaveRemote(uint64_t session_id, const std::vector<uint64_t>& xuids) {
  json j;
  j["xuids"] = XuidArray(xuids);
  PostJson(SessionRoute(session_id) + "/leave", j);
}

void SessionPreJoin(uint64_t session_id, const std::set<uint64_t>& xuids) {
  json j;
  j["xuids"] = XuidArray(std::vector<uint64_t>(xuids.begin(), xuids.end()));
  // fork: the session id in upper case on this route only
  PostJson(TitleRoute() + "sessions/" + Hex(session_id, 16, true) + "/prejoin", j);
}

bool QoSPost(uint64_t session_id, const std::vector<uint8_t>& data) {
  const std::string body(data.begin(), data.end());
  return Request("POST", SessionRoute(session_id) + "/qos", &body, true).status == 201;
}

long QoSGet(uint64_t session_id, std::vector<uint8_t>* body) {
  const auto r = Get(SessionRoute(session_id) + "/qos");
  if (r.status == 200 && body) body->assign(r.body.begin(), r.body.end());
  return r.status;
}

static std::vector<uint8_t> g_last_qos;  // t71: the last QoS data the game set, for sessions it never sets

bool UpdateQoSCache(uint64_t session_id, const std::vector<uint8_t>& payload) {
  std::lock_guard lock(g_state_mutex);
  if (!payload.empty()) g_last_qos = payload;
  auto& cached = g_qos_cache[session_id];
  if (cached == payload) return false;
  cached = payload;
  return true;
}

void PostLastQoS(uint64_t session_id, const char* why) {
  std::vector<uint8_t> payload;
  {
    std::lock_guard lock(g_state_mutex);
    if (g_last_qos.empty() || !g_qos_cache[session_id].empty()) return;
    payload = g_last_qos;
    g_qos_cache[session_id] = payload;
  }
  if (LogEnabled()) REXKRNL_INFO("[NET] qos for {:016X} from the last data ({} bytes, {})", session_id, payload.size(), why);
  Dispatch([session_id, payload] { QoSPost(session_id, payload); });
}

uint64_t GetSystemlinkId() {
  std::lock_guard lock(g_state_mutex);
  return g_systemlink_id;
}

void SetSystemlinkId(uint64_t id) {
  std::lock_guard lock(g_state_mutex);
  g_systemlink_id = id;
}

void ClearXnAddrCache() {
  std::lock_guard lock(g_state_mutex);
  g_mac_cache.clear();
  g_session_cache.clear();
}

// fork NetDll_XNetInAddrToXnAddr's cache: one players/find per address.
uint64_t CachedMacFor(uint32_t online_ip, uint64_t* session_id_out) {
  {
    std::lock_guard lock(g_state_mutex);
    auto it = g_mac_cache.find(online_ip);
    if (it != g_mac_cache.end()) {
      if (session_id_out) {
        auto s = g_session_cache.find(online_ip);
        *session_id_out = s == g_session_cache.end() ? 0 : s->second;
      }
      return it->second;
    }
  }
  PlayerJson player;
  const bool found = FindPlayer(IpToString(online_ip), &player);
  std::lock_guard lock(g_state_mutex);
  if (found) {
    if (player.session_id && !g_systemlink_id) g_session_cache[online_ip] = player.session_id;
    if (player.mac) g_mac_cache[online_ip] = player.mac;
  }
  if (session_id_out) {
    auto s = g_session_cache.find(online_ip);
    *session_id_out = s == g_session_cache.end() ? 0 : s->second;
  }
  auto it = g_mac_cache.find(online_ip);
  return it == g_mac_cache.end() ? 0 : it->second;
}

// One long-lived worker runs the background requests in order. libnx has no pthread_detach (std::thread::detach
// throws "Function not implemented" and aborted t66 on session create), so threads are never detached: the worker
// is created once and kept for the life of the process (leaked on purpose: no join at exit).
void Dispatch(std::function<void()> fn) {
  static std::mutex mutex;
  static std::condition_variable cv;
  static std::deque<std::function<void()>> jobs;
  static std::once_flag once;
  std::call_once(once, [] {
    new std::thread([] {
      for (;;) {
        std::function<void()> job;
        {
          std::unique_lock<std::mutex> lock(mutex);
          cv.wait(lock, [] { return !jobs.empty(); });
          job = std::move(jobs.front());
          jobs.pop_front();
        }
        job();
      }
    });
  });
  {
    std::lock_guard<std::mutex> lock(mutex);
    jobs.push_back(std::move(fn));
  }
  cv.notify_one();
}

}  // namespace rex::kernel::xam::netplay
