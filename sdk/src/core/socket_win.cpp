#include <rex/net/socket.h>
#include <rex/platform.h>

static_assert(REX_PLATFORM_WIN32, "This file is Windows-only");

#include "platform_win.h"

#include <WinSock2.h>

namespace rex::net {

int socket_close(SocketHandle handle) {
  return closesocket(static_cast<SOCKET>(handle));
}

int socket_ioctl(SocketHandle handle, uint32_t cmd, uint8_t* arg) {
  return ioctlsocket(static_cast<SOCKET>(handle), cmd, reinterpret_cast<u_long*>(arg));
}

bool socket_service_init() { return true; }  // WSAStartup is done by the runtime

int socket_set_nonblocking(SocketHandle handle, bool nonblocking) {
  u_long value = nonblocking ? 1 : 0;
  return ioctlsocket(static_cast<SOCKET>(handle), FIONBIO, &value);
}

int socket_bytes_available(SocketHandle handle, uint32_t* out_bytes) {
  u_long value = 0;
  const int result = ioctlsocket(static_cast<SOCKET>(handle), FIONREAD, &value);
  *out_bytes = result == 0 ? static_cast<uint32_t>(value) : 0;
  return result;
}

}  // namespace rex::net
