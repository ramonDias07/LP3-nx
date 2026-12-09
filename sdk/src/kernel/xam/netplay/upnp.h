/**
 * lp3-nx netplay (2026-12-08): UPnP port forwarding for hosting over the internet, after Xenia Canary Netplay's
 * kernel/upnp.cc (AdrianCassar/xenia-canary, netplay_canary_experimental), on miniupnpc 2.3.3 (BSD).
 * Every guest bind of a TCP/UDP port asks the router (IGD) to forward that port to this console, so a player on
 * another network can reach the room this console hosts. Idle when netplay is off or netplay_upnp is false.
 */

#pragma once

#include <cstdint>

namespace rex::kernel::xam::netplay {

// Starts router discovery on a worker thread (once). Called by the netplay bring-up.
void UpnpStart();
// Queues the forward of external guest_port (what peers send to) to this console's host_port (what the socket is
// bound to); host_port too when they differ. tcp = stream socket, else UDP (VDP included). Never blocks.
void UpnpOpenPort(uint16_t guest_port, uint16_t host_port, bool tcp);

}  // namespace rex::kernel::xam::netplay
