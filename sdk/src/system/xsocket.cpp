/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2013 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/kernel/xam/module.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/platform.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xsocket.h>
// #include <rex/system/xnet.h>

#include <rex/net/socket.h>

#include "../kernel/xam/netplay/xlive_api.h"  // lp3-nx netplay
#include "../kernel/xam/netplay/upnp.h"  // lp3-nx t84

// Standard socket types used by Xbox API emulation
#if REX_PLATFORM_WIN32
#include <WinSock2.h>

#include <WS2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <sys/socket.h>
#endif

// peggle2-nx (2026-10-13): sockets without a host socket. Peggle 2 starts RakNet while it boots
// (RakPeer::Startup from the constructor of its network manager, sub_822CAF38): socket, setsockopt, bind, then two
// threads, one blocked in recvfrom. On the Switch nothing initialises libnx's socket service (only log_network
// does), so socket() failed, Startup returned an error and the game took a path the Xbox 360 never takes: it
// destroyed the half-built manager and went on using it. One second later the main thread read freed memory (guest
// 0x00750064: the text of XAudio2's device name in the manager's old block). That was the "heap crash" of every
// console boot since 2026-10-05. With real sockets it would still fail there: libnx's sockaddr_in has BSD's
// sin_len / sin_family bytes, and bind is handed Winsock's 16-bit family.
// An offline socket gives the game what a console with a network cable and no traffic gives it: every call
// succeeds, nothing ever arrives from outside, a blocking recvfrom blocks. A datagram sent to a port another
// offline socket of this process is bound to is delivered to it (RakNet wakes its own receive thread that way).
// renut-ultimate (port 55, from feedingfrenzy2-nx's SDK): off by default here, so a game keeps guest_network's answer
// (xam_net.cpp: socket() fails, as with the cable unplugged) unless its toml turns this on. On, it takes the place of
// that failure and of host sockets alike; a game that crashes when its network start-up fails needs it.
REXCVAR_DEFINE_BOOL(net_offline_sockets, false, "Net",
                    "Guest sockets have no host socket behind them: every call succeeds, nothing arrives from "
                    "outside, datagrams between the process's own sockets are delivered (for a game that crashes when "
                    "socket() fails; it takes precedence over guest_network). false = guest_network decides");
// The console's failure on any machine: with this the PC reproduces what the Switch did before net_offline_sockets.
REXCVAR_DEFINE_BOOL(net_diag_socket_fail, false, "Net",
                    "Test only: every guest socket() fails, as on a Switch whose socket service is not started "
                    "(Peggle 2 then crashes about a second after its network manager's start-up fails)");

namespace rex::system {

namespace {
// Winsock error codes the offline sockets report.
constexpr uint32_t kWsaEIntr = 10004, kWsaEWouldBlock = 10035, kWsaENetUnreach = 10051;

// lp3-nx t70: the host errno as the Winsock code the game reads through WSAGetLastError. A non-blocking connect
// reports EINPROGRESS on BSD and WSAEWOULDBLOCK on Winsock; t69 handed the game error 31 instead and LP3 gave up
// joining the PC's session.
uint32_t WsaFromErrno(int e) {
  switch (e) {
    case 0: return 0;
    case EINTR: return 10004;
    case EBADF: return 10009;
    case EACCES: return 10013;
    case EFAULT: return 10014;
    case EINVAL: return 10022;
    case EMFILE: return 10024;
    case EWOULDBLOCK: return kWsaEWouldBlock;  // == EAGAIN
    case EINPROGRESS: return kWsaEWouldBlock;  // Winsock connect on a non-blocking socket
    case EALREADY: return 10037;
    case ENOTSOCK: return 10038;
    case EDESTADDRREQ: return 10039;
    case EMSGSIZE: return 10040;
    case ENOPROTOOPT: return 10042;
    case EPROTONOSUPPORT: return 10043;
    case EOPNOTSUPP: return 10045;
    case EAFNOSUPPORT: return 10047;
    case EADDRINUSE: return 10048;
    case EADDRNOTAVAIL: return 10049;
    case ENETDOWN: return 10050;
    case ENETUNREACH: return kWsaENetUnreach;
    case ENETRESET: return 10052;
    case ECONNABORTED: return 10053;
    case ECONNRESET: return 10054;
    case ENOBUFS: return 10055;
    case EISCONN: return 10056;
    case ENOTCONN: return 10057;
    case ETIMEDOUT: return 10060;
    case ECONNREFUSED: return 10061;
    case EHOSTUNREACH: return 10065;
    default: return 10022;  // WSAEINVAL
  }
}
constexpr uint32_t kFionbio = 0x8004667E, kFionread = 0x4004667F;

// Every open offline socket, for the delivery between them.
std::mutex g_offline_mutex;

namespace netplay = rex::kernel::xam::netplay;

// lp3-nx netplay (2026-12-03): a host sockaddr_in from host-order numbers. libnx has BSD's sin_len byte before a
// one-byte family, so the guest layouts cannot be handed over raw. Ports go through the server's mappings while
// netplay is on (fork xsocket.cc).
sockaddr_in HostSockaddr(uint16_t port, uint32_t addr) {
  sockaddr_in s{};
#if defined(__SWITCH__)
  s.sin_len = sizeof(s);
#endif
  s.sin_family = AF_INET;
  s.sin_port = htons(port);
  s.sin_addr.s_addr = htonl(addr);
  return s;
}
std::vector<XSocket*> g_offline_sockets;
std::atomic<uint32_t> g_offline_logged{0};

// The first few events of the offline sockets go to the log: what the game asked of the network while it started.
template <typename... Args>
void OfflineLog(fmt::format_string<Args...> text, Args&&... args) {
  if (g_offline_logged.fetch_add(1, std::memory_order_relaxed) < 24) {
    REXSYS_INFO("[net] offline socket: {}", fmt::format(text, std::forward<Args>(args)...));
  }
}
}  // namespace

XSocket::XSocket(KernelState* kernel_state) : XObject(kernel_state, kObjectType) {}

XSocket::XSocket(KernelState* kernel_state, uint64_t native_handle)
    : XObject(kernel_state, kObjectType), native_handle_(native_handle) {}

XSocket::~XSocket() {
  Close();
  std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
  while (!incoming_packets_.empty()) {
    delete[] incoming_packets_.front();
    incoming_packets_.pop();
  }
}

X_STATUS XSocket::Initialize(AddressFamily af, Type type, Protocol proto) {
  af_ = af;
  type_ = type;
  proto_ = proto;

  if (proto == Protocol::X_IPPROTO_VDP) {
    // VDP is a layer on top of UDP.
    proto = Protocol::X_IPPROTO_UDP;
  }

  if (REXCVAR_GET(net_diag_socket_fail)) [[unlikely]] {
    REXSYS_WARN("[net] net_diag_socket_fail: socket({}, {}, {}) fails", uint32_t(af), uint32_t(type), uint32_t(proto));
    return X_STATUS_UNSUCCESSFUL;
  }
  if (REXCVAR_GET(net_offline_sockets) && !netplay::Enabled()) {
    offline_ = true;
    {
      std::lock_guard<std::mutex> lock(g_offline_mutex);
      g_offline_sockets.push_back(this);
    }
    OfflineLog("created (family {}, type {}, protocol {})", uint32_t(af), uint32_t(type), uint32_t(proto_));
    return X_STATUS_SUCCESS;
  }

  if (netplay::Enabled()) netplay::EnsureInit();  // lp3-nx netplay: socket service up first
  native_handle_ = socket(af, type, proto);
  if (native_handle_ == -1) {
    REXSYS_WARN("[net] host socket({}, {}, {}) failed (errno {}); net_offline_sockets = true gives the game "
                "sockets without a network",
                uint32_t(af), uint32_t(type), uint32_t(proto), errno);
    return X_STATUS_UNSUCCESSFUL;
  }

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::Close() {
  if (offline_) {
    {
      std::lock_guard<std::mutex> lock(g_offline_mutex);
      std::erase(g_offline_sockets, this);
    }
    {
      std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
      closed_ = true;
    }
    incoming_cv_.notify_all();  // a thread blocked in RecvFrom returns
    return X_STATUS_SUCCESS;
  }

  int ret = rex::net::socket_close(native_handle_);
  if (ret != 0) {
    return X_STATUS_UNSUCCESSFUL;
  }

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::SetOption(uint32_t level, uint32_t optname, void* optval_ptr, uint32_t optlen) {
  if (level == 0xFFFF && (optname == 0x5801 || optname == 0x5802)) {
    // Disable socket encryption
    secure_ = false;
    return X_STATUS_SUCCESS;
  }

  if (offline_) {
    if (level == 0xFFFF && optname == 0x0020) broadcast_socket_ = true;  // SO_BROADCAST
    return X_STATUS_SUCCESS;
  }

  // t69: the guest value is big-endian; t68 showed SO_RCVBUF 131072 arriving as 512 and SO_REUSEADDR 1 as 16777216.
  uint8_t host_val[8] = {};
  const uint8_t* g = static_cast<const uint8_t*>(optval_ptr);
  void* val = optval_ptr;
  if (g && optlen == 4 && level == 0xFFFF && optname == 0x0080) {  // SO_LINGER: two 16-bit fields
    const uint16_t onoff = uint16_t((g[0] << 8) | g[1]), secs = uint16_t((g[2] << 8) | g[3]);
    std::memcpy(host_val, &onoff, 2);
    std::memcpy(host_val + 2, &secs, 2);
    val = host_val;
  } else if (g && optlen == 4) {
    const uint32_t v = (uint32_t(g[0]) << 24) | (uint32_t(g[1]) << 16) | (uint32_t(g[2]) << 8) | g[3];
    std::memcpy(host_val, &v, 4);
    val = host_val;
  }
  int ret = setsockopt(native_handle_, level, optname, (char*)val, optlen);
  if (ret < 0) {
    last_error_ = WsaFromErrno(errno);
    return X_STATUS_UNSUCCESSFUL;
  }

  // SO_BROADCAST
  if (level == 0xFFFF && optname == 0x0020) {
    broadcast_socket_ = true;
  }

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::IOControl(uint32_t cmd, uint8_t* arg_ptr) {
  if (offline_) {
    if (cmd == kFionbio && arg_ptr) {
      std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
      nonblocking_ = memory::load_and_swap<uint32_t>(arg_ptr) != 0;
      OfflineLog("{} mode", nonblocking_ ? "non-blocking" : "blocking");
    } else if (cmd == kFionread && arg_ptr) {
      std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
      const uint32_t waiting =
          incoming_packets_.empty() ? 0 : reinterpret_cast<packet*>(incoming_packets_.front())->data_len;
      memory::store_and_swap<uint32_t>(arg_ptr, waiting);
    }
    return X_STATUS_SUCCESS;
  }

  // lp3-nx netplay: the Xbox FIONBIO / FIONREAD numbers are not the host's.
  if (cmd == kFionbio && arg_ptr) {
    const bool nb = memory::load_and_swap<uint32_t>(arg_ptr) != 0;
    if (rex::net::socket_set_nonblocking(native_handle_, nb) < 0) {
      last_error_ = WsaFromErrno(errno);
      return X_STATUS_UNSUCCESSFUL;
    }
    nonblocking_ = nb;  // t77: Accept hands it to the accepted socket (Winsock does)
    return X_STATUS_SUCCESS;
  }
  if (cmd == kFionread && arg_ptr) {
    uint32_t available = 0;
    if (rex::net::socket_bytes_available(native_handle_, &available) < 0) return X_STATUS_UNSUCCESSFUL;
    memory::store_and_swap<uint32_t>(arg_ptr, available);
    return X_STATUS_SUCCESS;
  }
  int ret = rex::net::socket_ioctl(native_handle_, cmd, arg_ptr);
  if (ret < 0) {
    last_error_ = WsaFromErrno(errno);
    return X_STATUS_UNSUCCESSFUL;
  }

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::Connect(N_XSOCKADDR* name, int name_len) {
  if (offline_) {
    last_error_ = kWsaENetUnreach;  // nobody to connect to
    return X_STATUS_UNSUCCESSFUL;
  }

  // lp3-nx netplay: sa_data holds the guest's big-endian port and address.
  const auto* raw = reinterpret_cast<const uint8_t*>(name->sa_data);
  uint16_t port = uint16_t((raw[0] << 8) | raw[1]);
  const uint32_t addr = (uint32_t(raw[2]) << 24) | (uint32_t(raw[3]) << 16) | (uint32_t(raw[4]) << 8) | raw[5];
  if (netplay::Enabled()) port = netplay::MapConnectPort(port);
  sockaddr_in native = HostSockaddr(port, addr);
  (void)name_len;
  int ret = connect(native_handle_, reinterpret_cast<sockaddr*>(&native), sizeof(native));
  const int err = ret < 0 ? errno : 0;
  last_error_ = WsaFromErrno(err);
  if (netplay::Enabled() && netplay::LogEnabled()) {  // t69: where the game's connects go
    REXSYS_INFO("[NET] game connect to {}.{}.{}.{}:{} (guest port {}) -> {} (errno {})", addr >> 24, (addr >> 16) & 0xFF,
                (addr >> 8) & 0xFF, addr & 0xFF, port, uint16_t((raw[0] << 8) | raw[1]), ret, err);
  }
  if (ret < 0) {
    return X_STATUS_UNSUCCESSFUL;
  }

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::Bind(N_XSOCKADDR_IN* name, int name_len) {
  if (offline_) {
    std::lock_guard<std::mutex> lock(g_offline_mutex);  // SendTo reads the port under it
    bound_ = true;
    bound_port_ = name->sin_port;
    OfflineLog("bound to port {}", bound_port_);
    return X_STATUS_SUCCESS;
  }

  uint16_t port = name->sin_port;
  if (netplay::Enabled()) port = netplay::MapBindPort(port);
  sockaddr_in native = HostSockaddr(port, name->sin_addr);
  (void)name_len;
  int ret = bind(native_handle_, reinterpret_cast<sockaddr*>(&native), sizeof(native));
  if (ret < 0) {
    last_error_ = WsaFromErrno(errno);
    return X_STATUS_UNSUCCESSFUL;
  }

  bound_ = true;
  bound_port_ = name->sin_port;
  // t84: the router forwards the port, so peers on other networks reach a room hosted here (fork NetDll_bind)
  if (netplay::Enabled()) netplay::UpnpOpenPort(name->sin_port, port, type_ == X_SOCK_STREAM);

  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::Listen(int backlog) {
  if (offline_) {
    return X_STATUS_SUCCESS;  // nobody will connect
  }

  int ret = listen(native_handle_, backlog);
  if (ret < 0) {
    last_error_ = WsaFromErrno(errno);
    return X_STATUS_UNSUCCESSFUL;
  }

  return X_STATUS_SUCCESS;
}

object_ref<XSocket> XSocket::Accept(N_XSOCKADDR* name, int* name_len) {
  if (offline_) {
    last_error_ = kWsaEWouldBlock;  // no connection is ever pending
    std::memset(static_cast<void*>(name), 0, *name_len);
    *name_len = 0;
    return nullptr;
  }

  sockaddr_in n_sockaddr{};
  socklen_t n_name_len = sizeof(n_sockaddr);
  uintptr_t ret = accept(native_handle_, reinterpret_cast<sockaddr*>(&n_sockaddr), &n_name_len);
  if (ret == -1) {
    last_error_ = WsaFromErrno(errno);
    std::memset(name, 0, *name_len);
    *name_len = 0;
    return nullptr;
  }

  // lp3-nx netplay: family, then the big-endian port and address, whatever the host layout.
  if (*name_len >= int(sizeof(N_XSOCKADDR))) {
    std::memset(static_cast<void*>(name), 0, sizeof(N_XSOCKADDR));
    name->address_family = AF_INET;
    std::memcpy(name->sa_data, &n_sockaddr.sin_port, 2);
    std::memcpy(name->sa_data + 2, &n_sockaddr.sin_addr.s_addr, 4);
    *name_len = sizeof(N_XSOCKADDR);
  } else {
    *name_len = 0;
  }

  // Create a kernel object to represent the new socket, and copy parameters
  // over.
  auto socket = object_ref<XSocket>(new XSocket(kernel_state_, ret));
  socket->af_ = af_;
  socket->type_ = type_;
  socket->proto_ = proto_;
  // t77, as the fork's Accept: implicitly bound to the listener's port; and the listener's non-blocking mode, which
  // Winsock copies to the accepted socket and the Switch's stack may not.
  socket->bound_ = true;
  socket->bound_port_ = bound_port_;
  if (nonblocking_ && rex::net::socket_set_nonblocking(ret, true) == 0) socket->nonblocking_ = true;

  return socket;
}

int XSocket::Shutdown(int how) {
  if (offline_) {
    return 0;
  }
  const int ret = shutdown(native_handle_, how);
  if (ret < 0) last_error_ = WsaFromErrno(errno);
  return ret;
}

int XSocket::Recv(uint8_t* buf, uint32_t buf_len, uint32_t flags) {
  if (offline_) {
    return RecvFrom(buf, buf_len, flags, nullptr, nullptr);
  }
  const int ret = recv(native_handle_, reinterpret_cast<char*>(buf), buf_len, flags);
  if (ret < 0) last_error_ = WsaFromErrno(errno);
  return ret;
}

int XSocket::RecvFrom(uint8_t* buf, uint32_t buf_len, uint32_t flags, N_XSOCKADDR_IN* from,
                      uint32_t* from_len) {
  if (offline_) {
    // A datagram one of the process's own sockets sent here, else what a socket with no traffic does: a
    // non-blocking one reports WSAEWOULDBLOCK, a blocking one waits (until the socket is closed).
    std::unique_lock<std::mutex> lock(incoming_packet_mutex_);
    if (incoming_packets_.empty() && !closed_) {
      if (nonblocking_) {
        last_error_ = kWsaEWouldBlock;
        return -1;
      }
      OfflineLog("a blocking recvfrom waits (nothing arrives from outside)");
      incoming_cv_.wait(lock, [this] { return !incoming_packets_.empty() || closed_; });
    }
    if (incoming_packets_.empty()) {
      last_error_ = kWsaEIntr;  // closed while it waited
      return -1;
    }
    uint8_t* raw = incoming_packets_.front();
    incoming_packets_.pop();
    const packet* pkt = reinterpret_cast<const packet*>(raw);
    const uint32_t data_len = pkt->data_len;
    std::memcpy(buf, pkt->data, std::min(data_len, buf_len));
    if (from) {
      from->sin_family = 2;  // AF_INET
      from->sin_addr = pkt->src_ip;
      from->sin_port = pkt->src_port;
      std::memset(from->x_sin_zero, 0, sizeof(from->x_sin_zero));
    }
    if (from_len) {
      *from_len = sizeof(XSOCKADDR_IN);
    }
    delete[] raw;
    return int(std::min(data_len, buf_len));
  }

  // Pop from secure packets first
  // TODO(DrChat): Enable when I commit XNet
  /*
  {
    std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
    if (incoming_packets_.size()) {
      packet* pkt = (packet*)incoming_packets_.front();
      int data_len = pkt->data_len;
      std::memcpy(buf, pkt->data, std::min((uint32_t)pkt->data_len, buf_len));

      from->sin_family = 2;
      from->sin_addr = pkt->src_ip;
      from->sin_port = pkt->src_port;

      incoming_packets_.pop();
      uint8_t* pkt_ui8 = (uint8_t*)pkt;
      delete[] pkt_ui8;

      return data_len;
    }
  }
  */

  sockaddr_in nfrom;
  socklen_t nfromlen = sizeof(sockaddr_in);
  int ret = recvfrom(native_handle_, reinterpret_cast<char*>(buf), buf_len, flags,
                     (sockaddr*)&nfrom, &nfromlen);
  if (ret < 0) last_error_ = WsaFromErrno(errno);
  if (from) {
    from->sin_family = 2;                            // AF_INET (lp3-nx: BSD hosts have sin_len first)
    from->sin_addr = ntohl(nfrom.sin_addr.s_addr);  // BE <- BE
    from->sin_port = ntohs(nfrom.sin_port);         // lp3-nx netplay: was stored in network order twice
    if (netplay::Enabled()) from->sin_port = netplay::UnmapPort(from->sin_port);  // t69: the guest's port
    std::memset(from->x_sin_zero, 0, sizeof(from->x_sin_zero));
  }

  if (from_len) {
    *from_len = nfromlen;
  }

  return ret;
}

int XSocket::Send(const uint8_t* buf, uint32_t buf_len, uint32_t flags) {
  if (offline_) {
    return int(buf_len);  // never connected: sent to nobody
  }
  const int ret = send(native_handle_, reinterpret_cast<const char*>(buf), buf_len, flags);
  if (ret < 0) last_error_ = WsaFromErrno(errno);
  return ret;
}

int XSocket::SendTo(uint8_t* buf, uint32_t buf_len, uint32_t flags, N_XSOCKADDR_IN* to,
                    uint32_t to_len) {
  if (offline_) {
    // Sent, as far as the game can tell. Delivered when one of the process's own sockets is bound to the port
    // (whatever the address: there is no other machine); lost otherwise, as on a network with nobody listening.
    bool delivered = false;
    uint16_t port = 0;
    if (to) {
      port = to->sin_port;
      std::lock_guard<std::mutex> lock(g_offline_mutex);
      for (XSocket* target : g_offline_sockets) {
        if (target->bound_ && target->bound_port_ == port && target->type_ == type_) {
          delivered = target->QueuePacket(0x7F000001u, bound_port_, buf, buf_len);  // from 127.0.0.1
          break;
        }
      }
    }
    OfflineLog("sendto of {} bytes to port {}: {}", buf_len, port,
               delivered ? "delivered to this process's own socket" : "nobody listens there");
    return int(buf_len);
  }

  // Send 2 copies of the packet: One to XNet (for network security) and an
  // unencrypted copy for other Xenia hosts.
  // TODO(DrChat): Enable when I commit XNet.
  /*
  auto xam = kernel_state()->GetKernelModule<xam::XamModule>("xam.xex");
  auto xnet = xam->xnet();
  if (xnet) {
    xnet->SendPacket(this, to, buf, buf_len);
  }
  */

  // lp3-nx netplay: host byte order and layout (the old code stored the host-order numbers as they were).
  sockaddr_in nto{};
  if (to) {
    uint16_t port = to->sin_port;
    if (netplay::Enabled()) port = netplay::MapConnectPort(port);
    nto = HostSockaddr(port, to->sin_addr);
  }

  (void)to_len;
  const int ret = sendto(native_handle_, reinterpret_cast<char*>(buf), buf_len, flags,
                         to ? reinterpret_cast<sockaddr*>(&nto) : nullptr, to ? sizeof(nto) : 0);
  if (ret < 0) last_error_ = WsaFromErrno(errno);
  return ret;
}

X_STATUS XSocket::GetOption(uint32_t level, uint32_t optname, uint8_t* out_be, uint32_t* optlen) {
  if (!out_be || !optlen || *optlen < 4) {
    last_error_ = 10014;  // WSAEFAULT
    return X_STATUS_UNSUCCESSFUL;
  }
  uint32_t v = 0;
  if (offline_) {
    if (level == 0xFFFF && optname == 0x1008) v = type_ == Type::X_SOCK_STREAM ? 1 : 2;  // SO_TYPE
  } else {
    int host = 0;
    socklen_t len = sizeof(host);
    if (getsockopt(native_handle_, level, optname, &host, &len) < 0) {
      last_error_ = WsaFromErrno(errno);
      return X_STATUS_UNSUCCESSFUL;
    }
    v = uint32_t(host);
    if (level == 0xFFFF && optname == 0x1007) v = WsaFromErrno(host);  // SO_ERROR: a pending connect's result
  }
  out_be[0] = uint8_t(v >> 24);
  out_be[1] = uint8_t(v >> 16);
  out_be[2] = uint8_t(v >> 8);
  out_be[3] = uint8_t(v);
  *optlen = 4;
  return X_STATUS_SUCCESS;
}

X_STATUS XSocket::GetName(uint8_t* out, uint32_t* name_len) {
  if (!out || !name_len || *name_len < 16) {
    last_error_ = 10014;  // WSAEFAULT
    return X_STATUS_UNSUCCESSFUL;
  }
  uint16_t port = bound_port_;
  uint32_t addr = 0;
  if (!offline_) {
    sockaddr_in n{};
    socklen_t len = sizeof(n);
    if (getsockname(native_handle_, reinterpret_cast<sockaddr*>(&n), &len) < 0) {
      last_error_ = WsaFromErrno(errno);
      return X_STATUS_UNSUCCESSFUL;
    }
    port = ntohs(n.sin_port);
    if (netplay::Enabled()) port = netplay::UnmapPort(port);
    addr = ntohl(n.sin_addr.s_addr);
  }
  std::memset(out, 0, 16);
  out[1] = 2;  // AF_INET, big-endian
  out[2] = uint8_t(port >> 8);
  out[3] = uint8_t(port);
  out[4] = uint8_t(addr >> 24);
  out[5] = uint8_t(addr >> 16);
  out[6] = uint8_t(addr >> 8);
  out[7] = uint8_t(addr);
  *name_len = 16;
  return X_STATUS_SUCCESS;
}

bool XSocket::QueuePacket(uint32_t src_ip, uint16_t src_port, const uint8_t* buf, size_t len) {
  packet* pkt = reinterpret_cast<packet*>(new uint8_t[sizeof(packet) + len]);
  pkt->src_ip = src_ip;
  pkt->src_port = src_port;

  pkt->data_len = (uint16_t)len;
  std::memcpy(pkt->data, buf, len);

  {
    std::lock_guard<std::mutex> lock(incoming_packet_mutex_);
    incoming_packets_.push((uint8_t*)pkt);
  }
  incoming_cv_.notify_one();  // an offline socket's blocked RecvFrom

  // TODO: Limit on number of incoming packets?
  return true;
}

}  // namespace rex::system
