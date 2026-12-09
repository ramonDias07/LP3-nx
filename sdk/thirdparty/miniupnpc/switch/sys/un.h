/* lp3-nx: the Switch has no unix sockets; miniupnpc only uses this for minissdpd, which fails at runtime and
 * falls back to SSDP multicast discovery. */
#pragma once
#include <stdint.h>
#ifndef AF_UNIX
#define AF_UNIX 1
#endif
struct sockaddr_un {
  uint16_t sun_family;
  char sun_path[108];
};
