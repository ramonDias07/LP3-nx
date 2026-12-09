/**
 * @file        net/socket.h
 * @brief       Platform-agnostic socket operations
 */
#pragma once

#include <cstdint>

namespace rex::net {

using SocketHandle = int64_t;
constexpr SocketHandle kInvalidSocket = -1;

int socket_close(SocketHandle handle);
int socket_ioctl(SocketHandle handle, uint32_t cmd, uint8_t* arg);

// lp3-nx netplay: brings up the host socket service once (Switch: socketInitializeDefault + nifm; other
// platforms: nothing to do). Shared by log_network and netplay so the service is never initialized twice.
bool socket_service_init();
// Host FIONBIO / FIONREAD with host-order values (the guest passes big-endian ones).
int socket_set_nonblocking(SocketHandle handle, bool nonblocking);
int socket_bytes_available(SocketHandle handle, uint32_t* out_bytes);

}  // namespace rex::net
