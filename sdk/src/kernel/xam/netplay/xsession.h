/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * lp3-nx netplay (2026-12-03): XSession, ported from Xenia Canary Netplay
 * (xsession.h/.cc, xnet.h structures). Stats, leaderboards, presence, friends,
 * UPnP and UI notifications are left out. Only used while netplay is on.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>

#include <rex/system/xobject.h>
#include <rex/system/xtypes.h>
#include <rex/types.h>

#include "xlive_api.h"

namespace rex::kernel::xam::netplay {

constexpr uint32_t kUserMaxCount = 4;
constexpr uint32_t kUserIndexNone = 0xFE;
constexpr uint32_t kUserIndexAny = 0xFF;

// --- Errors and flags (fork xsession.h) ----------------------------------------------------------------------------

constexpr X_HRESULT X_ONLINE_E_SESSION_NOT_FOUND = 0x80155200;
constexpr X_HRESULT X_ONLINE_E_SESSION_INSUFFICIENT_PRIVILEGES = 0x80155201;
constexpr X_HRESULT X_ONLINE_E_SESSION_FULL = 0x80155202;
constexpr X_HRESULT X_ONLINE_E_SESSION_INVALID_FLAGS = 0x80155204;
constexpr X_HRESULT X_ONLINE_E_SESSION_REQUIRES_ARBITRATION = 0x80155205;
constexpr X_HRESULT X_ONLINE_E_SESSION_WRONG_STATE = 0x80155206;
constexpr X_HRESULT X_ONLINE_E_SESSION_INSUFFICIENT_BUFFER = 0x80155207;
constexpr X_HRESULT X_ONLINE_E_SESSION_NOT_LOGGED_ON = 0x80155209;
constexpr X_HRESULT X_ONLINE_E_SESSION_JOIN_ILLEGAL = 0x8015520A;
constexpr X_HRESULT X_ONLINE_E_SESSION_NOT_REGISTERED = 0x8015520C;
constexpr X_HRESULT X_ONLINE_E_SESSION_REGISTER_KEY_FAILED = 0x8015520D;

constexpr uint32_t X_CONTEXT_GAME_TYPE_RANKED = 0;
constexpr uint32_t X_CONTEXT_GAME_TYPE_STANDARD = 1;

enum SessionFlags : uint32_t {
  HOST = 0x01,
  PRESENCE = 0x02,
  STATS = 0x04,
  MATCHMAKING = 0x08,
  ARBITRATION = 0x10,
  PEER_NETWORK = 0x20,
  SOCIAL_MATCHMAKING_ALLOWED = 0x80,
  INVITES_DISABLED = 0x0100,
  JOIN_VIA_PRESENCE_DISABLED = 0x0200,
  JOIN_IN_PROGRESS_DISABLED = 0x0400,
  JOIN_VIA_PRESENCE_FRIENDS_ONLY = 0x0800,

  SINGLEPLAYER_WITH_STATS =
      PRESENCE | STATS | INVITES_DISABLED | JOIN_VIA_PRESENCE_DISABLED | JOIN_IN_PROGRESS_DISABLED,
  LIVE_MULTIPLAYER_STANDARD = PRESENCE | STATS | MATCHMAKING | PEER_NETWORK,
  LIVE_MULTIPLAYER_RANKED = LIVE_MULTIPLAYER_STANDARD | ARBITRATION,
  SYSTEMLINK = HOST | PEER_NETWORK,
  LIVE_FLAGS = PRESENCE | STATS | MATCHMAKING | ARBITRATION,
};

constexpr uint8_t XNKID_SYSTEM_LINK = 0x00;
// lp3-nx t73: Xenia Canary Netplay v6.0.0 (the build players have) takes 0xAE as the Live session's first byte
// (xnet.h XNKID_ONLINE, IsOnlinePeer: (id >> 56) == 0xAE) and its ids are AE00 + 48 random bits. The newer branch's
// 0x80 made the PC log "XNetRegisterKey: 80B7C70D9F54DEE7 (Unknown)" and never join the Switch's room (t72).
constexpr uint8_t XNKID_ONLINE_PEER = 0xAE;

enum class XSessionState : uint32_t { LOBBY = 0, REGISTRATION = 1, INGAME = 2, REPORTING = 3, DELETED = 4 };

// --- Guest structures (fork xnet.h) ----------------------------------------------------------------------------

struct X_KSESSION {
  rex::be<uint32_t> handle;
};
static_assert(sizeof(X_KSESSION) == 4, "X_KSESSION");

struct X_XSESSION_MEMBER {
  rex::be<uint64_t> OnlineXUID;
  rex::be<uint32_t> UserIndex;
  rex::be<uint32_t> Flags;  // 1 private, 2 zombie

  bool IsPrivate() const { return Flags & 1; }
  bool IsZombie() const { return Flags & 2; }
  void SetPrivate() { Flags = Flags | 1u; }
  void SetZombie() { Flags = Flags | 2u; }
};
static_assert(sizeof(X_XSESSION_MEMBER) == 0x10, "X_XSESSION_MEMBER");

#pragma pack(push, 4)
struct X_XSESSION_LOCAL_DETAILS {
  rex::be<uint32_t> UserIndexHost;
  rex::be<uint32_t> GameType;
  rex::be<uint32_t> GameMode;
  rex::be<uint32_t> Flags;
  rex::be<uint32_t> MaxPublicSlots;
  rex::be<uint32_t> MaxPrivateSlots;
  rex::be<uint32_t> AvailablePublicSlots;
  rex::be<uint32_t> AvailablePrivateSlots;
  rex::be<uint32_t> ActualMemberCount;
  rex::be<uint32_t> ReturnedMemberCount;
  rex::be<uint32_t> eState;
  uint8_t pad[4];
  rex::be<uint64_t> Nonce;  // 0x30
  X_XSESSION_INFO sessionInfo;  // 0x38
  X_XNKID xnkidArbitration;  // 0x74
  rex::be<uint32_t> SessionMembers_ptr;  // 0x7C
};
#pragma pack(pop)
static_assert(sizeof(X_XSESSION_LOCAL_DETAILS) == 0x80, "X_XSESSION_LOCAL_DETAILS");
static_assert(offsetof(X_XSESSION_LOCAL_DETAILS, Nonce) == 0x30, "Nonce");
static_assert(offsetof(X_XSESSION_LOCAL_DETAILS, sessionInfo) == 0x38, "sessionInfo");
static_assert(offsetof(X_XSESSION_LOCAL_DETAILS, xnkidArbitration) == 0x74, "xnkidArbitration");

struct X_XSESSION_SEARCHRESULT {
  X_XSESSION_INFO info;
  rex::be<uint32_t> open_public_slots;
  rex::be<uint32_t> open_private_slots;
  rex::be<uint32_t> filled_public_slots;
  rex::be<uint32_t> filled_private_slots;
  rex::be<uint32_t> properties_count;
  rex::be<uint32_t> contexts_count;
  rex::be<uint32_t> properties_ptr;
  rex::be<uint32_t> contexts_ptr;
};
static_assert(sizeof(X_XSESSION_SEARCHRESULT) == 0x5C, "X_XSESSION_SEARCHRESULT");

struct X_XSESSION_SEARCHRESULT_HEADER {
  rex::be<uint32_t> search_results_count;
  rex::be<uint32_t> search_results_ptr;
};

#pragma pack(push, 4)
struct X_XSESSION_REGISTRANT {
  rex::be<uint64_t> machine_id;
  rex::be<uint32_t> trustworthiness;
  rex::be<uint32_t> num_users;
  rex::be<uint32_t> users_ptr;
  rex::be<uint32_t> pad;  // natural alignment of the u64: the fork's struct is 0x18
};
#pragma pack(pop)
static_assert(sizeof(X_XSESSION_REGISTRANT) == 0x18, "X_XSESSION_REGISTRANT");

struct X_XSESSION_REGISTRATION_RESULTS {
  rex::be<uint32_t> registrants_count;
  rex::be<uint32_t> registrants_ptr;
};

struct XGI_SESSION_CREATE {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> flags;
  rex::be<uint32_t> num_slots_public;
  rex::be<uint32_t> num_slots_private;
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> session_info_ptr;
  rex::be<uint32_t> nonce_ptr;
};

#pragma pack(push, 4)
struct XGI_SESSION_STATE {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> flags;
  rex::be<uint64_t> session_nonce;
};

struct XGI_SESSION_ARBITRATION {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> flags;
  rex::be<uint64_t> session_nonce;
  rex::be<uint32_t> session_duration_sec;
  rex::be<uint32_t> results_buffer_size;
  rex::be<uint32_t> results_ptr;
};
#pragma pack(pop)

struct XGI_SESSION_MANAGE {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> array_count;
  rex::be<uint32_t> xuid_array_ptr;
  rex::be<uint32_t> indices_array_ptr;
  rex::be<uint32_t> private_slots_array_ptr;
};

struct XGI_SESSION_MODIFY {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> flags;
  rex::be<uint32_t> maxPublicSlots;
  rex::be<uint32_t> maxPrivateSlots;
};

struct XGI_SESSION_DETAILS {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> details_buffer_size;  // guest pointer to a be32
  rex::be<uint32_t> session_details_ptr;
  rex::be<uint32_t> reserved[3];
};

struct XGI_SESSION_MIGRATE {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> session_info_ptr;
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> reserved[3];
};

struct XGI_SESSION_MODIFYSKILL {
  rex::be<uint32_t> obj_ptr;
  rex::be<uint32_t> array_count;
  rex::be<uint32_t> xuid_array_ptr;
  rex::be<uint32_t> reserved[3];
};

struct XGI_SESSION_SEARCH {
  rex::be<uint32_t> proc_index;
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> num_results;
  rex::be<uint16_t> num_props;
  rex::be<uint16_t> num_ctx;
  rex::be<uint32_t> props_ptr;
  rex::be<uint32_t> ctx_ptr;
  rex::be<uint32_t> results_buffer_size;
  rex::be<uint32_t> search_results_ptr;
};
static_assert(sizeof(XGI_SESSION_SEARCH) == 0x20, "XGI_SESSION_SEARCH");

struct XGI_SESSION_SEARCH_EX {
  XGI_SESSION_SEARCH session_search;
  rex::be<uint32_t> num_users;
};
static_assert(sizeof(XGI_SESSION_SEARCH_EX) == 0x24, "XGI_SESSION_SEARCH_EX");

struct XGI_SESSION_SEARCH_WEIGHTED {
  rex::be<uint32_t> proc_index;
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> num_results;
  rex::be<uint16_t> num_weighted_properties;
  rex::be<uint16_t> num_weighted_contexts;
  rex::be<uint32_t> weighted_search_properties_ptr;
  rex::be<uint32_t> weighted_search_contexts_ptr;
  rex::be<uint16_t> num_props;
  rex::be<uint16_t> num_ctx;
  rex::be<uint32_t> non_weighted_search_properties_ptr;
  rex::be<uint32_t> non_weighted_search_contexts_ptr;
  rex::be<uint32_t> results_buffer_size;
  rex::be<uint32_t> search_results_ptr;
  rex::be<uint32_t> num_users;
  rex::be<uint32_t> weighted_search;
};

struct XGI_SESSION_SEARCH_BYID {
  rex::be<uint32_t> user_index;
  X_XNKID session_id;
  rex::be<uint32_t> results_buffer_size;
  rex::be<uint32_t> search_results_ptr;
};

struct XGI_SESSION_SEARCH_BYIDS {
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> num_session_ids;
  rex::be<uint32_t> session_ids_ptr;
  rex::be<uint32_t> results_buffer_size;
  rex::be<uint32_t> search_results_ptr;
  rex::be<uint32_t> reserved[3];
};

#pragma pack(push, 4)
struct XGI_XUSER_SET_CONTEXT {
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> unused;
  rex::be<uint64_t> xuid;
  X_XUSER_CONTEXT context;
};
static_assert(sizeof(XGI_XUSER_SET_CONTEXT) == 0x18, "XGI_XUSER_SET_CONTEXT");

struct XGI_XUSER_SET_PROPERTY {
  rex::be<uint32_t> user_index;
  rex::be<uint32_t> unused;
  rex::be<uint64_t> xuid;
  rex::be<uint32_t> property_id;
  rex::be<uint32_t> data_size;
  rex::be<uint32_t> data_address;
  rex::be<uint32_t> pad;
};
static_assert(sizeof(XGI_XUSER_SET_PROPERTY) == 0x20, "XGI_XUSER_SET_PROPERTY");
#pragma pack(pop)

// --- XSession ---------------------------------------------------------------------------------------------------------

class XSession : public rex::system::XObject {
 public:
  static const rex::system::XObject::Type kObjectType = rex::system::XObject::Type::Session;

  explicit XSession(rex::system::KernelState* kernel_state);

  X_STATUS Initialize();

  X_HRESULT CreateSession(uint32_t user_index, uint8_t public_slots, uint8_t private_slots, uint32_t flags,
                          uint32_t session_info_ptr, uint32_t nonce_ptr);
  X_HRESULT DeleteSession();
  X_HRESULT JoinSession(XGI_SESSION_MANAGE* data);
  X_HRESULT LeaveSession(XGI_SESSION_MANAGE* data);
  X_HRESULT ModifySession(XGI_SESSION_MODIFY* data);
  X_HRESULT GetSessionDetails(XGI_SESSION_DETAILS* data);
  X_HRESULT MigrateHost(XGI_SESSION_MIGRATE* data);
  X_HRESULT RegisterArbitration(XGI_SESSION_ARBITRATION* data);
  X_HRESULT ModifySkill(XGI_SESSION_MODIFYSKILL* data);
  X_HRESULT StartSession();
  X_HRESULT EndSession();

  static X_HRESULT GetSessions(XGI_SESSION_SEARCH* search, uint32_t num_users);
  static X_HRESULT GetWeightedSessions(XGI_SESSION_SEARCH_WEIGHTED* search, uint32_t num_users);
  static X_HRESULT GetSessionByID(XGI_SESSION_SEARCH_BYID* search);
  static X_HRESULT GetSessionByIDs(XGI_SESSION_SEARCH_BYIDS* search);

  bool IsCreated() const { return state_ & kStateCreated; }
  bool IsHost() const { return state_ & kStateHost; }
  bool IsDeleted() const { return state_ & kStateDeleted; }
  uint64_t session_id() const { return session_id_; }

 private:
  enum : uint32_t { kStateCreated = 1, kStateHost = 2, kStateDeleted = 4, kStateMigrated = 8 };

  uint32_t Flags() const { return local_details_.Flags; }
  bool IsOfflineSession() const { return Flags() == 0; }
  bool IsXboxLiveSession() const { return (Flags() & LIVE_FLAGS) != 0; }
  bool IsSystemlinkSession() const { return !IsXboxLiveSession() && (Flags() & SYSTEMLINK) != 0; }
  bool IsJoinInProgressBlocked() const {
    return (Flags() & JOIN_IN_PROGRESS_DISABLED) && local_details_.eState == uint32_t(XSessionState::INGAME);
  }
  uint32_t MembersCount() const { return static_cast<uint32_t>(local_members_.size() + remote_members_.size()); }
  void UpdateGameMode();

  void CreateHostSession(X_XSESSION_INFO* info, rex::be<uint64_t>* nonce, uint32_t user_index,
                         uint32_t public_slots, uint32_t private_slots, uint32_t flags);
  void JoinExistingSession(X_XSESSION_INFO* info);

  static void GetSessionByIDs(const X_XNKID* ids, uint32_t count, uint32_t results_ptr, uint32_t results_size);
  static void FillSearchResult(const SessionJson& session, X_XSESSION_SEARCHRESULT* result);

  uint64_t session_id_ = 0;
  uint64_t owner_xuid_ = 0;
  uint32_t state_ = 0;
  X_XSESSION_LOCAL_DETAILS local_details_{};
  std::map<uint64_t, X_XSESSION_MEMBER> local_members_;
  std::map<uint64_t, X_XSESSION_MEMBER> remote_members_;
};

// XGI messages of the session family (and the property/context setters, which are only recorded). Returns false
// when the message is not one of them: xgi_app then handles it as before.
bool DispatchXgiMessage(uint32_t message, uint32_t buffer_ptr, uint32_t buffer_length, X_HRESULT* result);

// XamSessionCreateHandle / XamSessionRefObjByHandle (fork xam_user.cc).
uint32_t SessionCreateHandle(uint32_t* handle_out);
uint32_t SessionRefObjByHandle(uint32_t handle, uint32_t* obj_out);

}  // namespace rex::kernel::xam::netplay
