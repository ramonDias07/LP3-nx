/* lp3-nx: force-included when miniupnpc is built for the Switch. libnx has no interface index API; miniupnpc only
 * needs it for IPv6 scope ids and the optional multicast interface name, both unused here (IPv4 discovery). */
#pragma once
#if defined(__SWITCH__)
static inline unsigned int if_nametoindex(const char* name) { (void)name; return 0; }
static inline char* if_indextoname(unsigned int index, char* name) { (void)index; (void)name; return 0; }
#endif
