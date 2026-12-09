#include <rex/net/socket.h>
#include <rex/platform.h>

static_assert(REX_PLATFORM_LINUX || REX_PLATFORM_MAC, "This file is POSIX-only");

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <mutex>

#if REX_PLATFORM_SWITCH
#include <switch.h>
#endif

namespace rex::net {

int socket_close(SocketHandle handle) {
  return close(static_cast<int>(handle));
}

int socket_ioctl(SocketHandle handle, uint32_t cmd, uint8_t* arg) {
  return ioctl(static_cast<int>(handle), cmd, arg);
}

bool socket_service_init() {
#if REX_PLATFORM_SWITCH
  static std::once_flag once;
  static bool ok = false;
  std::call_once(once, [] {
    ok = R_SUCCEEDED(socketInitializeDefault());
    if (ok) nifmInitialize(NifmServiceType_User);  // only for nifmGetCurrentIpAddress; failure is not fatal
  });
  return ok;
#else
  return true;
#endif
}

int socket_set_nonblocking(SocketHandle handle, bool nonblocking) {
  const int fd = static_cast<int>(handle);
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0) return -1;
  return fcntl(fd, F_SETFL, nonblocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}

int socket_bytes_available(SocketHandle handle, uint32_t* out_bytes) {
  int value = 0;
  const int result = ioctl(static_cast<int>(handle), FIONREAD, &value);
  *out_bytes = result == 0 && value > 0 ? static_cast<uint32_t>(value) : 0;
  return result;
}

}  // namespace rex::net
