/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

// Disable warnings about unused parameters for kernel functions
#pragma GCC diagnostic ignored "-Wunused-parameter"

#include <cerrno>
#include <cstring>
#include <random>

#if REX_PLATFORM_MAC
#include <sys/select.h>
#endif

#include <rex/cvar.h>
#include <rex/chrono/clock.h>
#include <rex/kernel/xam/module.h>
#include <rex/kernel/xam/private.h>
#include <rex/kernel/xboxkrnl/error.h>
#include <rex/kernel/xboxkrnl/threading.h>
#include <rex/logging.h>
#include <rex/hook.h>
#include <rex/types.h>
#include <rex/string.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xevent.h>
#include <rex/system/xsocket.h>
#include <rex/system/xthread.h>
#include <rex/system/xtypes.h>

#include <algorithm>
#include <atomic>
#if defined(__SWITCH__)
#include <poll.h>
#endif
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "netplay/xlive_api.h"  // lp3-nx netplay

#if REX_PLATFORM_WIN32
// NOTE: must be included last as it expects windows.h to already be included.
#define _WINSOCK_DEPRECATED_NO_WARNINGS  // inet_addr
#include <winsock2.h>                    // NOLINT(build/include_order)
#elif REX_PLATFORM_LINUX || REX_PLATFORM_MAC
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <sys/socket.h>
#endif

REXCVAR_DECLARE(bool, net_offline_sockets);  // system/xsocket.cpp (port 55)

namespace rex {
namespace kernel {
namespace xam {
using namespace rex::system;
using namespace rex::system::xam;

// https://github.com/G91/TitanOffLine/blob/1e692d9bb9dfac386d08045ccdadf4ae3227bb5e/xkelib/xam/xamNet.h
enum {
  XNCALLER_INVALID = 0x0,
  XNCALLER_TITLE = 0x1,
  XNCALLER_SYSAPP = 0x2,
  XNCALLER_XBDM = 0x3,
  XNCALLER_TEST = 0x4,
  NUM_XNCALLER_TYPES = 0x4,
};

// https://github.com/pmrowla/hl2sdk-csgo/blob/master/common/xbox/xboxstubs.h
typedef struct {
  // FYI: IN_ADDR should be in network-byte order.
  in_addr ina;                    // IP address (zero if not static/DHCP)
  in_addr inaOnline;              // Online IP address (zero if not online)
  rex::be<uint16_t> wPortOnline;  // Online port
  uint8_t abEnet[6];              // Ethernet MAC address
  uint8_t abOnline[20];           // Online identification
} XNADDR;

typedef struct {
  rex::be<int32_t> status;
  rex::be<uint32_t> cina;
  in_addr aina[8];
} XNDNS;

typedef struct {
  uint8_t flags;
  uint8_t reserved;
  rex::be<uint16_t> probes_xmit;
  rex::be<uint16_t> probes_recv;
  rex::be<uint16_t> data_len;
  rex::be<uint32_t> data_ptr;
  rex::be<uint16_t> rtt_min_in_msecs;
  rex::be<uint16_t> rtt_med_in_msecs;
  rex::be<uint32_t> up_bits_per_sec;
  rex::be<uint32_t> down_bits_per_sec;
} XNQOSINFO;

typedef struct {
  rex::be<uint32_t> count;
  rex::be<uint32_t> count_pending;
  XNQOSINFO info[1];
} XNQOS;

struct Xsockaddr_t {
  rex::be<uint16_t> sa_family;
  char sa_data[14];
};

struct X_WSADATA {
  rex::be<uint16_t> version;
  rex::be<uint16_t> version_high;
  char description[256 + 1];
  char system_status[128 + 1];
  rex::be<uint16_t> max_sockets;
  rex::be<uint16_t> max_udpdg;
  rex::be<uint32_t> vendor_info_ptr;
};

struct XWSABUF {
  rex::be<uint32_t> len;
  rex::be<uint32_t> buf_ptr;
};

struct XWSAOVERLAPPED {
  rex::be<uint32_t> internal;
  rex::be<uint32_t> internal_high;
  union {
    struct {
      rex::be<uint32_t> low;
      rex::be<uint32_t> high;
    } offset;  // must be named to avoid GCC error
    rex::be<uint32_t> pointer;
  };
  rex::be<uint32_t> event_handle;
};

void LoadSockaddr(const uint8_t* ptr, sockaddr* out_addr) {
  out_addr->sa_family = memory::load_and_swap<uint16_t>(ptr + 0);
  switch (out_addr->sa_family) {
    case AF_INET: {
      auto in_addr = reinterpret_cast<sockaddr_in*>(out_addr);
      in_addr->sin_port = memory::load_and_swap<uint16_t>(ptr + 2);
      // Maybe? Depends on type.
      in_addr->sin_addr.s_addr = *(uint32_t*)(ptr + 4);
      break;
    }
    default:
      assert_unhandled_case(out_addr->sa_family);
      break;
  }
}

void StoreSockaddr(const sockaddr& addr, uint8_t* ptr) {
  switch (addr.sa_family) {
    case AF_UNSPEC:
      std::memset(ptr, 0, sizeof(addr));
      break;
    case AF_INET: {
      auto& in_addr = reinterpret_cast<const sockaddr_in&>(addr);
      memory::store_and_swap<uint16_t>(ptr + 0, in_addr.sin_family);
      memory::store_and_swap<uint16_t>(ptr + 2, in_addr.sin_port);
      // Maybe? Depends on type.
      memory::store_and_swap<uint32_t>(ptr + 4, in_addr.sin_addr.s_addr);
      break;
    }
    default:
      assert_unhandled_case(addr.sa_family);
      break;
  }
}

// https://github.com/joolswills/mameox/blob/master/MAMEoX/Sources/xbox_Network.cpp#L136
struct XNetStartupParams {
  uint8_t cfgSizeOfStruct;
  uint8_t cfgFlags;
  uint8_t cfgSockMaxDgramSockets;
  uint8_t cfgSockMaxStreamSockets;
  uint8_t cfgSockDefaultRecvBufsizeInK;
  uint8_t cfgSockDefaultSendBufsizeInK;
  uint8_t cfgKeyRegMax;
  uint8_t cfgSecRegMax;
  uint8_t cfgQosDataLimitDiv4;
  uint8_t cfgQosProbeTimeoutInSeconds;
  uint8_t cfgQosProbeRetries;
  uint8_t cfgQosSrvMaxSimultaneousResponses;
  uint8_t cfgQosPairWaitTimeInSeconds;
};

XNetStartupParams xnet_startup_params = {};

bool FakeLive();                                                             // xam_user.cpp (xam_fake_live)
void LiveTrace(const char* what, uint32_t a, uint32_t b, uint32_t result);  // xam_user.cpp

u32 NetDll_XNetStartup_entry(u32 caller, ppc_ptr_t<XNetStartupParams> params) {
  if (params) {
    assert_true(params->cfgSizeOfStruct == sizeof(XNetStartupParams));
    std::memcpy(&xnet_startup_params, params, sizeof(XNetStartupParams));
  }

  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");

  /*
  if (!xam->xnet()) {
    auto xnet = new XNet(REX_KERNEL_STATE());
    xnet->Initialize();

    xam->set_xnet(xnet);
  }
  */

  return 0;
}

// lp3-nx (12/12, from lp2-nx t50): XNetStartupEx was a bare stub: REX_STUB leaves r3 as the caller argument, a nonzero
// "error". LP3 calls it twice per boot. As Xenia Canary Netplay: the same as XNetStartup.
u32 NetDll_XNetStartupEx_entry(u32 caller, ppc_ptr_t<XNetStartupParams> params, u32 version_req) {
  (void)version_req;
  return NetDll_XNetStartup_entry(caller, params);
}

// lp3-nx (from lp2-nx t50): also a bare stub before (garbage r3, port never written). Xenia Canary Netplay gives 3074.
u32 NetDll_XNetGetSystemLinkPort_entry(u32 caller, mapped_u16 port) {
  (void)caller;
  if (port) *port = 3074;
  return X_ERROR_SUCCESS;
}

u32 NetDll_XNetCleanup_entry(u32 caller, mapped_void params) {
  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");
  // auto xnet = xam->xnet();
  // xam->set_xnet(nullptr);

  // TODO: Shut down and delete.
  // delete xnet;

  return 0;
}

u32 NetDll_XNetGetOpt_entry(u32 one, u32 option_id, mapped_void buffer_ptr,
                            mapped_u32 buffer_size) {
  assert_true(one == 1);
  switch (option_id) {
    case 1:
      if (*buffer_size < sizeof(XNetStartupParams)) {
        *buffer_size = sizeof(XNetStartupParams);
        return 0x2738;  // WSAEMSGSIZE
      }
      std::memcpy(buffer_ptr, &xnet_startup_params, sizeof(XNetStartupParams));
      return 0;
    default:
      REXKRNL_ERROR("NetDll_XNetGetOpt: option {} unimplemented", option_id);
      return 0x2726;  // WSAEINVAL
  }
}

#ifdef __SWITCH__
extern "C" void randomGet(void* buf, size_t len);  // libnx <switch/kernel/random.h>
#endif

u32 NetDll_XNetRandom_entry(u32 caller, mapped_void buffer_ptr, u32 length) {
  // lp3-nx 2026-11-30: real random bytes, as Xenia does. The old constant 0xBB fill gave every
  // actor GUID the game creates (appCreateGuid) the same value; UE3 checkpoints store actors by
  // GUID, so a reload mixed them up (Lost Planet 3: respawn inside the rock at the ice-cave entrance).
  auto* out = reinterpret_cast<uint8_t*>(static_cast<void*>(buffer_ptr));
#ifdef __SWITCH__
  // lp3-nx (2026-12-03): the system's generator. devkitA64's std::random_device has no entropy source (its
  // c++config.h defines none): it is an mt19937 with the fixed seed 5489, so every start and every thread drew the
  // same bytes, and the GUIDs differed within one run only.
  randomGet(out, length);
#else
  thread_local std::random_device rd;
  for (u32 i = 0; i < length; i += 4) {
    uint32_t v = rd();
    std::memcpy(out + i, &v, std::min<u32>(4, length - i));
  }
#endif

  return 0;
}

u32 NetDll_WSAStartup_entry(u32 caller, u16 version, ppc_ptr_t<X_WSADATA> data_ptr) {
// TODO(benvanik): abstraction layer needed.
#if REX_PLATFORM_WIN32
  WSADATA wsaData;
  ZeroMemory(&wsaData, sizeof(WSADATA));
  int ret = WSAStartup(version, &wsaData);

  auto data_out = REX_KERNEL_MEMORY()->TranslateVirtual(data_ptr.guest_address());

  if (data_ptr) {
    data_ptr->version = wsaData.wVersion;
    data_ptr->version_high = wsaData.wHighVersion;
    std::memcpy(&data_ptr->description, wsaData.szDescription, 0x100);
    std::memcpy(&data_ptr->system_status, wsaData.szSystemStatus, 0x80);
    data_ptr->max_sockets = wsaData.iMaxSockets;
    data_ptr->max_udpdg = wsaData.iMaxUdpDg;

    // Some games (5841099F) want this value round-tripped - they'll compare if
    // it changes and bugcheck if it does.
    uint32_t vendor_ptr = memory::load_and_swap<uint32_t>(data_out + 0x190);
    memory::store_and_swap<uint32_t>(data_out + 0x190, vendor_ptr);
  }
#else
  int ret = 0;
  if (data_ptr) {
    // Guess these values!
    data_ptr->version = version;
    data_ptr->description[0] = '\0';
    data_ptr->system_status[0] = '\0';
    data_ptr->max_sockets = 100;
    data_ptr->max_udpdg = 1024;
  }
#endif

  // DEBUG
  /*
  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");
  if (!xam->xnet()) {
    auto xnet = new XNet(REX_KERNEL_STATE());
    xnet->Initialize();

    xam->set_xnet(xnet);
  }
  */

  return ret;
}

// lp3-nx (12/12, from lp2-nx t51, proven there: the stub broke the profile/save with netplay on): WSAStartupEx was a
// bare stub (garbage r3 back). Xenia Canary Netplay: WSAStartupEx = WSAStartup.
u32 NetDll_WSAStartupEx_entry(u32 caller, u16 version, ppc_ptr_t<X_WSADATA> data_ptr, u32 version_req) {
  (void)version_req;
  return NetDll_WSAStartup_entry(caller, version, data_ptr);
}

u32 NetDll_WSACleanup_entry(u32 caller) {
  // This does nothing. Xenia needs WSA running.
  return 0;
}

u32 NetDll_WSAGetLastError_entry() {
  return XThread::GetLastError();
}

u32 NetDll_WSARecvFrom_entry(u32 caller, u32 socket, ppc_ptr_t<XWSABUF> buffers_ptr,
                             u32 buffer_count, mapped_u32 num_bytes_recv, mapped_u32 flags_ptr,
                             ppc_ptr_t<XSOCKADDR_IN> from_addr,
                             ppc_ptr_t<XWSAOVERLAPPED> overlapped_ptr,
                             mapped_void completion_routine_ptr) {
  if (overlapped_ptr) {
    // auto evt = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(
    //    overlapped_ptr->event_handle);

    // if (evt) {
    //  //evt->Set(0, false);
    //}
  }

  // we're not going to be receiving packets any time soon
  // return error so we don't wait on that - Cancerous
  return -1;
}

// If the socket is a VDP socket, buffer 0 is the game data length, and buffer 1
// is the unencrypted game data.
u32 NetDll_WSASendTo_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XWSABUF> buffers,
                           u32 num_buffers, mapped_u32 num_bytes_sent, u32 flags,
                           ppc_ptr_t<XSOCKADDR_IN> to_ptr, u32 to_len,
                           ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void completion_routine) {
  assert(!overlapped);
  assert(!completion_routine);

  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  // Our sockets implementation doesn't support multiple buffers, so we need
  // to combine the buffers the game has given us!
  std::vector<uint8_t> combined_buffer_mem;
  uint32_t combined_buffer_size = 0;
  uint32_t combined_buffer_offset = 0;
  for (uint32_t i = 0; i < num_buffers; i++) {
    combined_buffer_size += buffers[i].len;
    combined_buffer_mem.resize(combined_buffer_size);
    uint8_t* combined_buffer = combined_buffer_mem.data();

    std::memcpy(combined_buffer + combined_buffer_offset,
                REX_KERNEL_MEMORY()->TranslateVirtual(buffers[i].buf_ptr), buffers[i].len);
    combined_buffer_offset += buffers[i].len;
  }

  N_XSOCKADDR_IN native_to(to_ptr);
  socket->SendTo(combined_buffer_mem.data(), combined_buffer_size, flags, &native_to, to_len);

  // TODO: Instantly complete overlapped

  return 0;
}

u32 NetDll_WSAWaitForMultipleEvents_entry(u32 num_events, mapped_u32 events, u32 wait_all,
                                          u32 timeout, u32 alertable) {
  if (num_events > 64) {
    XThread::SetLastError(87);  // ERROR_INVALID_PARAMETER
    return ~0u;
  }

  uint64_t timeout_wait = (uint64_t)timeout;

  X_STATUS result = 0;
  do {
    result = xboxkrnl::xeNtWaitForMultipleObjectsEx(num_events, events, wait_all, 1, alertable,
                                                    timeout != -1 ? &timeout_wait : nullptr);
  } while (result == X_STATUS_ALERTED);

  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return ~0u;
  }
  return 0;
}

u32 NetDll_WSACreateEvent_entry() {
  XEvent* ev = new XEvent(REX_KERNEL_STATE());
  ev->Initialize(true, false);
  return ev->handle();
}

u32 NetDll_WSACloseEvent_entry(u32 event_handle) {
  X_STATUS result = REX_KERNEL_OBJECTS()->ReleaseHandle(event_handle);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

u32 NetDll_WSAResetEvent_entry(u32 event_handle) {
  X_STATUS result = xboxkrnl::xeNtClearEvent(event_handle);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

u32 NetDll_WSASetEvent_entry(u32 event_handle) {
  X_STATUS result = xboxkrnl::xeNtSetEvent(event_handle, nullptr);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

struct XnAddrStatus {
  // Address acquisition is not yet complete
  static const uint32_t XNET_GET_XNADDR_PENDING = 0x00000000;
  // XNet is uninitialized or no debugger found
  static const uint32_t XNET_GET_XNADDR_NONE = 0x00000001;
  // Host has ethernet address (no IP address)
  static const uint32_t XNET_GET_XNADDR_ETHERNET = 0x00000002;
  // Host has statically assigned IP address
  static const uint32_t XNET_GET_XNADDR_STATIC = 0x00000004;
  // Host has DHCP assigned IP address
  static const uint32_t XNET_GET_XNADDR_DHCP = 0x00000008;
  // Host has PPPoE assigned IP address
  static const uint32_t XNET_GET_XNADDR_PPPOE = 0x00000010;
  // Host has one or more gateways configured
  static const uint32_t XNET_GET_XNADDR_GATEWAY = 0x00000020;
  // Host has one or more DNS servers configured
  static const uint32_t XNET_GET_XNADDR_DNS = 0x00000040;
  // Host is currently connected to online service
  static const uint32_t XNET_GET_XNADDR_ONLINE = 0x00000080;
  // Network configuration requires troubleshooting
  static const uint32_t XNET_GET_XNADDR_TROUBLESHOOT = 0x00008000;
};

// --- lp3-nx netplay (2026-12-03): ported from Xenia Canary Netplay xam_net.cc. Only while netplay_api_address is
// set; with it empty every function below answers exactly as before.

namespace {

namespace np = rex::kernel::xam::netplay;

constexpr uint8_t kQosInfoComplete = 0x01;
constexpr uint8_t kQosInfoTargetContacted = 0x02;
constexpr uint8_t kQosInfoDataReceived = 0x08;
constexpr uint8_t kQosInfoPartialComplete = 0x10;
constexpr uint32_t kQosListenSetData = 0x04;
constexpr uint32_t kWsaEinval = 10022;
constexpr uint32_t kWsaEacces = 10013;
constexpr uint32_t kQosBitsPerSec = 5u * 1024 * 1024;  // fork: 5_MiB

np::X_XNADDR* NpAddr(XNADDR* addr) { return reinterpret_cast<np::X_XNADDR*>(addr); }

// The old REX_EXPORT_STUB: a warning, and r3 (the caller argument) left as the result.
u32 KeepStub(const char* name, u32 caller) {
  REXKRNL_WARN("{} STUB", name);
  return caller;
}

// lp3-nx t71: capped trace of the game's socket calls while netplay_log is on.
std::atomic<uint32_t> g_trace_lines{0};
bool NetTrace() { return np::LogEnabled() && g_trace_lines.fetch_add(1) < 1500; }
std::string HexHead(const uint8_t* p, uint32_t n) {
  std::string s;
  static const char* kHex = "0123456789ABCDEF";
  for (uint32_t i = 0; i < n && i < 48; ++i) { s += kHex[p[i] >> 4]; s += kHex[p[i] & 15]; }
  return s;
}

void SetGuestEvent(uint32_t event_handle) {
  if (!event_handle) return;
  auto ev = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(event_handle);
  if (ev) ev->Set(0, false);
}

// One lookup thread per XNQOS. XNetQosRelease while it runs only flags it; the thread frees the memory when done.
struct QosLookupState {
  std::atomic<bool> cancelled{false};
  std::atomic<bool> done{false};
};
std::mutex g_qos_mutex;
std::map<uint32_t, std::shared_ptr<QosLookupState>> g_qos_lookups;

void FreeQos(uint32_t qos_address) {
  auto* mem = REX_KERNEL_MEMORY();
  auto* qos = mem->TranslateVirtual<XNQOS*>(qos_address);
  for (uint32_t i = 0; i < qos->count; ++i) {
    const XNQOSINFO& info = qos->info[i];
    if (info.data_ptr && (info.flags & kQosInfoDataReceived)) mem->SystemHeapFree(info.data_ptr);
  }
  mem->SystemHeapFree(qos_address);
}

u32 NetplayQosLookup(u32 num_remote_consoles, u32 session_ids_ptrs, u32 num_gateways, u32 probes_count,
                     u32 event_handle, mapped_u32 qos_ptr) {
  if (!qos_ptr) return kWsaEacces;
  auto* mem = REX_KERNEL_MEMORY();
  std::vector<uint64_t> session_ids;
  if (session_ids_ptrs) {
    const auto* ptrs = mem->TranslateVirtual<rex::be<uint32_t>*>(session_ids_ptrs);
    for (uint32_t i = 0; i < num_remote_consoles; ++i) {
      session_ids.push_back(np::XnkidToUint64(mem->TranslateVirtual<np::X_XNKID*>(ptrs[i])));
    }
  }
  const uint32_t count = num_remote_consoles + num_gateways;
  const uint32_t size = sizeof(XNQOS) + sizeof(XNQOSINFO) * count;
  const uint32_t qos_address = mem->SystemHeapAlloc(size);
  if (!qos_address) return X_ERROR_FUNCTION_FAILED;
  auto* qos = mem->TranslateVirtual<XNQOS*>(qos_address);
  std::memset(qos, 0, size);
  *qos_ptr = qos_address;
  // fork: 415707D1 needs count_pending != 0 on return.
  qos->count_pending = count;

  auto state = std::make_shared<QosLookupState>();
  {
    std::lock_guard<std::mutex> lock(g_qos_mutex);
    g_qos_lookups[qos_address] = state;
  }
  const uint32_t probes = probes_count;
  auto run = [qos_address, session_ids, count, probes, event_handle, state] {
    auto* mem = REX_KERNEL_MEMORY();
    auto* qos = mem->TranslateVirtual<XNQOS*>(qos_address);
    for (uint32_t i = 0; i < count && !state->cancelled; ++i) {
      XNQOSINFO& info = qos->info[i];
      std::vector<uint8_t> body;
      const long code = i < session_ids.size() ? np::QoSGet(session_ids[i], &body) : 204;
      if (code == 200 && !body.empty() && !state->cancelled) {
        const uint16_t len = static_cast<uint16_t>(std::min<size_t>(body.size(), 0xFFFF));
        const uint32_t data_ptr = mem->SystemHeapAlloc(len);
        if (data_ptr) {
          std::memcpy(mem->TranslateVirtual<uint8_t*>(data_ptr), body.data(), len);
          info.data_ptr = data_ptr;
          info.data_len = len;
          info.flags = info.flags | kQosInfoDataReceived;
        }
      }
      // fork: 415607DD / 415607D4 expect the probe counts.
      info.probes_xmit = static_cast<uint16_t>(probes);
      info.probes_recv = static_cast<uint16_t>(probes);
      info.rtt_min_in_msecs = 10;
      info.rtt_med_in_msecs = 10;
      info.up_bits_per_sec = kQosBitsPerSec;
      info.down_bits_per_sec = kQosBitsPerSec;
      info.flags = info.flags | kQosInfoComplete | kQosInfoTargetContacted;
      qos->count_pending = qos->count_pending ? qos->count_pending - 1 : 0;
      qos->count = qos->count + 1;
      if (np::LogEnabled()) {  // t71
        const uint32_t dlen = info.data_ptr ? uint32_t(info.data_len) : 0;
        REXKRNL_INFO("[NET] qos result {}: session {:016X} http {} flags {:02X} data {} bytes {} rtt {} probes {}/{}",
                     i, i < session_ids.size() ? session_ids[i] : 0, code, uint32_t(info.flags), dlen,
                     dlen ? HexHead(mem->TranslateVirtual<uint8_t*>(info.data_ptr), dlen) : std::string("-"),
                     uint32_t(info.rtt_med_in_msecs), uint32_t(info.probes_recv), uint32_t(info.probes_xmit));
      }
    }
    if (qos->count > 0 && !state->cancelled) SetGuestEvent(event_handle);
    std::lock_guard<std::mutex> lock(g_qos_mutex);
    state->done = true;
    if (state->cancelled) {
      FreeQos(qos_address);
      g_qos_lookups.erase(qos_address);
    }
  };
  if (np::LogEnabled()) {
    REXKRNL_INFO("[NET] XNetQosLookup: {} console(s), {} gateway(s), {} probe(s)", uint32_t(num_remote_consoles),
                 uint32_t(num_gateways), probes);
  }
  // fork: 5345081A wants the results on return when probes_count is 0.
  if (probes) {
    np::Dispatch(run);
  } else {
    run();
  }
  return X_ERROR_SUCCESS;
}

}  // namespace

u32 NetDll_XNetGetTitleXnAddr_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr) {
  if (np::Enabled()) {  // lp3-nx netplay: the console's real address (fork IpGetConsoleXnAddr)
    np::EnsureInit();
    np::IpGetConsoleXnAddr(NpAddr(addr_ptr.host_address()));
    return XnAddrStatus::XNET_GET_XNADDR_ETHERNET | XnAddrStatus::XNET_GET_XNADDR_STATIC |
           XnAddrStatus::XNET_GET_XNADDR_GATEWAY | XnAddrStatus::XNET_GET_XNADDR_DNS |
           XnAddrStatus::XNET_GET_XNADDR_ONLINE;
  }
  // Just return a loopback address atm.
  addr_ptr->ina.s_addr = htonl(INADDR_LOOPBACK);
  addr_ptr->inaOnline.s_addr = 0;
  addr_ptr->wPortOnline = 0;

  // TODO(gibbed): A proper mac address.
  // RakNet's 360 version appears to depend on abEnet to create "random" 64-bit
  // numbers. A zero value will cause RakPeer::Startup to fail. This causes
  // 58411436 to crash on startup.
  // The 360-specific code is scrubbed from the RakNet repo, but there's still
  // traces of what it's doing which match the game code.
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L382
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L4527
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L4467
  // "Mac address is a poor solution because you can't have multiple connections
  // from the same system"
  std::memset(addr_ptr->abEnet, 0xCC, 6);

  std::memset(addr_ptr->abOnline, 0, 20);

  if (FakeLive()) {  // lp3-nx probe: an address that is up and online
    const uint32_t status = XnAddrStatus::XNET_GET_XNADDR_ETHERNET | XnAddrStatus::XNET_GET_XNADDR_STATIC |
                            XnAddrStatus::XNET_GET_XNADDR_GATEWAY | XnAddrStatus::XNET_GET_XNADDR_DNS |
                            XnAddrStatus::XNET_GET_XNADDR_ONLINE;
    LiveTrace("XNetGetTitleXnAddr", 0, 0, status);
    return status;
  }
  return XnAddrStatus::XNET_GET_XNADDR_STATIC;
}

u32 NetDll_XNetGetDebugXnAddr_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr) {
  addr_ptr.Zero();

  // XNET_GET_XNADDR_NONE causes caller to gracefully return.
  return XnAddrStatus::XNET_GET_XNADDR_NONE;
}

u32 NetDll_XNetXnAddrToMachineId_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr, mapped_u32 id_ptr) {
  if (np::Enabled()) {  // lp3-nx netplay (fork): 64-bit machine id from the MAC
    auto* id64 = reinterpret_cast<rex::be<uint64_t>*>(id_ptr.host_address());
    if (id64) *id64 = 0;
    const auto* addr = NpAddr(addr_ptr.host_address());
    if (!addr || !addr->inaOnline || !addr->wPortOnline) return kWsaEinval;
    uint64_t mac = 0;
    for (int i = 0; i < 6; ++i) mac = (mac << 8) | addr->abEnet[i];
    if (id64) *id64 = np::MachineIdFromMac(mac);
    return X_ERROR_SUCCESS;
  }
  if (FakeLive()) {  // lp3-nx probe: a machine id from the profile's XUID
    *id_ptr = uint32_t(REX_KERNEL_STATE()->user_profile()->xuid());
    LiveTrace("XNetXnAddrToMachineId", 0, 0, 0);
    return 0;
  }
  // Tell the caller we're not signed in to live (non-zero ret)
  return 1;
}

void NetDll_XNetInAddrToString_entry(u32 caller, u32 in_addr, mapped_string string_out,
                                     u32 string_size) {
  if (np::Enabled()) {  // lp3-nx netplay
    rex::string::copy_truncating(string_out, np::IpToString(in_addr).c_str(), string_size);
    return;
  }
  rex::string::copy_truncating(string_out, "666.666.666.666", string_size);
}

// This converts a XNet address to an IN_ADDR. The IN_ADDR is used for
// subsequent socket calls (like a handle to a XNet address)
u32 NetDll_XNetXnAddrToInAddr_entry(u32 caller, ppc_ptr_t<XNADDR> xn_addr, mapped_void xid,
                                    mapped_void in_addr) {
  if (np::Enabled()) {  // lp3-nx netplay (fork, Xbox Live mode): our MAC -> our address, else inaOnline
    auto* out = static_cast<rex::be<uint32_t>*>(in_addr.host_address());
    const auto* addr = NpAddr(xn_addr.host_address());
    if (!out || !addr) return kWsaEinval;
    uint8_t mac[6];
    np::MacBytes(mac);
    if (std::memcmp(mac, addr->abEnet, 6) == 0) {
      *out = np::LocalIp() ? np::LocalIp() : np::kLoopback;
    } else {
      *out = uint32_t(addr->inaOnline);
    }
    return X_ERROR_SUCCESS;
  }
  return 1;
}

// Does the reverse of the above.
// FIXME: Arguments may not be correct.
u32 NetDll_XNetInAddrToXnAddr_entry(u32 caller, u32 in_addr, ppc_ptr_t<XNADDR> xn_addr, mapped_void xid) {
  if (!np::Enabled()) return 1;
  // lp3-nx netplay (fork): the address of a player the server knows, with its MAC and session.
  auto* out = NpAddr(xn_addr.host_address());
  auto* kid = static_cast<np::X_XNKID*>(xid.host_address());
  if (out) std::memset(out, 0, sizeof(np::X_XNADDR));
  if (kid) std::memset(kid, 0, sizeof(np::X_XNKID));
  if (!out) return kWsaEinval;
  const uint32_t ip = in_addr;
  if (ip == np::kLoopback || ip == np::kBroadcast || (np::LocalIp() && ip == np::LocalIp())) {
    np::IpGetConsoleXnAddr(out);
    return X_ERROR_SUCCESS;
  }
  out->ina = ip;
  out->inaOnline = ip;
  out->wPortOnline = np::kPlayerPort;
  out->abOnline[16] = 1;  // Xbox 360
  uint64_t session_id = 0;
  const uint64_t mac = np::CachedMacFor(ip, &session_id);
  for (int i = 0; i < 6; ++i) out->abEnet[i] = static_cast<uint8_t>(mac >> (40 - 8 * i));
  if (kid && session_id) np::Uint64ToXnkid(session_id, kid);
  if (np::LogEnabled()) {
    REXKRNL_INFO("[NET] XNetInAddrToXnAddr {} -> mac {} session {:016X}", np::IpToString(ip),
                 np::MacToString(mac, true), session_id);
  }
  return X_ERROR_SUCCESS;
}

// https://www.google.com/patents/WO2008112448A1?cl=en
// Reserves a port for use by system link
u32 NetDll_XNetSetSystemLinkPort_entry(u32 caller, u32 port) {
  return 1;
}

// https://github.com/ILOVEPIE/Cxbx-Reloaded/blob/master/src/CxbxKrnl/EmuXOnline.h#L39
struct XEthernetStatus {
  static const uint32_t XNET_ETHERNET_LINK_ACTIVE = 0x01;
  static const uint32_t XNET_ETHERNET_LINK_100MBPS = 0x02;
  static const uint32_t XNET_ETHERNET_LINK_10MBPS = 0x04;
  static const uint32_t XNET_ETHERNET_LINK_FULL_DUPLEX = 0x08;
  static const uint32_t XNET_ETHERNET_LINK_HALF_DUPLEX = 0x10;
};

u32 NetDll_XNetGetEthernetLinkStatus_entry(u32 caller) {
  if (FakeLive()) {  // lp3-nx probe: the cable is in
    const uint32_t status = XEthernetStatus::XNET_ETHERNET_LINK_ACTIVE | XEthernetStatus::XNET_ETHERNET_LINK_100MBPS |
                            XEthernetStatus::XNET_ETHERNET_LINK_FULL_DUPLEX;
    LiveTrace("XNetGetEthernetLinkStatus", 0, 0, status);
    return status;
  }
  return 0;
}

u32 NetDll_XNetDnsLookup_entry(u32 caller, mapped_string host, u32 event_handle, mapped_u32 pdns) {
  // TODO(gibbed): actually implement this
  if (pdns) {
    auto dns_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(XNDNS));
    auto dns = REX_KERNEL_MEMORY()->TranslateVirtual<XNDNS*>(dns_guest);
    dns->status = 1;  // non-zero = error
    *pdns = dns_guest;
  }
  if (event_handle) {
    auto ev = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(event_handle);
    assert_not_null(ev);
    ev->Set(0, false);
  }
  return 0;
}

u32 NetDll_XNetDnsRelease_entry(u32 caller, ppc_ptr_t<XNDNS> dns) {
  if (!dns) {
    return X_STATUS_INVALID_PARAMETER;
  }
  REX_KERNEL_MEMORY()->SystemHeapFree(dns.guest_address());
  return 0;
}

u32 NetDll_XNetQosServiceLookup_entry(u32 caller, u32 flags, u32 event_handle, mapped_u32 pqos) {
  if (np::Enabled() && pqos) {  // lp3-nx netplay (fork): the service answers at once
    const uint32_t qos_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(XNQOS));
    if (!qos_guest) return X_ERROR_FUNCTION_FAILED;
    auto* qos = REX_KERNEL_MEMORY()->TranslateVirtual<XNQOS*>(qos_guest);
    std::memset(qos, 0, sizeof(XNQOS));
    qos->info[0].probes_xmit = 8;
    qos->info[0].probes_recv = 8;
    qos->info[0].rtt_min_in_msecs = 10;
    qos->info[0].rtt_med_in_msecs = 10;
    qos->info[0].up_bits_per_sec = kQosBitsPerSec;
    qos->info[0].down_bits_per_sec = kQosBitsPerSec;
    qos->info[0].flags = kQosInfoComplete | kQosInfoPartialComplete | kQosInfoTargetContacted;
    qos->count_pending = 0;
    qos->count = 1;
    *pqos = qos_guest;
    SetGuestEvent(event_handle);
    return X_ERROR_SUCCESS;
  }
  // Set pqos as some games will try accessing it despite non-successful result
  if (pqos) {
    auto qos_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(XNQOS));
    auto qos = REX_KERNEL_MEMORY()->TranslateVirtual<XNQOS*>(qos_guest);
    qos->count = qos->count_pending = 0;
    *pqos = qos_guest;
  }
  if (event_handle) {
    auto ev = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(event_handle);
    assert_not_null(ev);
    ev->Set(0, false);
  }
  return 0;
}

u32 NetDll_XNetQosRelease_entry(u32 caller, ppc_ptr_t<XNQOS> qos) {
  if (!qos) {
    return X_STATUS_INVALID_PARAMETER;
  }
  if (np::Enabled()) {  // lp3-nx netplay (fork): also frees the received QoS data
    const uint32_t address = qos.guest_address();
    std::lock_guard<std::mutex> lock(g_qos_mutex);
    auto it = g_qos_lookups.find(address);
    if (it != g_qos_lookups.end() && !it->second->done) {
      it->second->cancelled = true;  // the lookup thread frees it
      return X_ERROR_SUCCESS;
    }
    if (it != g_qos_lookups.end()) g_qos_lookups.erase(it);
    FreeQos(address);
    return X_ERROR_SUCCESS;
  }
  REX_KERNEL_MEMORY()->SystemHeapFree(qos.guest_address());
  return 0;
}

u32 NetDll_XNetQosListen_entry(u32 caller, mapped_void id, mapped_void data, u32 data_size, u32 r7,
                               u32 flags) {
  if (!np::Enabled()) return X_ERROR_FUNCTION_FAILED;
  if (np::LogEnabled()) {  // t71
    REXKRNL_INFO("[NET] XNetQosListen session {:016X} data {} bytes {} flags {:X}",
                 id ? np::XnkidToUint64(static_cast<np::X_XNKID*>(id.host_address())) : 0, data_size,
                 (data && data_size) ? HexHead(static_cast<const uint8_t*>(data.host_address()), data_size)
                                     : std::string("-"),
                 flags);
  }
  // lp3-nx netplay (fork): the host's QoS data goes to the server for the lookups of the others.
  if (id && (flags & 0x01) && !(flags & kQosListenSetData)) {
    // t71: enabled without data: post the last data the game gave, so the others' lookups find this session.
    const uint64_t session_id = np::XnkidToUint64(static_cast<np::X_XNKID*>(id.host_address()));
    np::PostLastQoS(session_id, "listen enable");
  }
  if (!data_size || !data || !id) return X_ERROR_SUCCESS;
  const uint64_t session_id = np::XnkidToUint64(static_cast<np::X_XNKID*>(id.host_address()));
  if (flags & kQosListenSetData) {
    const auto* bytes = static_cast<const uint8_t*>(data.host_address());
    std::vector<uint8_t> payload(bytes, bytes + data_size);
    if (np::UpdateQoSCache(session_id, payload)) {
      np::Dispatch([session_id, payload] { np::QoSPost(session_id, payload); });
    }
  }
  return X_ERROR_SUCCESS;
}

// lp3-nx netplay: were stubs.
u32 NetDll_XNetQosLookup_entry(u32 caller, u32 num_remote_consoles, u32 remote_addresses_ptrs,
                               u32 session_ids_ptrs, u32 remote_keys_ptrs, u32 num_gateways, u32 gateways,
                               u32 service_ids, u32 probes_count, u32 bits_per_second, u32 flags,
                               u32 event_handle, mapped_u32 qos_ptr) {
  if (!np::Enabled()) return KeepStub("__imp__NetDll_XNetQosLookup", caller);
  return NetplayQosLookup(num_remote_consoles, session_ids_ptrs, num_gateways, probes_count, event_handle,
                          qos_ptr);
}

// lp3-nx t71: was a stub that left the caller argument as the result (a failure for the game). With netplay on it
// fills XNQOSLISTENSTATS (7 dwords, the first is the size the game set) and succeeds, as the Xenia netplay fork.
u32 NetDll_XNetQosGetListenStats_entry(u32 caller, mapped_void id, mapped_void stats) {
  if (!np::Enabled()) return KeepStub("__imp__NetDll_XNetQosGetListenStats", caller);
  if (!stats) return kWsaEinval;
  auto* s = static_cast<rex::be<uint32_t>*>(stats.host_address());
  const uint32_t size = s[0];
  if (size < 4 * 7) return kWsaEinval;
  for (uint32_t i = 1; i < 7; ++i) s[i] = 1;
  static std::atomic<uint32_t> logged{0};
  if (np::LogEnabled() && logged.fetch_add(1) < 4) {
    REXKRNL_INFO("[NET] XNetQosGetListenStats session {:016X} size {} -> ok",
                 id ? np::XnkidToUint64(static_cast<np::X_XNKID*>(id.host_address())) : 0, size);
  }
  return X_ERROR_SUCCESS;
}

u32 NetDll_XNetRegisterKey_entry(u32 caller, mapped_void session_key, mapped_void exchange_key) {
  if (!np::Enabled()) return KeepStub("__imp__NetDll_XNetRegisterKey", caller);
  const auto* kid = static_cast<np::X_XNKID*>(session_key.host_address());
  if (kid && (kid->ab[0] & 0xF0) == 0x00) np::SetSystemlinkId(np::XnkidToUint64(kid));  // fork: systemlink key
  return X_ERROR_SUCCESS;
}

u32 NetDll_XNetUnregisterKey_entry(u32 caller, mapped_void session_key) {
  if (!np::Enabled()) return KeepStub("__imp__NetDll_XNetUnregisterKey", caller);
  if (np::GetSystemlinkId()) np::SetSystemlinkId(0);
  return X_ERROR_SUCCESS;
}

u32 NetDll_inet_addr_entry(mapped_string addr_ptr) {
  if (!addr_ptr) {
    return -1;
  }

  uint32_t addr = inet_addr(addr_ptr);
  // https://docs.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-inet_addr#return-value
  // Based on console research it seems like x360 uses old version of inet_addr
  // In case of empty string it return 0 instead of -1
  if (addr == -1 && !addr_ptr.value().length()) {
    return 0;
  }

  return rex::byte_swap(addr);
}

// banjo-nx: the game's own sockets (Xbox Live / system link) open host sockets, and a listening one makes
// Windows Firewall ask for permission on every new build. With guest_network = false socket() fails with
// WSAENETDOWN, as on a console with no network cable, and nothing is ever opened on the host.
REXCVAR_DEFINE_BOOL(guest_network, false, "Kernel",
                    "Let the game open network sockets (Xbox Live / system link). false = no network, as with the "
                    "cable unplugged");

// t68: [NET] lines for the game's own sockets (netplay on): what it opens, the options it sets (value read as the
// guest's big-endian word and as passed to the host) and every failure with the host's errno.
static std::atomic<int> g_open_guest_sockets{0};
static bool GuestSocketLog() {
  return rex::kernel::xam::netplay::Enabled() && rex::kernel::xam::netplay::LogEnabled();
}

u32 NetDll_socket_entry(u32 caller, u32 af, u32 type, u32 protocol) {
  // port 55: net_offline_sockets gives the game sockets without a host socket (XSocket::Initialize) instead.
  if (!REXCVAR_GET(guest_network) && !REXCVAR_GET(net_offline_sockets) && !np::Enabled()) {
    XThread::SetLastError(0x2742);  // WSAENETDOWN
    return uint32_t(-1);
  }
  XSocket* socket = new XSocket(REX_KERNEL_STATE());
  X_STATUS result =
      socket->Initialize(XSocket::AddressFamily((uint32_t)af), XSocket::Type((uint32_t)type),
                         XSocket::Protocol((uint32_t)protocol));

  if (XFAILED(result)) {
    const int host_errno = errno;
    socket->Release();

    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    if (GuestSocketLog())
      REXKRNL_WARN("[NET] game socket(af {}, type {}, proto {}) failed: status {:08X}, errno {} ({}), {} open", af, type,
                   protocol, uint32_t(result), host_errno, std::strerror(host_errno), g_open_guest_sockets.load());
    return -1;
  }

  const int open_now = ++g_open_guest_sockets;
  if (GuestSocketLog())
    REXKRNL_INFO("[NET] game socket(af {}, type {}, proto {}) -> {:08X}, {} open", af, type, protocol,
                 socket->handle(), open_now);
  return socket->handle();
}

u32 NetDll_closesocket_entry(u32 caller, u32 socket_handle) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  // TODO: Absolutely delete this object. It is no longer valid after calling
  // closesocket.
  socket->Close();
  socket->ReleaseHandle();
  const int open_now = --g_open_guest_sockets;
  if (GuestSocketLog()) REXKRNL_INFO("[NET] game closesocket {:08X}, {} open", socket_handle, open_now);
  return 0;
}

i32 NetDll_shutdown_entry(u32 caller, u32 socket_handle, i32 how) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  auto ret = socket->Shutdown(how);
  if (ret == -1) {
#if REX_PLATFORM_WIN32
    uint32_t error_code = WSAGetLastError();
    XThread::SetLastError(error_code);
#else
    XThread::SetLastError(0x0);
#endif
  }
  return ret;
}

u32 NetDll_setsockopt_entry(u32 caller, u32 socket_handle, u32 level, u32 optname,
                            mapped_void optval_ptr, u32 optlen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->SetOption(level, optname, optval_ptr, optlen);
  const int host_errno = errno;
  if (GuestSocketLog()) {
    const uint8_t* v = static_cast<const uint8_t*>(static_cast<void*>(optval_ptr));
    uint32_t be = 0, le = 0;
    if (v && optlen >= 4) {
      be = (uint32_t(v[0]) << 24) | (uint32_t(v[1]) << 16) | (uint32_t(v[2]) << 8) | v[3];
      le = (uint32_t(v[3]) << 24) | (uint32_t(v[2]) << 16) | (uint32_t(v[1]) << 8) | v[0];
    }
    REXKRNL_INFO("[NET] game setsockopt {:08X} level {:04X} opt {:04X} len {}: guest value {} (host reads {}) -> {} (errno {} {})",
                 socket_handle, level, optname, optlen, be, le, XSUCCEEDED(status) ? "ok" : "FAILED",
                 XSUCCEEDED(status) ? 0 : host_errno, XSUCCEEDED(status) ? "" : std::strerror(host_errno));
  }
  return XSUCCEEDED(status) ? 0 : -1;
}

u32 NetDll_ioctlsocket_entry(u32 caller, u32 socket_handle, u32 cmd, mapped_void arg_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->IOControl(cmd, arg_ptr);
  if (NetTrace()) {  // t71
    REXKRNL_INFO("[NET] game ioctlsocket {:08X} cmd {:08X} arg {} -> {}", socket_handle, cmd,
                 arg_ptr ? uint32_t(*static_cast<rex::be<uint32_t>*>(arg_ptr.host_address())) : 0,
                 XFAILED(status) ? socket->last_error() : 0);
  }
  if (XFAILED(status)) {
    XThread::SetLastError(socket->last_error() ? socket->last_error()
                                               : xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  // TODO
  return 0;
}

u32 NetDll_bind_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR_IN> name, u32 namelen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_name(name);
  X_STATUS status = socket->Bind(&native_name, namelen);
  const int host_errno = errno;
  if (GuestSocketLog())
    REXKRNL_INFO("[NET] game bind {:08X} port {} -> {} (errno {} {})", socket_handle, uint32_t(native_name.sin_port),
                 XSUCCEEDED(status) ? "ok" : "FAILED",
                 XSUCCEEDED(status) ? 0 : host_errno, XSUCCEEDED(status) ? "" : std::strerror(host_errno));
  if (XFAILED(status)) {
    XThread::SetLastError(xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_connect_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR> name, u32 namelen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR native_name(name);
  X_STATUS status = socket->Connect(&native_name, namelen);
  const int host_errno = errno;
  if (GuestSocketLog())
    REXKRNL_INFO("[NET] game connect {:08X} -> {} (errno {} {})", socket_handle, XSUCCEEDED(status) ? "ok" : "FAILED",
                 XSUCCEEDED(status) ? 0 : host_errno, XSUCCEEDED(status) ? "" : std::strerror(host_errno));
  if (XFAILED(status)) {
    // t70: the Winsock code (WSAEWOULDBLOCK for a non-blocking connect in progress), not error 31.
    XThread::SetLastError(socket->last_error() ? socket->last_error()
                                               : xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_listen_entry(u32 caller, u32 socket_handle, i32 backlog) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->Listen(backlog);
  if (GuestSocketLog())  // t77
    REXKRNL_INFO("[NET] game listen {:08X} port {} backlog {} -> {} (wsa {})", socket_handle, socket->bound_port(),
                 backlog, XFAILED(status) ? "FAILED" : "ok", XFAILED(status) ? socket->last_error() : 0);
  if (XFAILED(status)) {
    XThread::SetLastError(socket->last_error() ? socket->last_error()
                                               : xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_accept_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR> addr_ptr,
                        mapped_u32 addrlen_ptr) {
  // t83: LP3 calls accept(s, NULL, NULL) (sub_82B93570: li r4,0 / li r5,0; Xenia trace: NetDll_accept(1, 2E0, 0, 0)).
  // The old WSAEFAULT for a null name refused every client, before the t78 counter, so the Switch never hosted a PC.
  // As the fork: null name/len are allowed.
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  const bool want_name = addr_ptr && addrlen_ptr;
  N_XSOCKADDR native_addr{};
  if (want_name) native_addr = *addr_ptr;
  int native_len = want_name ? int(*addrlen_ptr) : int(sizeof(N_XSOCKADDR));
  auto new_socket = socket->Accept(&native_addr, &native_len);
  if (GuestSocketLog()) {  // t77: the first poll, then every result that is not "nobody waiting"
    static std::atomic<bool> first_poll{true};
    if (first_poll.exchange(false))
      REXKRNL_INFO("[NET] game accept {:08X}: first call (port {})", socket_handle, socket->bound_port());
    if (new_socket) {
      const auto* sa = reinterpret_cast<const uint8_t*>(native_addr.sa_data);
      REXKRNL_INFO("[NET] game accept {:08X} -> new socket {:08X} from {}.{}.{}.{}:{} (len {})", socket_handle,
                   new_socket->handle(), sa[2], sa[3], sa[4], sa[5], (sa[0] << 8) | sa[1], native_len);
    } else if (socket->last_error() != 10035) {
      REXKRNL_INFO("[NET] game accept {:08X} -> FAILED (wsa {})", socket_handle, socket->last_error());
    }
  }
  if (new_socket) {
    if (want_name) {
      const uint32_t cap = *addrlen_ptr;
      addr_ptr->address_family = native_addr.address_family;
      std::memcpy(addr_ptr->sa_data, native_addr.sa_data, cap > 2 ? std::min<uint32_t>(cap - 2, 14) : 0);
      *addrlen_ptr = native_len;
    }
    return new_socket->handle();
  } else {
    XThread::SetLastError(socket->last_error());  // t70: WSAEWOULDBLOCK while nobody is waiting
    return -1;
  }
}

struct x_fd_set {
  rex::be<uint32_t> fd_count;
  rex::be<uint32_t> fd_array[64];
};

struct host_set {
  uint32_t count;
  object_ref<XSocket> sockets[64];

  void Load(const x_fd_set* guest_set) {
    assert_true(guest_set->fd_count < 64);
    this->count = guest_set->fd_count;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket_handle = static_cast<X_HANDLE>(guest_set->fd_array[i]);
      if (socket_handle == -1) {
        this->count = i;
        break;
      }
      // Convert from Xenia -> native
      auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
      assert_not_null(socket);
      this->sockets[i] = socket;
    }
  }

  void Store(x_fd_set* guest_set) {
    guest_set->fd_count = 0;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket = this->sockets[i];
      guest_set->fd_array[guest_set->fd_count++] = socket->handle();
    }
  }

  void Store(fd_set* native_set) {
    FD_ZERO(native_set);
    for (uint32_t i = 0; i < this->count; ++i) {
      FD_SET(this->sockets[i]->native_handle(), native_set);
    }
  }

  void UpdateFrom(fd_set* native_set) {
    uint32_t new_count = 0;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket = this->sockets[i];
      if (FD_ISSET(socket->native_handle(), native_set)) {
        this->sockets[new_count++] = socket;
      }
    }
    this->count = new_count;
  }
};

i32 NetDll_select_entry(i32 caller, i32 nfds, ppc_ptr_t<x_fd_set> readfds,
                        ppc_ptr_t<x_fd_set> writefds, ppc_ptr_t<x_fd_set> exceptfds,
                        mapped_void timeout_ptr) {
  host_set host_readfds = {};
  fd_set native_readfds = {};
  if (readfds) {
    host_readfds.Load(readfds);
    host_readfds.Store(&native_readfds);
  }
  host_set host_writefds = {};
  fd_set native_writefds = {};
  if (writefds) {
    host_writefds.Load(writefds);
    host_writefds.Store(&native_writefds);
  }
  host_set host_exceptfds = {};
  fd_set native_exceptfds = {};
  if (exceptfds) {
    host_exceptfds.Load(exceptfds);
    host_exceptfds.Store(&native_exceptfds);
  }
  timeval* timeout_in = nullptr;
  timeval timeout;
  if (timeout_ptr) {
    timeout = {static_cast<int32_t>(timeout_ptr.as_array<int32_t>()[0]),
               static_cast<int32_t>(timeout_ptr.as_array<int32_t>()[1])};
    chrono::Clock::ScaleGuestDurationTimeval(reinterpret_cast<int32_t*>(&timeout.tv_sec),
                                             reinterpret_cast<int32_t*>(&timeout.tv_usec));
    timeout_in = &timeout;
  }
  // lp3-nx t70: Winsock ignores nfds (games pass 0 or the count); BSD select only looks below it.
  int max_fd = -1;
  for (const host_set* s : {&host_readfds, &host_writefds, &host_exceptfds})
    for (uint32_t i = 0; i < s->count; ++i) max_fd = std::max(max_fd, int(s->sockets[i]->native_handle()));
  nfds = max_fd + 1;
#if defined(__SWITCH__)
  // lp3-nx t72: libnx select answered EINVAL to every call of the game (t71: 6 of 6, "select r0 w0 e1 timeout 0"),
  // so a non-blocking connect never looked done. poll() instead, with the Winsock meaning of the three sets:
  // read = data or closed, write = connected, except = the connect failed.
  std::vector<pollfd> pfds;
  auto add = [&pfds](const host_set& s, short ev) {
    for (uint32_t i = 0; i < s.count; ++i) {
      const int fd = int(s.sockets[i]->native_handle());
      auto it = std::find_if(pfds.begin(), pfds.end(), [fd](const pollfd& p) { return p.fd == fd; });
      if (it == pfds.end()) pfds.push_back({fd, ev, 0}); else it->events |= ev;
    }
  };
  if (readfds) add(host_readfds, POLLIN);
  if (writefds) add(host_writefds, POLLOUT);
  if (exceptfds) add(host_exceptfds, POLLPRI);
  const int timeout_ms = timeout_in ? int(int64_t(timeout.tv_sec) * 1000 + timeout.tv_usec / 1000) : -1;
  int ret = poll(pfds.data(), nfds_t(pfds.size()), timeout_ms);
  if (ret >= 0) {
    FD_ZERO(&native_readfds);
    FD_ZERO(&native_writefds);
    FD_ZERO(&native_exceptfds);
    ret = 0;
    auto mark = [&ret](const host_set& s, fd_set* out, const std::vector<pollfd>& v, short want) {
      for (uint32_t i = 0; i < s.count; ++i) {
        const int fd = int(s.sockets[i]->native_handle());
        for (const pollfd& p : v) {
          if (p.fd == fd && (p.revents & want)) { FD_SET(fd, out); ++ret; break; }
        }
      }
    };
    if (readfds) mark(host_readfds, &native_readfds, pfds, POLLIN | POLLHUP);
    if (writefds) {  // a failed connect is reported in exceptfds only, as Winsock does
      for (uint32_t i = 0; i < host_writefds.count; ++i) {
        const int fd = int(host_writefds.sockets[i]->native_handle());
        for (const pollfd& p : pfds)
          if (p.fd == fd && (p.revents & POLLOUT) && !(p.revents & POLLERR)) { FD_SET(fd, &native_writefds); ++ret; break; }
      }
    }
    if (exceptfds) mark(host_exceptfds, &native_exceptfds, pfds, POLLERR | POLLPRI);
  }
#else
  int ret = select(nfds, readfds ? &native_readfds : nullptr, writefds ? &native_writefds : nullptr,
                   exceptfds ? &native_exceptfds : nullptr, timeout_in);
#endif
  if (NetTrace()) {  // t71 (t72: poll on the Switch)
    REXKRNL_INFO("[NET] game select r{} w{} e{} timeout {} -> {} (errno {})", host_readfds.count, host_writefds.count,
                 host_exceptfds.count, timeout_in ? int64_t(timeout.tv_sec) * 1000000 + timeout.tv_usec : -1, ret,
                 ret < 0 ? errno : 0);
  }
  if (readfds) {
    host_readfds.UpdateFrom(&native_readfds);
    host_readfds.Store(readfds);
  }
  if (writefds) {
    host_writefds.UpdateFrom(&native_writefds);
    host_writefds.Store(writefds);
  }
  if (exceptfds) {
    host_exceptfds.UpdateFrom(&native_exceptfds);
    host_exceptfds.Store(exceptfds);
  }

  // TODO(gibbed): modify ret to be what's actually copied to the guest fd_sets?
  return ret;
}

u32 NetDll_recv_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  const int ret = socket->Recv(buf_ptr, buf_len, flags);
  if (ret < 0) XThread::SetLastError(socket->last_error());  // t70
  if (!(ret < 0 && socket->last_error() == 10035) && NetTrace()) {  // t71 (t77: polls no longer eat the cap)
    REXKRNL_INFO("[NET] game recv {:08X} len {} -> {} (wsa {}) {}", socket_handle, buf_len, ret,
                 ret < 0 ? socket->last_error() : 0,
                 ret > 0 ? HexHead(static_cast<const uint8_t*>(buf_ptr.host_address()), ret) : std::string());
  }
  return ret;
}

u32 NetDll_recvfrom_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len,
                          u32 flags, ppc_ptr_t<XSOCKADDR_IN> from_ptr, mapped_u32 fromlen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_from;
  if (from_ptr) {
    native_from = *from_ptr;
  }
  uint32_t native_fromlen = fromlen_ptr ? fromlen_ptr.value() : 0;
  int ret =
      socket->RecvFrom(buf_ptr, buf_len, flags, &native_from, fromlen_ptr ? &native_fromlen : 0);

  if (from_ptr) {
    from_ptr->sin_family = native_from.sin_family;
    from_ptr->sin_port = native_from.sin_port;
    from_ptr->sin_addr = native_from.sin_addr;
    std::memset(from_ptr->x_sin_zero, 0, sizeof(from_ptr->x_sin_zero));
  }
  if (fromlen_ptr) {
    *fromlen_ptr = native_fromlen;
  }

  if (ret == -1) {
    if (socket->offline()) {
      // peggle2-nx: an offline socket names its own error (WSAEWOULDBLOCK, or WSAEINTR when it was closed).
      XThread::SetLastError(socket->last_error());
      return ret;
    }
// TODO: Better way of getting the error code
#if REX_PLATFORM_WIN32
    uint32_t error_code = WSAGetLastError();
    XThread::SetLastError(error_code);
#else
    XThread::SetLastError(socket->last_error());  // t70: errno as Winsock (was 0)
#endif
  }

  return ret;
}

u32 NetDll_send_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  const int ret = socket->Send(buf_ptr, buf_len, flags);
  if (ret < 0) XThread::SetLastError(socket->last_error());  // t70
  if (NetTrace()) {  // t71
    REXKRNL_INFO("[NET] game send {:08X} len {} -> {} (wsa {}) {}", socket_handle, buf_len, ret,
                 ret < 0 ? socket->last_error() : 0,
                 HexHead(static_cast<const uint8_t*>(buf_ptr.host_address()), buf_len));
  }
  return ret;
}

u32 NetDll_sendto_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags,
                        ppc_ptr_t<XSOCKADDR_IN> to_ptr, u32 to_len) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_to(to_ptr);
  const int ret = socket->SendTo(buf_ptr, buf_len, flags, &native_to, to_len);
  if (ret < 0) XThread::SetLastError(socket->last_error());  // t70
  return ret;
}

// lp3-nx t70: were stubs; LP3 reads SO_ERROR after select to learn how its non-blocking connect ended.
u32 NetDll_getsockopt_entry(u32 caller, u32 socket_handle, u32 level, u32 optname, mapped_void optval_ptr,
                            mapped_u32 optlen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    XThread::SetLastError(0x2736);  // WSAENOTSOCK
    return -1;
  }
  if (!optlen_ptr) {
    XThread::SetLastError(0x271E);  // WSAEFAULT
    return -1;
  }
  uint32_t len = *optlen_ptr;
  X_STATUS status = socket->GetOption(level, optname, static_cast<uint8_t*>(optval_ptr.host_address()), &len);
  if (GuestSocketLog())
    REXKRNL_INFO("[NET] game getsockopt {:08X} level {:X} opt {:X} -> {}", socket_handle, level, optname,
                 XSUCCEEDED(status) ? "ok" : "FAILED");
  if (XFAILED(status)) {
    XThread::SetLastError(socket->last_error());
    return -1;
  }
  *optlen_ptr = len;
  return 0;
}

u32 NetDll_getsockname_entry(u32 caller, u32 socket_handle, mapped_void name_ptr, mapped_u32 namelen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    XThread::SetLastError(0x2736);  // WSAENOTSOCK
    return -1;
  }
  if (!namelen_ptr) {
    XThread::SetLastError(0x271E);  // WSAEFAULT
    return -1;
  }
  uint32_t len = *namelen_ptr;
  X_STATUS status = socket->GetName(static_cast<uint8_t*>(name_ptr.host_address()), &len);
  if (XFAILED(status)) {
    XThread::SetLastError(socket->last_error());
    return -1;
  }
  *namelen_ptr = len;
  return 0;
}

u32 NetDll___WSAFDIsSet_entry(u32 socket_handle, ppc_ptr_t<x_fd_set> fd_set) {
  const uint8_t max_fd_count = std::min((uint32_t)fd_set->fd_count, uint32_t(64));
  for (uint8_t i = 0; i < max_fd_count; i++) {
    if (fd_set->fd_array[i] == socket_handle) {
      return 1;
    }
  }
  return 0;
}

void NetDll_WSASetLastError_entry(u32 error_code) {
  XThread::SetLastError(error_code);
}

}  // namespace xam
}  // namespace kernel
}  // namespace rex

REX_EXPORT(__imp__NetDll_XNetStartup, rex::kernel::xam::NetDll_XNetStartup_entry)
REX_EXPORT(__imp__NetDll_XNetCleanup, rex::kernel::xam::NetDll_XNetCleanup_entry)
REX_EXPORT(__imp__NetDll_XNetGetOpt, rex::kernel::xam::NetDll_XNetGetOpt_entry)
REX_EXPORT(__imp__NetDll_XNetRandom, rex::kernel::xam::NetDll_XNetRandom_entry)
REX_EXPORT(__imp__NetDll_WSAStartup, rex::kernel::xam::NetDll_WSAStartup_entry)
REX_EXPORT(__imp__NetDll_WSACleanup, rex::kernel::xam::NetDll_WSACleanup_entry)
REX_EXPORT(__imp__NetDll_WSAGetLastError, rex::kernel::xam::NetDll_WSAGetLastError_entry)
REX_EXPORT(__imp__NetDll_WSARecvFrom, rex::kernel::xam::NetDll_WSARecvFrom_entry)
REX_EXPORT(__imp__NetDll_WSASendTo, rex::kernel::xam::NetDll_WSASendTo_entry)
REX_EXPORT(__imp__NetDll_WSAWaitForMultipleEvents,
           rex::kernel::xam::NetDll_WSAWaitForMultipleEvents_entry)
REX_EXPORT(__imp__NetDll_WSACreateEvent, rex::kernel::xam::NetDll_WSACreateEvent_entry)
REX_EXPORT(__imp__NetDll_WSACloseEvent, rex::kernel::xam::NetDll_WSACloseEvent_entry)
REX_EXPORT(__imp__NetDll_WSAResetEvent, rex::kernel::xam::NetDll_WSAResetEvent_entry)
REX_EXPORT(__imp__NetDll_WSASetEvent, rex::kernel::xam::NetDll_WSASetEvent_entry)
REX_EXPORT(__imp__NetDll_XNetGetTitleXnAddr, rex::kernel::xam::NetDll_XNetGetTitleXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetGetDebugXnAddr, rex::kernel::xam::NetDll_XNetGetDebugXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetXnAddrToMachineId,
           rex::kernel::xam::NetDll_XNetXnAddrToMachineId_entry)
REX_EXPORT(__imp__NetDll_XNetInAddrToString, rex::kernel::xam::NetDll_XNetInAddrToString_entry)
REX_EXPORT(__imp__NetDll_XNetXnAddrToInAddr, rex::kernel::xam::NetDll_XNetXnAddrToInAddr_entry)
REX_EXPORT(__imp__NetDll_XNetInAddrToXnAddr, rex::kernel::xam::NetDll_XNetInAddrToXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetSetSystemLinkPort,
           rex::kernel::xam::NetDll_XNetSetSystemLinkPort_entry)
REX_EXPORT(__imp__NetDll_XNetGetEthernetLinkStatus,
           rex::kernel::xam::NetDll_XNetGetEthernetLinkStatus_entry)
REX_EXPORT(__imp__NetDll_XNetDnsLookup, rex::kernel::xam::NetDll_XNetDnsLookup_entry)
REX_EXPORT(__imp__NetDll_XNetDnsRelease, rex::kernel::xam::NetDll_XNetDnsRelease_entry)
REX_EXPORT(__imp__NetDll_XNetQosServiceLookup, rex::kernel::xam::NetDll_XNetQosServiceLookup_entry)
REX_EXPORT(__imp__NetDll_XNetQosRelease, rex::kernel::xam::NetDll_XNetQosRelease_entry)
REX_EXPORT(__imp__NetDll_XNetQosListen, rex::kernel::xam::NetDll_XNetQosListen_entry)
REX_EXPORT(__imp__NetDll_inet_addr, rex::kernel::xam::NetDll_inet_addr_entry)
REX_EXPORT(__imp__NetDll_socket, rex::kernel::xam::NetDll_socket_entry)
REX_EXPORT(__imp__NetDll_closesocket, rex::kernel::xam::NetDll_closesocket_entry)
REX_EXPORT(__imp__NetDll_shutdown, rex::kernel::xam::NetDll_shutdown_entry)
REX_EXPORT(__imp__NetDll_setsockopt, rex::kernel::xam::NetDll_setsockopt_entry)
REX_EXPORT(__imp__NetDll_ioctlsocket, rex::kernel::xam::NetDll_ioctlsocket_entry)
REX_EXPORT(__imp__NetDll_bind, rex::kernel::xam::NetDll_bind_entry)
REX_EXPORT(__imp__NetDll_connect, rex::kernel::xam::NetDll_connect_entry)
REX_EXPORT(__imp__NetDll_listen, rex::kernel::xam::NetDll_listen_entry)
REX_EXPORT(__imp__NetDll_accept, rex::kernel::xam::NetDll_accept_entry)
REX_EXPORT(__imp__NetDll_select, rex::kernel::xam::NetDll_select_entry)
REX_EXPORT(__imp__NetDll_recv, rex::kernel::xam::NetDll_recv_entry)
REX_EXPORT(__imp__NetDll_recvfrom, rex::kernel::xam::NetDll_recvfrom_entry)
REX_EXPORT(__imp__NetDll_send, rex::kernel::xam::NetDll_send_entry)
REX_EXPORT(__imp__NetDll_sendto, rex::kernel::xam::NetDll_sendto_entry)
REX_EXPORT(__imp__NetDll___WSAFDIsSet, rex::kernel::xam::NetDll___WSAFDIsSet_entry)
REX_EXPORT(__imp__NetDll_WSASetLastError, rex::kernel::xam::NetDll_WSASetLastError_entry)

REX_EXPORT_STUB(__imp__NetDll_UpnpActionCalculateWorkBufferSize);
REX_EXPORT_STUB(__imp__NetDll_UpnpActionCreate);
REX_EXPORT_STUB(__imp__NetDll_UpnpActionGetResults);
REX_EXPORT_STUB(__imp__NetDll_UpnpCleanup);
REX_EXPORT_STUB(__imp__NetDll_UpnpCloseHandle);
REX_EXPORT_STUB(__imp__NetDll_UpnpDescribeCreate);
REX_EXPORT_STUB(__imp__NetDll_UpnpDescribeGetResults);
REX_EXPORT_STUB(__imp__NetDll_UpnpDoWork);
REX_EXPORT_STUB(__imp__NetDll_UpnpEventCreate);
REX_EXPORT_STUB(__imp__NetDll_UpnpEventGetCurrentState);
REX_EXPORT_STUB(__imp__NetDll_UpnpEventUnsubscribe);
REX_EXPORT_STUB(__imp__NetDll_UpnpSearchCreate);
REX_EXPORT_STUB(__imp__NetDll_UpnpSearchGetDevices);
REX_EXPORT_STUB(__imp__NetDll_UpnpStartup);
REX_EXPORT_STUB(__imp__NetDll_WSACancelOverlappedIO);
REX_EXPORT_STUB(__imp__NetDll_WSAEventSelect);
REX_EXPORT_STUB(__imp__NetDll_WSAGetOverlappedResult);
REX_EXPORT_STUB(__imp__NetDll_WSARecv);
REX_EXPORT_STUB(__imp__NetDll_WSASend);
REX_EXPORT(__imp__NetDll_WSAStartupEx, rex::kernel::xam::NetDll_WSAStartupEx_entry)
REX_EXPORT_STUB(__imp__NetDll_XHttpCloseHandle);
REX_EXPORT_STUB(__imp__NetDll_XHttpConnect);
REX_EXPORT_STUB(__imp__NetDll_XHttpCrackUrl);
REX_EXPORT_STUB(__imp__NetDll_XHttpCrackUrlW);
REX_EXPORT_STUB(__imp__NetDll_XHttpCreateUrl);
REX_EXPORT_STUB(__imp__NetDll_XHttpCreateUrlW);
REX_EXPORT_STUB(__imp__NetDll_XHttpDoWork);
REX_EXPORT_STUB(__imp__NetDll_XHttpGetPerfCounters);
REX_EXPORT_STUB(__imp__NetDll_XHttpOpen);
REX_EXPORT_STUB(__imp__NetDll_XHttpOpenRequest);
REX_EXPORT_STUB(__imp__NetDll_XHttpOpenRequestUsingMemory);
REX_EXPORT_STUB(__imp__NetDll_XHttpQueryAuthSchemes);
REX_EXPORT_STUB(__imp__NetDll_XHttpQueryHeaders);
REX_EXPORT_STUB(__imp__NetDll_XHttpQueryOption);
REX_EXPORT_STUB(__imp__NetDll_XHttpReadData);
REX_EXPORT_STUB(__imp__NetDll_XHttpReceiveResponse);
REX_EXPORT_STUB(__imp__NetDll_XHttpResetPerfCounters);
REX_EXPORT_STUB(__imp__NetDll_XHttpSendRequest);
REX_EXPORT_STUB(__imp__NetDll_XHttpSetCredentials);
REX_EXPORT_STUB(__imp__NetDll_XHttpSetOption);
REX_EXPORT_STUB(__imp__NetDll_XHttpSetStatusCallback);
REX_EXPORT_STUB(__imp__NetDll_XHttpShutdown);
REX_EXPORT_STUB(__imp__NetDll_XHttpStartup);
REX_EXPORT_STUB(__imp__NetDll_XHttpWriteData);
REX_EXPORT_STUB(__imp__NetDll_XNetConnect);
REX_EXPORT_STUB(__imp__NetDll_XNetCreateKey);
REX_EXPORT_STUB(__imp__NetDll_XNetDnsReverseLookup);
REX_EXPORT_STUB(__imp__NetDll_XNetDnsReverseRelease);
REX_EXPORT_STUB(__imp__NetDll_XNetGetBroadcastVersionStatus);
REX_EXPORT_STUB(__imp__NetDll_XNetGetConnectStatus);
REX_EXPORT(__imp__NetDll_XNetGetSystemLinkPort, rex::kernel::xam::NetDll_XNetGetSystemLinkPort_entry)
REX_EXPORT_STUB(__imp__NetDll_XNetGetXnAddrPlatform);
REX_EXPORT_STUB(__imp__NetDll_XNetInAddrToServer);
REX_EXPORT(__imp__NetDll_XNetQosGetListenStats, rex::kernel::xam::NetDll_XNetQosGetListenStats_entry)
REX_EXPORT(__imp__NetDll_XNetQosLookup, rex::kernel::xam::NetDll_XNetQosLookup_entry)
REX_EXPORT(__imp__NetDll_XNetRegisterKey, rex::kernel::xam::NetDll_XNetRegisterKey_entry)
REX_EXPORT_STUB(__imp__NetDll_XNetReplaceKey);
REX_EXPORT_STUB(__imp__NetDll_XNetServerToInAddr);
REX_EXPORT_STUB(__imp__NetDll_XNetSetOpt);
REX_EXPORT(__imp__NetDll_XNetStartupEx, rex::kernel::xam::NetDll_XNetStartupEx_entry)
REX_EXPORT_STUB(__imp__NetDll_XNetTsAddrToInAddr);
REX_EXPORT_STUB(__imp__NetDll_XNetUnregisterInAddr);
REX_EXPORT(__imp__NetDll_XNetUnregisterKey, rex::kernel::xam::NetDll_XNetUnregisterKey_entry)
REX_EXPORT_STUB(__imp__NetDll_XmlDownloadContinue);
REX_EXPORT_STUB(__imp__NetDll_XmlDownloadGetParseTime);
REX_EXPORT_STUB(__imp__NetDll_XmlDownloadGetReceivedDataSize);
REX_EXPORT_STUB(__imp__NetDll_XmlDownloadStart);
REX_EXPORT_STUB(__imp__NetDll_XmlDownloadStop);
REX_EXPORT_STUB(__imp__NetDll_XnpCapture);
REX_EXPORT_STUB(__imp__NetDll_XnpConfig);
REX_EXPORT_STUB(__imp__NetDll_XnpConfigUPnP);
REX_EXPORT_STUB(__imp__NetDll_XnpConfigUPnPPortAndExternalAddr);
REX_EXPORT_STUB(__imp__NetDll_XnpEthernetInterceptRecv);
REX_EXPORT_STUB(__imp__NetDll_XnpEthernetInterceptSetCallbacks);
REX_EXPORT_STUB(__imp__NetDll_XnpEthernetInterceptSetExtendedReceiveCallback);
REX_EXPORT_STUB(__imp__NetDll_XnpEthernetInterceptXmit);
REX_EXPORT_STUB(__imp__NetDll_XnpEthernetInterceptXmitAsIp);
REX_EXPORT_STUB(__imp__NetDll_XnpGetActiveSocketList);
REX_EXPORT_STUB(__imp__NetDll_XnpGetConfigStatus);
REX_EXPORT_STUB(__imp__NetDll_XnpGetKeyList);
REX_EXPORT_STUB(__imp__NetDll_XnpGetQosLookupList);
REX_EXPORT_STUB(__imp__NetDll_XnpGetSecAssocList);
REX_EXPORT_STUB(__imp__NetDll_XnpGetVlanXboxName);
REX_EXPORT_STUB(__imp__NetDll_XnpLoadConfigParams);
REX_EXPORT_STUB(__imp__NetDll_XnpLoadMachineAccount);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonClearChallenge);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonClearQEvent);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonGetChallenge);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonGetQFlags);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonGetQVals);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonGetStatus);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonSetChallengeResponse);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonSetPState);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonSetQEvent);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonSetQFlags);
REX_EXPORT_STUB(__imp__NetDll_XnpLogonSetQVals);
REX_EXPORT_STUB(__imp__NetDll_XnpNoteSystemTime);
REX_EXPORT_STUB(__imp__NetDll_XnpPersistTitleState);
REX_EXPORT_STUB(__imp__NetDll_XnpQosHistoryGetAggregateMeasurement);
REX_EXPORT_STUB(__imp__NetDll_XnpQosHistoryGetEntries);
REX_EXPORT_STUB(__imp__NetDll_XnpQosHistoryLoad);
REX_EXPORT_STUB(__imp__NetDll_XnpQosHistorySaveMeasurements);
REX_EXPORT_STUB(__imp__NetDll_XnpRegisterKeyForCallerType);
REX_EXPORT_STUB(__imp__NetDll_XnpReplaceKeyForCallerType);
REX_EXPORT_STUB(__imp__NetDll_XnpSaveConfigParams);
REX_EXPORT_STUB(__imp__NetDll_XnpSaveMachineAccount);
REX_EXPORT_STUB(__imp__NetDll_XnpSetVlanXboxName);
REX_EXPORT_STUB(__imp__NetDll_XnpToolIpProxyInject);
REX_EXPORT_STUB(__imp__NetDll_XnpToolSetCallbacks);
REX_EXPORT_STUB(__imp__NetDll_XnpUnregisterKeyForCallerType);
REX_EXPORT_STUB(__imp__NetDll_XnpUpdateConfigParams);
REX_EXPORT_STUB(__imp__NetDll_getpeername);
REX_EXPORT(__imp__NetDll_getsockname, rex::kernel::xam::NetDll_getsockname_entry)
REX_EXPORT(__imp__NetDll_getsockopt, rex::kernel::xam::NetDll_getsockopt_entry)
