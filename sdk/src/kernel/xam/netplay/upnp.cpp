/**
 * lp3-nx netplay (2026-12-08): UPnP port forwarding, see upnp.h.
 * Ported from Xenia Canary Netplay kernel/upnp.cc (BSD): discovery with upnpDiscover + UPNP_GetValidIGD, one
 * AddPortMapping per bound port with a lease, retried with a permanent lease when the router only takes those (725),
 * and a periodic refresh of the leases. One worker thread runs every router call, so the game never waits on it.
 */

#include "upnp.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "xlive_api.h"

#if defined(__SWITCH__)
#include <miniupnpc.h>
#include <upnpcommands.h>
#include <upnperrors.h>
#endif

REXCVAR_DEFINE_BOOL(netplay_upnp, true, "Kernel",
                    "lp3-nx netplay: ask the router (UPnP) to forward the ports the game binds, so players on other "
                    "networks can join rooms hosted here");

namespace rex::kernel::xam::netplay {

#if defined(__SWITCH__)
namespace {

constexpr int kLeaseSeconds = 3600;
constexpr auto kRefreshEvery = std::chrono::minutes(25);
constexpr int kOnlyPermanentLeasesSupported = 725;

struct Mapping {
  uint16_t external;
  uint16_t internal;
  bool tcp;
  bool operator<(const Mapping& o) const {
    return std::tie(external, internal, tcp) < std::tie(o.external, o.internal, o.tcp);
  }
};

std::mutex g_mutex;
std::condition_variable g_cv;
std::deque<Mapping> g_queue;
std::set<Mapping> g_mapped;     // forwarded (or failed for good): not asked again
bool g_started = false;
bool g_ready = false;           // IGD found
bool g_failed = false;          // no IGD: drop every request
bool g_permanent = false;       // router only takes lease 0

UPNPUrls g_urls{};
IGDdatas g_data{};
char g_lan_addr[64] = {};

bool Discover() {
  REXKRNL_INFO("[NET] UPnP: searching for the router");
  int error = 0;
  UPNPDev* devices = upnpDiscover(2000, nullptr, nullptr, 0, 0, 2, &error);
  if (!devices) {
    REXKRNL_WARN("[NET] UPnP: no UPnP device answered (error {}); hosting over the internet needs the ports "
                 "forwarded by hand",
                 error);
    return false;
  }
  char wan_addr[64] = {};
  const int status =
      UPNP_GetValidIGD(devices, &g_urls, &g_data, g_lan_addr, sizeof(g_lan_addr), wan_addr, sizeof(wan_addr));
  const std::string desc = devices->descURL ? devices->descURL : "";
  freeUPNPDevlist(devices);
  if (status == UPNP_CONNECTED_IGD || status == UPNP_PRIVATEIP_IGD) {
    REXKRNL_INFO("[NET] UPnP: router {} (status {}), this console {}, router WAN {}", desc, status, g_lan_addr,
                 wan_addr);
    return true;
  }
  REXKRNL_WARN("[NET] UPnP: no usable router (status {})", status);
  if (status != UPNP_NO_IGD) FreeUPNPUrls(&g_urls);
  return false;
}

int AddMapping(uint16_t external, uint16_t internal, bool tcp) {
  char ext[8], in[8], lease[16];
  std::snprintf(ext, sizeof(ext), "%u", unsigned(external));
  std::snprintf(in, sizeof(in), "%u", unsigned(internal));
  std::snprintf(lease, sizeof(lease), "%d", g_permanent ? 0 : kLeaseSeconds);
  const char* proto = tcp ? "TCP" : "UDP";
  int r = UPNP_AddPortMapping(g_urls.controlURL, g_data.first.servicetype, ext, in, g_lan_addr, "lp3-nx Netplay",
                              proto, nullptr, lease);
  if (r == kOnlyPermanentLeasesSupported) {
    g_permanent = true;
    r = UPNP_AddPortMapping(g_urls.controlURL, g_data.first.servicetype, ext, in, g_lan_addr, "lp3-nx Netplay",
                            proto, nullptr, "0");
  }
  if (r == UPNPCOMMAND_SUCCESS) {
    REXKRNL_INFO("[NET] UPnP: forwarded {} {} -> {}:{}{}", proto, external, g_lan_addr, internal,
                 g_permanent ? " (permanent)" : "");
  } else {
    REXKRNL_WARN("[NET] UPnP: forward {} {} -> {}:{} FAILED ({} {})", proto, external, g_lan_addr, internal, r,
                 strupnperror(r) ? strupnperror(r) : "");
  }
  return r;
}

void Worker() {
  const bool ok = Discover();
  {
    std::lock_guard lock(g_mutex);
    g_ready = ok;
    g_failed = !ok;
    if (!ok) g_queue.clear();
  }
  if (!ok) return;
  auto next_refresh = std::chrono::steady_clock::now() + kRefreshEvery;
  for (;;) {
    Mapping m{};
    bool refresh = false;
    {
      std::unique_lock lock(g_mutex);
      g_cv.wait_until(lock, next_refresh, [] { return !g_queue.empty(); });
      if (!g_queue.empty()) {
        m = g_queue.front();
        g_queue.pop_front();
      } else {
        refresh = true;
      }
    }
    if (refresh) {
      next_refresh = std::chrono::steady_clock::now() + kRefreshEvery;
      if (g_permanent) continue;
      std::set<Mapping> all;
      {
        std::lock_guard lock(g_mutex);
        all = g_mapped;
      }
      for (const auto& x : all) AddMapping(x.external, x.internal, x.tcp);  // renews the lease
      continue;
    }
    AddMapping(m.external, m.internal, m.tcp);
  }
}

}  // namespace

void UpnpStart() {
  if (!REXCVAR_GET(netplay_upnp)) {
    REXKRNL_INFO("[NET] UPnP: off (netplay_upnp = false)");
    return;
  }
  std::lock_guard lock(g_mutex);
  if (g_started) return;
  g_started = true;
  // libnx has no pthread_detach: std::thread::detach throws "Function not implemented" and std::terminate ends the
  // game (t84 crash; same as t66 in xlive_api.cpp). One worker for the whole run, never joined or detached.
  new std::thread(Worker);
}

void UpnpOpenPort(uint16_t guest_port, uint16_t host_port, bool tcp) {
  if (!REXCVAR_GET(netplay_upnp) || guest_port == 0) return;
  std::lock_guard lock(g_mutex);
  if (!g_started || g_failed) return;
  for (const uint16_t external : {guest_port, host_port}) {
    const Mapping m{external, host_port, tcp};
    if (!g_mapped.insert(m).second) continue;  // already asked
    g_queue.push_back(m);
    if (host_port == guest_port) break;
  }
  g_cv.notify_one();
}

#else  // PC build: no router calls

void UpnpStart() {}
void UpnpOpenPort(uint16_t, uint16_t, bool) {}

#endif

}  // namespace rex::kernel::xam::netplay
