/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * lp3-nx netplay (2026-12-03): client of Xenia-WebServices, ported from Xenia
 * Canary Netplay (XLiveAPI.cpp/.h, user_property.cc, user_data.cc). Plain
 * HTTP + JSON; libcurl on Switch only. Everything here is idle while the
 * netplay_api_address cvar is empty.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/types.h>

namespace rex::kernel::xam::netplay {

// --- Switches -----------------------------------------------------------------------------------------------------

// netplay_api_address is not empty.
bool Enabled();
// netplay_log: [NET] lines.
bool LogEnabled();
// One-time bring-up (sockets, nifm, curl, whoami, ports, player registration). True when the server answered.
bool EnsureInit();

// --- Guest structures shared with xsession / xam_net ---------------------------------------------------------------

// XNADDR as the guest sees it (in_addr fields are network order = big-endian numbers).
struct X_XNADDR {
  rex::be<uint32_t> ina;
  rex::be<uint32_t> inaOnline;
  rex::be<uint16_t> wPortOnline;
  uint8_t abEnet[6];
  uint8_t abOnline[20];  // abOnline[16] = platform type (1 = Xbox 360)
};
static_assert(sizeof(X_XNADDR) == 0x24, "X_XNADDR");

struct X_XNKID {
  uint8_t ab[8];
};
struct X_XNKEY {
  uint8_t ab[16];
};

struct X_XSESSION_INFO {
  X_XNKID sessionID;
  X_XNADDR hostAddress;
  X_XNKEY keyExchangeKey;
};
static_assert(sizeof(X_XSESSION_INFO) == 0x3C, "X_XSESSION_INFO");

// --- Console identity -----------------------------------------------------------------------------------------------

constexpr uint16_t kPlayerPort = 36000;
constexpr uint32_t kLoopback = 0x7F000001;
constexpr uint32_t kBroadcast = 0xFFFFFFFF;

uint64_t MacUint64();                          // 48-bit, locally administered, persisted
uint64_t OnlineXuid();                         // t73: 0009 + 31 random bits, one per console, persisted
void MacBytes(uint8_t out[6]);                 // abEnet order
uint64_t MachineIdFromMac(uint64_t mac);       // 0xFA00000000000000 | mac (fork GetMachineId)
uint32_t OnlineIp();                           // host-order number (whoami, else the nifm address)
uint32_t LocalIp();                            // host-order number of the console's interface (0 if unknown)
std::string IpToString(uint32_t ip);           // host-order number -> dotted
uint32_t StringToIp(const std::string& s);     // dotted -> host-order number (0 on error)
std::string MacToString(uint64_t mac, bool upper);  // 12 hex digits

// fork XLiveAPI::IpGetConsoleXnAddr / GetXnAddrFromSessionObject
void IpGetConsoleXnAddr(X_XNADDR* out);

// XNKID <-> uint64 (big-endian bytes), fork Uint64toXNKID / XNKIDtoUint64.
void Uint64ToXnkid(uint64_t id, X_XNKID* out);
uint64_t XnkidToUint64(const X_XNKID* id);
void GenerateIdentityExchangeKey(X_XNKEY* key);

// --- Properties (fork user_property / user_data) ------------------------------------------------------------------

enum : uint8_t {
  kTypeContext = 0,
  kTypeInt32 = 1,
  kTypeInt64 = 2,
  kTypeDouble = 3,
  kTypeWString = 4,
  kTypeFloat = 5,
  kTypeBinary = 6,
  kTypeDateTime = 7,
};
constexpr uint32_t kMaxUserDataSize = 0x3E8;

constexpr uint32_t XPROPERTY_GAMER_PUID = 0x20008107;
constexpr uint32_t XPROPERTY_GAMER_HOSTNAME = 0x40008109;
constexpr uint32_t XPROPERTY_PLATFORM_TYPE = 0x10008201;  // int32, 1 = Xbox 360
constexpr uint32_t XCONTEXT_PRESENCE = 0x00008001;
constexpr uint32_t XCONTEXT_GAME_TYPE = 0x0000800A;
constexpr uint32_t XCONTEXT_GAME_MODE = 0x0000800B;

// XUSER_PROPERTY as the guest sees it: id, pad, X_USER_DATA {type, pad[7], 8-byte big-endian union}.
struct X_XUSER_PROPERTY {
  rex::be<uint32_t> property_id;
  rex::be<uint32_t> pad;
  uint8_t type;
  uint8_t pad2[7];
  uint8_t data[8];  // union; wstring/binary: be32 size, be32 guest pointer
};
static_assert(sizeof(X_XUSER_PROPERTY) == 0x18, "X_XUSER_PROPERTY");

struct X_XUSER_CONTEXT {
  rex::be<uint32_t> context_id;
  rex::be<uint32_t> value;
};

class Property {
 public:
  Property() = default;
  // fork Property(id, size, ptr): non-extended types copy up to 8 raw big-endian bytes; extended keep the bytes.
  Property(uint32_t id, uint32_t size, const uint8_t* ptr);
  static Property Context(uint32_t id, uint32_t value);
  static Property Int64(uint32_t id, int64_t value);
  static Property WString(uint32_t id, const std::string& utf8);

  uint32_t id() const { return id_; }
  uint8_t type() const { return type_; }
  bool IsContext() const { return type_ == kTypeContext; }
  bool Extended() const { return type_ == kTypeWString || type_ == kTypeBinary; }
  uint32_t ExtendedSize() const { return static_cast<uint32_t>(extended_.size()); }
  uint32_t ContextValue() const;  // first big-endian word of the union

  std::string SerializeToBase64() const;
  static std::optional<Property> DeserializeBase64(const std::string& b64);

  // fork Property::WriteToGuest. For extended types the caller has put a guest buffer of ExtendedSize() at the
  // union's pointer word.
  void WriteToGuest(X_XUSER_PROPERTY* out) const;

 private:
  uint32_t id_ = 0;
  uint8_t type_ = 0;
  uint8_t data_[8] = {};
  std::vector<uint8_t> extended_;
};

// fork UserTracker subset for the local players (one table for the console: the properties a title sets).
void StoreProperty(const Property& property);
void StoreContext(uint32_t id, uint32_t value);
uint32_t GetContextValue(uint32_t id);  // 0 when unset
void AddDefaultProperties(uint64_t xuid, const std::string& gamertag);
std::vector<Property> AllStoredProperties();

// fork user_property get_valid_data_size
uint32_t ValidDataSize(uint32_t property_id, uint32_t size);

// --- Port mappings (fork DownloadPortMappings / UPnP maps) ---------------------------------------------------------

uint16_t MapConnectPort(uint16_t port);
uint16_t MapBindPort(uint16_t port);
// t69: the guest port behind a host port (reverse of the maps, then of the low-port offset).
uint16_t UnmapPort(uint16_t port);
// t69: Horizon refuses bind below 1024 (EACCES), so Xbox ports there (VDP 1000-1019) move up by this.
constexpr uint16_t kLowPortOffset = 36000;

// --- Server objects ---------------------------------------------------------------------------------------------------

struct SessionJson {
  uint64_t id = 0;
  uint64_t xuid = 0;
  uint32_t flags = 0;
  uint32_t public_slots = 0;
  uint32_t private_slots = 0;
  std::string host_address;
  uint64_t mac = 0;
  uint16_t port = 0;
  uint32_t open_public = 0;
  uint32_t open_private = 0;
  uint32_t filled_public = 0;
  uint32_t filled_private = 0;
};

struct PlayerJson {
  uint64_t xuid = 0;
  uint64_t machine_id = 0;
  std::string host_address;
  std::string gamertag;
  uint64_t mac = 0;
  uint64_t session_id = 0;
  uint16_t port = 0;
};

struct ArbitrationMachine {
  uint64_t machine_id = 0;
  std::vector<uint64_t> xuids;
};

// fork XLiveAPI::GetXnAddrFromSessionObject
void XnAddrFromSession(const SessionJson& session, X_XNADDR* out);

// --- Routes (fork XLiveAPI) ---------------------------------------------------------------------------------------

struct SessionCreateArgs {
  uint32_t flags = 0;
  uint32_t public_slots = 0;
  uint32_t private_slots = 0;
  uint32_t user_index = 0;
  uint64_t xuid = 0;
};

bool FindPlayer(const std::string& ip, PlayerJson* out);
void XSessionCreate(uint64_t session_id, const SessionCreateArgs& args);
SessionJson XSessionGet(uint64_t session_id);
void DeleteSession(uint64_t session_id);
void SessionModify(uint64_t session_id, uint32_t flags, uint32_t public_slots, uint32_t private_slots);
std::vector<SessionJson> SessionSearch(uint32_t proc_index, uint32_t num_results, uint32_t num_users,
                                       uint64_t searcher_xuid, const std::vector<Property>& filters);
bool SessionMigrate(uint64_t session_id, uint64_t xuid, SessionJson* out);
std::vector<ArbitrationMachine> SessionArbitration(uint64_t session_id);
bool SessionPropertiesSet(uint64_t session_id);
std::vector<Property> SessionPropertiesGet(uint64_t session_id, uint32_t query_id);
void SessionJoinRemote(uint64_t session_id, const std::unordered_map<uint64_t, bool>& members);
void SessionLeaveRemote(uint64_t session_id, const std::vector<uint64_t>& xuids);
void SessionPreJoin(uint64_t session_id, const std::set<uint64_t>& xuids);
bool QoSPost(uint64_t session_id, const std::vector<uint8_t>& data);
// Returns the HTTP status (200 with a body, 204 without one); body filled on 200.
long QoSGet(uint64_t session_id, std::vector<uint8_t>* body);
bool UpdateQoSCache(uint64_t session_id, const std::vector<uint8_t>& payload);
// t71: posts the last QoS data the game set for a session that has none yet (no-op without one).
void PostLastQoS(uint64_t session_id, const char* why);

// Systemlink id shared by the console's systemlink sessions (fork Get/SetSystemlinkID).
uint64_t GetSystemlinkId();
void SetSystemlinkId(uint64_t id);

// XNetInAddrToXnAddr cache (fork macAddressCache / sessionIdCache).
void ClearXnAddrCache();
uint64_t CachedMacFor(uint32_t online_ip, uint64_t* session_id_out);

// Runs fn on a detached host thread (fork kernel_state()->QueueDispatch).
void Dispatch(std::function<void()> fn);

}  // namespace rex::kernel::xam::netplay
