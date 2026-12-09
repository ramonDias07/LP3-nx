/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * lp3-nx netplay (2026-12-03): ported from Xenia Canary Netplay xsession.cc and
 * the session cases of xgi_app.cc / xam_user.cc. Differences from the fork are
 * marked "lp3-nx:".
 */

#include "xsession.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <random>
#include <set>
#include <unordered_map>
#include <vector>

#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/object_table.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xmemory.h>

#ifdef __SWITCH__
extern "C" void randomGet(void* buf, size_t len);  // libnx <switch/kernel/random.h>
#endif

namespace rex::kernel::xam {
// xam_user.cpp: XUID of a signed-in user index (profile or guest), 0 when nobody is signed in there.
uint64_t SignedInXuid(uint32_t user_index);
}  // namespace rex::kernel::xam

namespace rex::kernel::xam::netplay {

using rex::system::KernelState;
using rex::system::object_ref;

#define SES_LOG(...)                             \
  do {                                           \
    if (LogEnabled()) REXKRNL_INFO(__VA_ARGS__); \
  } while (0)

namespace {

// Live session this console hosts: its properties go to the server when the title changes them (fork xgi_app
// B0006/B0007 -> SessionPropertiesSet).
std::atomic<uint64_t> g_hosted_live_session{0};

rex::memory::Memory* Mem() { return REX_KERNEL_MEMORY(); }

template <typename T>
T* Guest(uint32_t address) {
  return Mem()->TranslateVirtual<T*>(address);
}

// lp3-nx t70: devkitA64's std::random_device is an mt19937 with a fixed seed: t69 created every session as
// 8091BB5C22AE9EF6 (two Switches would share one id). The system's generator, as XNetRandom.
uint64_t Random64() {
  uint64_t v = 0;
#ifdef __SWITCH__
  randomGet(&v, sizeof(v));
#else
  std::random_device rd;
  v = (uint64_t(rd()) << 32) ^ rd();
#endif
  return v;
}

uint64_t GenerateSessionId(uint8_t mask) {
  return (uint64_t(mask) << 56) | (Random64() & 0x0000FFFFFFFFFFFFull);  // t73: as Xenia v6 (AE00xxxxxxxxxxxx)
}

bool IsOnlineXuid(uint64_t xuid) { return (xuid >> 48) == 0x0009; }
bool IsGuestXuid(uint64_t xuid) {
  const uint32_t high = static_cast<uint32_t>(xuid >> 48);
  return (high & 0x000F) == 0x9 && (high & 0x00C0) > 0;
}

// lp3-nx: the console's own XUIDs (profile 0xB13E... and its guests) are not 0009 online XUIDs; the fork's
// JOIN_ILLEGAL check would turn away every other Switch running this port.
bool IsSwitchXuid(uint64_t xuid) {
  auto* ks = rex::system::kernel_state();  // t73: the profile's XUID (SignedInXuid(0) is the online one now)
  const uint64_t own = ks && ks->user_profile() ? ks->user_profile()->xuid() : 0;
  return own && (((xuid ^ own) >> 48) & ~0xC0ull) == 0;  // bits 54-55: guest number
}

uint32_t UserIndexForXuid(uint64_t xuid) {
  for (uint32_t i = 0; i < kUserMaxCount; ++i) {
    if (xuid && SignedInXuid(i) == xuid) return i;
  }
  return kUserIndexNone;
}

uint32_t SignedInCount() {
  uint32_t n = 0;
  for (uint32_t i = 0; i < kUserMaxCount; ++i) n += SignedInXuid(i) ? 1 : 0;
  return n;
}

object_ref<XSession> LookupSession(uint32_t obj_ptr) {
  if (!obj_ptr) return object_ref<XSession>(nullptr);
  const auto* ks = Guest<X_KSESSION>(obj_ptr);
  return REX_KERNEL_OBJECTS()->LookupObject<XSession>(ks->handle);
}

// lp3-nx t86: the title sets contexts/properties almost every frame. Each change queued one POST on the single
// background worker; against the public server (~1 s a request) the queue never drained (t85: 151 back-to-back
// POSTs), so prejoin waited 33 s, the host dropped the client and leave/delete on cancel never ran (endless
// loading). Coalesced: at most one properties POST waits in the queue; it sends the latest values when it runs.
std::atomic<bool> g_properties_pending{false};

void PostPropertiesAsync(uint64_t session_id) {
  if (!session_id) return;
  if (g_properties_pending.exchange(true)) return;
  Dispatch([] {
    g_properties_pending.store(false);
    const uint64_t id = g_hosted_live_session.load();
    if (id) SessionPropertiesSet(id);
  });
}

const char* SessionKind(uint32_t flags) {
  if (!flags) return "offline";
  if (flags & LIVE_FLAGS) return "live";
  if (flags & SYSTEMLINK) return "systemlink";
  return "other";
}

// Search filters (fork XLiveAPI::SessionSearch): contexts and properties of the query.
std::vector<Property> SearchFilters(uint32_t num_props, uint32_t props_ptr, uint32_t num_ctx, uint32_t ctx_ptr) {
  std::vector<Property> filters;
  if (ctx_ptr) {
    const auto* ctx = Guest<X_XUSER_CONTEXT>(ctx_ptr);
    for (uint32_t i = 0; i < num_ctx; ++i) filters.push_back(Property::Context(ctx[i].context_id, ctx[i].value));
  }
  if (props_ptr) {
    const auto* props = Guest<X_XUSER_PROPERTY>(props_ptr);
    for (uint32_t i = 0; i < num_props; ++i) {
      const uint32_t id = props[i].property_id;
      const uint8_t type = static_cast<uint8_t>(id >> 28);
      if (type == kTypeWString || type == kTypeBinary) {
        // lp3-nx: the bytes the union points to (the fork hands the union itself to Property).
        const uint32_t size = std::min<uint32_t>(
            (uint32_t(props[i].data[0]) << 24) | (uint32_t(props[i].data[1]) << 16) |
                (uint32_t(props[i].data[2]) << 8) | props[i].data[3],
            kMaxUserDataSize);
        const uint32_t ptr = (uint32_t(props[i].data[4]) << 24) | (uint32_t(props[i].data[5]) << 16) |
                             (uint32_t(props[i].data[6]) << 8) | props[i].data[7];
        filters.emplace_back(id, ptr ? size : 0, ptr ? Guest<uint8_t>(ptr) : nullptr);
      } else {
        filters.emplace_back(id, 8, props[i].data);
      }
    }
  }
  return filters;
}

}  // namespace

// --- XSession ---------------------------------------------------------------------------------------------------------

XSession::XSession(KernelState* kernel_state) : XObject(kernel_state, kObjectType) {
  session_id_ = 0;
  owner_xuid_ = 0;
  local_details_.UserIndexHost = kUserIndexNone;
  local_details_.GameType = X_CONTEXT_GAME_TYPE_STANDARD;
}

X_STATUS XSession::Initialize() {
  auto native = CreateNative(sizeof(X_KSESSION));
  if (!native) return X_STATUS_NO_MEMORY;
  reinterpret_cast<X_KSESSION*>(native)->handle = handle();
  return X_STATUS_SUCCESS;
}

void XSession::UpdateGameMode() { local_details_.GameMode = GetContextValue(XCONTEXT_GAME_MODE); }

X_HRESULT XSession::CreateSession(uint32_t user_index, uint8_t public_slots, uint8_t private_slots, uint32_t flags,
                                  uint32_t session_info_ptr, uint32_t nonce_ptr) {
  if (IsCreated()) return X_ONLINE_E_SESSION_WRONG_STATE;
  const uint64_t xuid = SignedInXuid(user_index);
  if (!xuid) return X_E_NOTFOUND;
  owner_xuid_ = xuid;

  if ((flags & JOIN_VIA_PRESENCE_DISABLED) && (flags & JOIN_VIA_PRESENCE_FRIENDS_ONLY)) {
    return X_E_INVALIDARG;
  }
  if ((flags & ARBITRATION) && !((flags & STATS) || (flags & PEER_NETWORK))) {
    return X_E_INVALIDARG;
  }
  // lp3-nx: defaults first, so a game type the title never set counts as standard (the fork reads 0 = ranked here).
  auto* profile = kernel_state()->user_profile();
  AddDefaultProperties(xuid, profile ? profile->name() : std::string());
  if (GetContextValue(XCONTEXT_GAME_TYPE) == X_CONTEXT_GAME_TYPE_RANKED && !(flags & ARBITRATION)) {
    return X_ONLINE_E_SESSION_REQUIRES_ARBITRATION;
  }
  local_details_.Flags = flags;

  auto* info = Guest<X_XSESSION_INFO>(session_info_ptr);
  GenerateIdentityExchangeKey(&info->keyExchangeKey);
  auto* nonce = Guest<rex::be<uint64_t>>(nonce_ptr);

  if (flags == STATS || (flags & HOST) || flags == SINGLEPLAYER_WITH_STATS || IsOfflineSession()) {
    CreateHostSession(info, nonce, user_index, public_slots, private_slots, flags);
  } else {
    JoinExistingSession(info);
  }

  local_details_.GameType = GetContextValue(XCONTEXT_GAME_TYPE);
  local_details_.GameMode = GetContextValue(XCONTEXT_GAME_MODE);
  local_details_.MaxPublicSlots = public_slots;
  local_details_.MaxPrivateSlots = private_slots;
  local_details_.AvailablePublicSlots = public_slots;
  local_details_.AvailablePrivateSlots = private_slots;
  local_details_.ActualMemberCount = 0;
  local_details_.ReturnedMemberCount = 0;
  local_details_.eState = uint32_t(XSessionState::LOBBY);
  local_details_.sessionInfo = *info;
  std::memset(&local_details_.xnkidArbitration, 0, sizeof(X_XNKID));
  local_details_.SessionMembers_ptr = 0;
  state_ |= kStateCreated;

  SES_LOG("[NET] session {:016X} created ({}, flags {:08X}, {} public / {} private, {})", session_id_,
          SessionKind(flags), flags, public_slots, private_slots, IsHost() ? "host" : "client");
  if (IsHost() && IsXboxLiveSession()) {
    g_hosted_live_session = session_id_;
    PostPropertiesAsync(session_id_);
  }
  return X_E_SUCCESS;
}

void XSession::CreateHostSession(X_XSESSION_INFO* info, rex::be<uint64_t>* nonce, uint32_t user_index,
                                 uint32_t public_slots, uint32_t private_slots, uint32_t flags) {
  state_ |= kStateHost;
  if (flags & HOST) {
    local_details_.UserIndexHost = user_index;
    const uint64_t n = Random64();  // t70
    if (nonce) *nonce = n;
    local_details_.Nonce = n;
  }
  const uint64_t systemlink_id = GetSystemlinkId();
  if (IsOfflineSession()) {
    session_id_ = GenerateSessionId(XNKID_SYSTEM_LINK);
  } else if (IsSystemlinkSession()) {
    if (systemlink_id) {
      session_id_ = systemlink_id;
    } else {
      session_id_ = GenerateSessionId(XNKID_SYSTEM_LINK);
      SetSystemlinkId(session_id_);
    }
  } else if (IsXboxLiveSession()) {
    session_id_ = GenerateSessionId(XNKID_ONLINE_PEER);
    SessionCreateArgs args;
    args.flags = flags;
    args.public_slots = public_slots;
    args.private_slots = private_slots;
    args.user_index = user_index;
    args.xuid = owner_xuid_;
    XSessionCreate(session_id_, args);
    PostLastQoS(session_id_, "host create");  // t71: the public room got no QoS data in t70
  } else {
    session_id_ = GenerateSessionId(XNKID_SYSTEM_LINK);  // fork: assert_always
  }
  Uint64ToXnkid(session_id_, &info->sessionID);
  IpGetConsoleXnAddr(&info->hostAddress);
}

void XSession::JoinExistingSession(X_XSESSION_INFO* info) {
  session_id_ = XnkidToUint64(&info->sessionID);
  if (((session_id_ >> 56) & 0xF0) == 0x00) return;  // systemlink (fork IsSystemlink): nothing on the server
  const SessionJson session = XSessionGet(session_id_);
  if (!session.host_address.empty()) XnAddrFromSession(session, &info->hostAddress);
}

X_HRESULT XSession::DeleteSession() {
  if (!IsCreated()) return X_E_INVALIDARG;
  if (IsDeleted()) return X_ONLINE_E_SESSION_WRONG_STATE;
  state_ |= kStateDeleted;
  if (IsHost() && IsXboxLiveSession()) {
    netplay::DeleteSession(session_id_);
    uint64_t expected = session_id_;
    g_hosted_live_session.compare_exchange_strong(expected, 0);
  }
  SES_LOG("[NET] session {:016X} deleted", session_id_);
  session_id_ = 0;
  local_details_.eState = uint32_t(XSessionState::DELETED);
  return X_E_SUCCESS;
}

X_HRESULT XSession::JoinSession(XGI_SESSION_MANAGE* data) {
  const bool has_xuids = data->xuid_array_ptr != 0;
  const bool has_indices = data->indices_array_ptr != 0;
  if (!data->array_count || has_xuids == has_indices || (has_indices && data->array_count > kUserMaxCount)) {
    return X_E_INVALIDARG;
  }
  if (IsDeleted()) return X_ONLINE_E_SESSION_WRONG_STATE;
  if (IsJoinInProgressBlocked()) return X_ONLINE_E_SESSION_FULL;

  const bool join_local = !has_xuids;
  const auto* xuid_array = Guest<rex::be<uint64_t>>(data->xuid_array_ptr);
  const auto* indices_array = Guest<rex::be<uint32_t>>(data->indices_array_ptr);
  const auto* private_array = data->private_slots_array_ptr ? Guest<rex::be<uint32_t>>(data->private_slots_array_ptr)
                                                            : nullptr;
  std::unordered_map<uint64_t, bool> members;

  for (uint32_t i = 0; i < data->array_count; ++i) {
    X_XSESSION_MEMBER member{};
    bool is_local_member = join_local;
    uint64_t member_xuid = 0;
    if (join_local) {
      const uint32_t user_index = indices_array[i];
      const uint64_t xuid_online = SignedInXuid(user_index);
      if (!xuid_online) return X_E_NOTFOUND;
      if (local_members_.count(xuid_online) || remote_members_.count(xuid_online)) return X_E_SUCCESS;
      member_xuid = xuid_online;
      member.OnlineXUID = xuid_online;
      member.UserIndex = user_index;
    } else {
      member_xuid = xuid_array[i];
      const uint32_t user_index = UserIndexForXuid(member_xuid);
      is_local_member = user_index != kUserIndexNone;
      const bool is_guest = IsGuestXuid(member_xuid);
      if (!IsOnlineXuid(member_xuid) && !is_guest && !IsSwitchXuid(member_xuid) && (Flags() & LIVE_FLAGS)) {
        return X_ONLINE_E_SESSION_JOIN_ILLEGAL;
      }
      if (is_guest && local_details_.GameType == X_CONTEXT_GAME_TYPE_RANKED) {
        return X_ONLINE_E_SESSION_JOIN_ILLEGAL;
      }
      if (remote_members_.count(member_xuid) || local_members_.count(member_xuid)) return X_E_SUCCESS;
      if (is_local_member) {
        member.OnlineXUID = SignedInXuid(user_index);
      } else if (IsOnlineXuid(member_xuid) || is_guest || IsSwitchXuid(member_xuid)) {
        member.OnlineXUID = member_xuid;
      }
      member.UserIndex = user_index;
    }

    const bool is_private = private_array && private_array[i] != 0;
    if (is_private && local_details_.AvailablePrivateSlots > 0) {
      member.SetPrivate();
      local_details_.AvailablePrivateSlots = local_details_.AvailablePrivateSlots - 1;
    } else if (local_details_.AvailablePublicSlots > 0) {
      local_details_.AvailablePublicSlots = local_details_.AvailablePublicSlots - 1;
    }
    members[member_xuid] = member.IsPrivate();
    SES_LOG("[NET] session {:016X}: {} {:016X} joins ({})", session_id_, is_local_member ? "local" : "remote",
            member_xuid, member.IsPrivate() ? "private" : "public");
    if (is_local_member) {
      local_members_.emplace(member_xuid, member);
    } else {
      remote_members_.emplace(member_xuid, member);
    }
  }

  local_details_.ActualMemberCount = MembersCount();
  local_details_.ReturnedMemberCount = MembersCount();

  const uint64_t session_id = session_id_;
  if (!members.empty() && IsHost() && IsXboxLiveSession()) {
    Dispatch([session_id, members] { SessionJoinRemote(session_id, members); });
  } else if (!members.empty() && !IsOfflineSession()) {
    std::set<uint64_t> xuids;
    for (const auto& [xuid, is_private] : members) xuids.insert(xuid);
    Dispatch([session_id, xuids] { SessionPreJoin(session_id, xuids); });
  }
  return X_E_SUCCESS;
}

X_HRESULT XSession::LeaveSession(XGI_SESSION_MANAGE* data) {
  const bool has_xuids = data->xuid_array_ptr != 0;
  const bool has_indices = data->indices_array_ptr != 0;
  if (!data->array_count || has_xuids == has_indices || (has_indices && data->array_count > kUserMaxCount)) {
    return X_E_INVALIDARG;
  }
  if (IsDeleted()) return X_ONLINE_E_SESSION_WRONG_STATE;

  const bool leave_local = !has_xuids;
  const auto* xuid_array = Guest<rex::be<uint64_t>>(data->xuid_array_ptr);
  const auto* indices_array = Guest<rex::be<uint32_t>>(data->indices_array_ptr);
  const bool is_arbitrated = Flags() & ARBITRATION;
  std::vector<uint64_t> xuids;

  for (uint32_t i = 0; i < data->array_count; ++i) {
    X_XSESSION_MEMBER* member = nullptr;
    bool is_local_member = leave_local;
    uint64_t member_xuid = 0;
    if (leave_local) {
      member_xuid = SignedInXuid(indices_array[i]);
      if (!member_xuid) return X_ONLINE_E_SESSION_NOT_LOGGED_ON;
      if (!local_members_.count(member_xuid)) return X_E_SUCCESS;
      member = &local_members_[member_xuid];
    } else {
      member_xuid = xuid_array[i];
      if (local_members_.count(member_xuid)) {
        is_local_member = true;
        member = &local_members_[member_xuid];
      } else if (remote_members_.count(member_xuid)) {
        member = &remote_members_[member_xuid];
      } else {
        return X_E_SUCCESS;
      }
    }
    if (member->IsPrivate()) {
      local_details_.AvailablePrivateSlots =
          std::min<uint32_t>(local_details_.MaxPrivateSlots, local_details_.AvailablePrivateSlots + 1);
    } else {
      local_details_.AvailablePublicSlots =
          std::min<uint32_t>(local_details_.MaxPublicSlots, local_details_.AvailablePublicSlots + 1);
    }
    if (is_arbitrated) member->SetZombie();
    if (!member->IsZombie()) {
      const bool removed =
          is_local_member ? local_members_.erase(member_xuid) != 0 : remote_members_.erase(member_xuid) != 0;
      if (removed) xuids.push_back(member_xuid);
      SES_LOG("[NET] session {:016X}: {:016X} leaves", session_id_, member_xuid);
    }
  }

  local_details_.ActualMemberCount = MembersCount();
  local_details_.ReturnedMemberCount = MembersCount();

  if (!xuids.empty() && IsHost() && IsXboxLiveSession()) {
    const uint64_t session_id = session_id_;
    Dispatch([session_id, xuids] { SessionLeaveRemote(session_id, xuids); });
  }
  return X_E_SUCCESS;
}

X_HRESULT XSession::ModifySession(XGI_SESSION_MODIFY* data) {
  const uint32_t flags = data->flags;
  const uint32_t old_flags = Flags();
  constexpr uint32_t modifiers_mask =
      INVITES_DISABLED | JOIN_VIA_PRESENCE_DISABLED | JOIN_IN_PROGRESS_DISABLED | JOIN_VIA_PRESENCE_FRIENDS_ONLY;
  if ((flags ^ old_flags) & ~(modifiers_mask | ARBITRATION)) return X_ONLINE_E_SESSION_INVALID_FLAGS;
  if (IsDeleted()) return X_ONLINE_E_SESSION_WRONG_STATE;

  X_HRESULT result = X_E_SUCCESS;
  bool changed = false;
  if (local_details_.GameType == X_CONTEXT_GAME_TYPE_RANKED) {
    if (flags != old_flags) result = X_ONLINE_E_SESSION_INVALID_FLAGS;
  } else {
    uint32_t changed_flags = flags ^ old_flags;
    if (local_details_.eState == uint32_t(XSessionState::LOBBY)) changed_flags &= ~uint32_t(ARBITRATION);
    if (changed_flags & ~modifiers_mask) {
      result = X_ONLINE_E_SESSION_INVALID_FLAGS;
    } else if (flags != old_flags) {
      local_details_.Flags = flags;
      changed = true;
    }
  }
  if (XSUCCEEDED(result)) {
    const uint32_t max_private = local_details_.MaxPrivateSlots;
    const uint32_t max_public = local_details_.MaxPublicSlots;
    const uint32_t used_private =
        max_private > local_details_.AvailablePrivateSlots ? max_private - local_details_.AvailablePrivateSlots : 0;
    const uint32_t used_public =
        max_public > local_details_.AvailablePublicSlots ? max_public - local_details_.AvailablePublicSlots : 0;
    if (data->maxPrivateSlots < used_private || data->maxPublicSlots < used_public) {
      result = X_ONLINE_E_SESSION_FULL;
    } else if (max_private != data->maxPrivateSlots || max_public != data->maxPublicSlots) {
      local_details_.MaxPrivateSlots = data->maxPrivateSlots;
      local_details_.MaxPublicSlots = data->maxPublicSlots;
      local_details_.AvailablePrivateSlots = data->maxPrivateSlots - used_private;
      local_details_.AvailablePublicSlots = data->maxPublicSlots - used_public;
      changed = true;
    }
  }
  if (!changed) return result;
  SES_LOG("[NET] session {:016X} modified: flags {:08X}, {} public / {} private", session_id_, Flags(),
          uint32_t(local_details_.MaxPublicSlots), uint32_t(local_details_.MaxPrivateSlots));
  if (IsHost() && IsXboxLiveSession()) {
    const uint64_t session_id = session_id_;
    const uint32_t f = Flags(), pub = local_details_.MaxPublicSlots, priv = local_details_.MaxPrivateSlots;
    Dispatch([session_id, f, pub, priv] { SessionModify(session_id, f, pub, priv); });
  }
  return result;
}

X_HRESULT XSession::GetSessionDetails(XGI_SESSION_DETAILS* data) {
  if (!IsCreated()) return X_E_INVALIDARG;
  if (!data->session_details_ptr || !data->details_buffer_size) return X_E_INVALIDARG;
  auto* details = Guest<X_XSESSION_LOCAL_DETAILS>(data->session_details_ptr);
  const uint32_t buffer_size = *Guest<rex::be<uint32_t>>(data->details_buffer_size);
  if (buffer_size < sizeof(X_XSESSION_LOCAL_DETAILS)) return X_E_INVALIDARG;
  if (local_details_.eState == uint32_t(XSessionState::LOBBY)) UpdateGameMode();

  *details = local_details_;
  if (!(Flags() & MATCHMAKING) || IsDeleted() || IsJoinInProgressBlocked()) {
    details->AvailablePublicSlots = 0;
    details->AvailablePrivateSlots = 0;
  }
  const uint32_t capacity = (buffer_size - sizeof(X_XSESSION_LOCAL_DETAILS)) / sizeof(X_XSESSION_MEMBER);
  auto* members = reinterpret_cast<X_XSESSION_MEMBER*>(details + 1);
  details->SessionMembers_ptr = Mem()->HostToGuestVirtual(members);
  uint32_t returned = 0;
  for (const auto* table : {&local_members_, &remote_members_}) {
    for (const auto& [xuid, member] : *table) {
      if (returned >= capacity) break;
      members[returned++] = member;
    }
  }
  details->ActualMemberCount = MembersCount();
  details->ReturnedMemberCount = returned;
  return X_E_SUCCESS;
}

X_HRESULT XSession::MigrateHost(XGI_SESSION_MIGRATE* data) {
  if (IsDeleted()) return X_ONLINE_E_SESSION_WRONG_STATE;
  auto* info = Guest<X_XSESSION_INFO>(data->session_info_ptr);
  // fork XLiveAPI::XSessionMigration: xuid 0 when the new host is remote
  const uint64_t xuid = data->user_index == kUserIndexNone ? 0 : SignedInXuid(data->user_index);
  SessionJson result;
  if (!SessionMigrate(session_id_, xuid, &result) || !result.id) return X_E_FAIL;
  if (data->user_index != kUserIndexNone) state_ |= kStateHost;
  std::memset(info, 0, sizeof(X_XSESSION_INFO));
  Uint64ToXnkid(result.id, &info->sessionID);
  IpGetConsoleXnAddr(&info->hostAddress);
  GenerateIdentityExchangeKey(&info->keyExchangeKey);
  session_id_ = result.id;
  state_ |= kStateMigrated;
  local_details_.UserIndexHost = data->user_index;
  local_details_.sessionInfo = *info;
  local_details_.xnkidArbitration = local_details_.sessionInfo.sessionID;
  SES_LOG("[NET] session migrated to {:016X} (host user {})", session_id_, uint32_t(data->user_index));
  return X_E_SUCCESS;
}

X_HRESULT XSession::RegisterArbitration(XGI_SESSION_ARBITRATION* data) {
  if (local_details_.eState != uint32_t(XSessionState::LOBBY) &&
      local_details_.eState != uint32_t(XSessionState::REGISTRATION)) {
    return X_ONLINE_E_SESSION_WRONG_STATE;
  }
  auto* results = Guest<X_XSESSION_REGISTRATION_RESULTS>(data->results_ptr);
  const auto machines = SessionArbitration(session_id_);
  const uint32_t count = static_cast<uint32_t>(machines.size());
  const uint32_t registrants_ptr =
      count ? Mem()->SystemHeapAlloc(static_cast<uint32_t>(sizeof(X_XSESSION_REGISTRANT) * count)) : 0;
  results->registrants_count = count;
  results->registrants_ptr = registrants_ptr;
  auto* registrants = registrants_ptr ? Guest<X_XSESSION_REGISTRANT>(registrants_ptr) : nullptr;
  for (uint32_t i = 0; i < count && registrants; ++i) {
    const auto& m = machines[i];
    registrants[i].trustworthiness = 1;
    registrants[i].machine_id = m.machine_id;
    registrants[i].num_users = static_cast<uint32_t>(m.xuids.size());
    const uint32_t users_ptr =
        m.xuids.empty() ? 0 : Mem()->SystemHeapAlloc(static_cast<uint32_t>(sizeof(uint64_t) * m.xuids.size()));
    auto* users = users_ptr ? Guest<rex::be<uint64_t>>(users_ptr) : nullptr;
    // lp3-nx: big-endian (the fork stores host-order 64-bit values here).
    for (size_t j = 0; users && j < m.xuids.size(); ++j) users[j] = m.xuids[j];
    registrants[i].users_ptr = users_ptr;
  }
  Uint64ToXnkid(session_id_, &local_details_.xnkidArbitration);
  local_details_.eState = uint32_t(XSessionState::REGISTRATION);
  SES_LOG("[NET] session {:016X}: arbitration with {} machine(s)", session_id_, count);
  return X_E_SUCCESS;
}

X_HRESULT XSession::ModifySkill(XGI_SESSION_MODIFYSKILL* data) {
  (void)data;
  if (!(Flags() & MATCHMAKING)) return X_ONLINE_E_SESSION_INVALID_FLAGS;
  if (local_details_.eState == uint32_t(XSessionState::LOBBY)) UpdateGameMode();
  return X_E_SUCCESS;  // no leaderboards here
}

X_HRESULT XSession::StartSession() {
  const uint32_t state = local_details_.eState;
  if (state != uint32_t(XSessionState::LOBBY) && state != uint32_t(XSessionState::REGISTRATION)) {
    return X_ONLINE_E_SESSION_WRONG_STATE;
  }
  if (Flags() & STATS) UpdateGameMode();
  if ((Flags() & ARBITRATION) && state != uint32_t(XSessionState::REGISTRATION)) {
    return X_ONLINE_E_SESSION_NOT_REGISTERED;
  }
  if (!SignedInXuid(0) && !owner_xuid_) return X_ONLINE_E_SESSION_NOT_LOGGED_ON;
  local_details_.eState = uint32_t(XSessionState::INGAME);
  SES_LOG("[NET] session {:016X} started", session_id_);
  return X_E_SUCCESS;
}

X_HRESULT XSession::EndSession() {
  if (local_details_.eState != uint32_t(XSessionState::INGAME)) return X_ONLINE_E_SESSION_WRONG_STATE;
  // Stats are not sent anywhere (no leaderboards).
  local_details_.eState = uint32_t(XSessionState::LOBBY);
  SES_LOG("[NET] session {:016X} ended", session_id_);
  return X_E_SUCCESS;
}

// --- Searches -------------------------------------------------------------------------------------------------------

void XSession::FillSearchResult(const SessionJson& session, X_XSESSION_SEARCHRESULT* result) {
  result->filled_private_slots = session.filled_private;
  result->filled_public_slots = session.filled_public;
  result->open_private_slots = session.open_private;
  result->open_public_slots = session.open_public;
  Uint64ToXnkid(session.id, &result->info.sessionID);
  XnAddrFromSession(session, &result->info.hostAddress);
  GenerateIdentityExchangeKey(&result->info.keyExchangeKey);
}

// Results start right after the 8-byte header (fork: search_results + 1). lp3-nx: never past results_size.
void XSession::GetSessionByIDs(const X_XNKID* ids, uint32_t count, uint32_t results_ptr, uint32_t results_size) {
  auto* header = Guest<X_XSESSION_SEARCHRESULT_HEADER>(results_ptr);
  std::memset(header, 0, results_size);
  auto* results = reinterpret_cast<X_XSESSION_SEARCHRESULT*>(header + 1);
  const uint32_t capacity =
      results_size > sizeof(*header) ? (results_size - sizeof(*header)) / sizeof(X_XSESSION_SEARCHRESULT) : 0;
  uint32_t n = 0;
  for (uint32_t i = 0; i < count && n < capacity; ++i) {
    const SessionJson session = XSessionGet(XnkidToUint64(&ids[i]));
    if (session.host_address.empty()) continue;
    FillSearchResult(session, &results[n++]);
  }
  header->search_results_count = n;
  header->search_results_ptr = Mem()->HostToGuestVirtual(results);
}

X_HRESULT XSession::GetSessions(XGI_SESSION_SEARCH* search, uint32_t num_users) {
  const uint64_t searcher = SignedInXuid(search->user_index);
  if (!searcher) return X_ONLINE_E_SESSION_NOT_LOGGED_ON;
  EnsureInit();
  const auto filters = SearchFilters(search->num_props, search->props_ptr, search->num_ctx, search->ctx_ptr);
  const auto sessions = SessionSearch(search->proc_index, search->num_results, num_users, searcher, filters);

  const uint32_t results_size = search->results_buffer_size;
  auto* header = Guest<X_XSESSION_SEARCHRESULT_HEADER>(search->search_results_ptr);
  std::memset(header, 0, results_size);
  auto* results = reinterpret_cast<X_XSESSION_SEARCHRESULT*>(header + 1);
  const uint32_t capacity =
      results_size > sizeof(*header) ? (results_size - sizeof(*header)) / sizeof(X_XSESSION_SEARCHRESULT) : 0;
  const uint32_t wanted = std::min<uint32_t>(search->num_results, static_cast<uint32_t>(sessions.size()));

  // lp3-nx: one pass per session (the fork fills the slots by search index and the properties by result index,
  // which part ways when a session has no host address).
  uint32_t n = 0;
  for (uint32_t i = 0; i < wanted && n < capacity; ++i) {
    const SessionJson session = XSessionGet(sessions[i].id);
    if (session.host_address.empty()) continue;
    X_XSESSION_SEARCHRESULT& result = results[n++];
    FillSearchResult(session, &result);

    std::vector<Property> contexts, properties;
    for (const auto& p : SessionPropertiesGet(session.id, search->proc_index)) {
      (p.IsContext() ? contexts : properties).push_back(p);
    }
    result.contexts_count = static_cast<uint32_t>(contexts.size());
    const uint32_t ctx_ptr =
        contexts.empty() ? 0 : Mem()->SystemHeapAlloc(static_cast<uint32_t>(sizeof(X_XUSER_CONTEXT) * contexts.size()));
    auto* ctx = ctx_ptr ? Guest<X_XUSER_CONTEXT>(ctx_ptr) : nullptr;
    for (size_t k = 0; ctx && k < contexts.size(); ++k) {
      ctx[k].context_id = contexts[k].id();
      ctx[k].value = contexts[k].ContextValue();
    }
    result.contexts_ptr = ctx_ptr;

    result.properties_count = static_cast<uint32_t>(properties.size());
    const uint32_t props_ptr = properties.empty() ? 0
                                                  : Mem()->SystemHeapAlloc(static_cast<uint32_t>(
                                                        sizeof(X_XUSER_PROPERTY) * properties.size()));
    auto* props = props_ptr ? Guest<X_XUSER_PROPERTY>(props_ptr) : nullptr;
    for (size_t k = 0; props && k < properties.size(); ++k) {
      std::memset(&props[k], 0, sizeof(X_XUSER_PROPERTY));
      if (properties[k].Extended() && properties[k].ExtendedSize()) {
        const uint32_t buf = Mem()->SystemHeapAlloc(properties[k].ExtendedSize());
        props[k].data[4] = uint8_t(buf >> 24);
        props[k].data[5] = uint8_t(buf >> 16);
        props[k].data[6] = uint8_t(buf >> 8);
        props[k].data[7] = uint8_t(buf);
      }
      properties[k].WriteToGuest(&props[k]);
    }
    result.properties_ptr = props_ptr;
  }
  header->search_results_count = n;
  header->search_results_ptr = Mem()->HostToGuestVirtual(results);
  SES_LOG("[NET] search {} (user {}): {} result(s)", uint32_t(search->proc_index), uint32_t(search->user_index), n);
  return X_E_SUCCESS;
}

X_HRESULT XSession::GetWeightedSessions(XGI_SESSION_SEARCH_WEIGHTED* weighted, uint32_t num_users) {
  XGI_SESSION_SEARCH search{};
  search.proc_index = weighted->proc_index;
  search.user_index = weighted->user_index;
  search.num_results = weighted->num_results;
  search.num_props = weighted->num_props;
  search.num_ctx = weighted->num_ctx;
  search.props_ptr = weighted->non_weighted_search_properties_ptr;
  search.ctx_ptr = weighted->non_weighted_search_contexts_ptr;
  search.results_buffer_size = weighted->results_buffer_size;
  search.search_results_ptr = weighted->search_results_ptr;
  return GetSessions(&search, num_users);
}

X_HRESULT XSession::GetSessionByID(XGI_SESSION_SEARCH_BYID* search) {
  if (search->user_index >= kUserMaxCount) return X_E_INVALIDARG;
  EnsureInit();
  GetSessionByIDs(&search->session_id, 1, search->search_results_ptr, search->results_buffer_size);
  return X_E_SUCCESS;
}

X_HRESULT XSession::GetSessionByIDs(XGI_SESSION_SEARCH_BYIDS* search) {
  if (search->user_index >= kUserMaxCount) return X_E_INVALIDARG;
  if (search->num_session_ids == 0 || search->num_session_ids > 0x64) return X_E_INVALIDARG;
  EnsureInit();
  GetSessionByIDs(Guest<X_XNKID>(search->session_ids_ptr), search->num_session_ids, search->search_results_ptr,
                  search->results_buffer_size);
  return X_E_SUCCESS;
}

// --- XGI messages (fork xgi_app.cc) --------------------------------------------------------------------------------

bool DispatchXgiMessage(uint32_t message, uint32_t buffer_ptr, uint32_t buffer_length, X_HRESULT* result) {
  (void)buffer_length;
  EnsureInit();
  uint8_t* buffer = buffer_ptr ? Guest<uint8_t>(buffer_ptr) : nullptr;
  if (!buffer) return false;

  switch (message) {
    case 0x000B0006: {  // XUserSetContext: recorded, xgi_app answers as before
      const auto* data = reinterpret_cast<const XGI_XUSER_SET_CONTEXT*>(buffer);
      const uint32_t id = data->context.context_id;
      const uint8_t type = static_cast<uint8_t>(id >> 28);
      if (type == kTypeContext) {
        StoreContext(id, data->context.value);
      } else if (type == kTypeInt32) {
        const uint32_t v = data->context.value;
        const uint8_t be[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        StoreProperty(Property(id, 4, be));
      } else {
        return false;
      }
      PostPropertiesAsync(g_hosted_live_session.load());
      return false;
    }
    case 0x000B0007: {  // XUserSetProperty: recorded, xgi_app answers as before
      const auto* data = reinterpret_cast<const XGI_XUSER_SET_PROPERTY*>(buffer);
      if (!data->data_address) return false;
      const uint32_t id = data->property_id;
      const uint32_t size = ValidDataSize(id, data->data_size);
      StoreProperty(Property(id, size, Guest<uint8_t>(data->data_address)));
      PostPropertiesAsync(g_hosted_live_session.load());
      return false;
    }
    case 0x000B0010: {  // XSessionCreate
      auto* data = reinterpret_cast<XGI_SESSION_CREATE*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      if (!session) {
        *result = X_E_INVALIDARG;
        return true;
      }
      *result = session->CreateSession(data->user_index, static_cast<uint8_t>(uint32_t(data->num_slots_public)),
                                       static_cast<uint8_t>(uint32_t(data->num_slots_private)), data->flags,
                                       data->session_info_ptr, data->nonce_ptr);
      if (!session->IsCreated()) session->ReleaseHandle();
      ClearXnAddrCache();
      return true;
    }
    case 0x000B0011: {  // XSessionDelete
      auto* data = reinterpret_cast<XGI_SESSION_STATE*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      if (!session) {
        *result = X_E_INVALIDARG;
        return true;
      }
      *result = session->DeleteSession();
      if (*result == X_E_SUCCESS) session->ReleaseHandle();
      return true;
    }
    case 0x000B0012:    // XSessionJoin
    case 0x000B0013: {  // XSessionLeave
      auto* data = reinterpret_cast<XGI_SESSION_MANAGE*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      if (!session) {
        *result = X_E_INVALIDARG;
        return true;
      }
      *result = message == 0x000B0012 ? session->JoinSession(data) : session->LeaveSession(data);
      ClearXnAddrCache();
      return true;
    }
    case 0x000B0014:    // XSessionStart
    case 0x000B0015: {  // XSessionEnd
      auto* data = reinterpret_cast<XGI_SESSION_STATE*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      if (!session) {
        *result = X_E_INVALIDARG;
        return true;
      }
      *result = message == 0x000B0014 ? session->StartSession() : session->EndSession();
      return true;
    }
    case 0x000B0016:  // XSessionSearch
      *result = XSession::GetSessions(reinterpret_cast<XGI_SESSION_SEARCH*>(buffer), SignedInCount());
      return true;
    case 0x000B001C: {  // XSessionSearchEx
      auto* data = reinterpret_cast<XGI_SESSION_SEARCH_EX*>(buffer);
      *result = XSession::GetSessions(&data->session_search, data->num_users);
      return true;
    }
    case 0x000B0065:  // XSessionSearchWeighted
      *result = XSession::GetWeightedSessions(reinterpret_cast<XGI_SESSION_SEARCH_WEIGHTED*>(buffer), SignedInCount());
      return true;
    case 0x000B001B:  // XSessionSearchByID
      *result = XSession::GetSessionByID(reinterpret_cast<XGI_SESSION_SEARCH_BYID*>(buffer));
      return true;
    case 0x000B0060:  // XSessionSearchByIDs
      *result = XSession::GetSessionByIDs(reinterpret_cast<XGI_SESSION_SEARCH_BYIDS*>(buffer));
      return true;
    case 0x000B0018: {  // XSessionModify
      auto* data = reinterpret_cast<XGI_SESSION_MODIFY*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      *result = session ? session->ModifySession(data) : X_E_INVALIDARG;
      return true;
    }
    case 0x000B001D: {  // XSessionGetDetails
      auto* data = reinterpret_cast<XGI_SESSION_DETAILS*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      *result = session ? session->GetSessionDetails(data) : X_E_INVALIDARG;
      return true;
    }
    case 0x000B001E: {  // XSessionMigrateHost
      auto* data = reinterpret_cast<XGI_SESSION_MIGRATE*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      if (!session) {
        *result = X_E_INVALIDARG;
      } else if (!data->session_info_ptr) {
        *result = X_E_FAIL;
      } else {
        *result = session->MigrateHost(data);
      }
      return true;
    }
    case 0x000B001A: {  // XSessionArbitrationRegister
      auto* data = reinterpret_cast<XGI_SESSION_ARBITRATION*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      *result = session ? session->RegisterArbitration(data) : X_E_INVALIDARG;
      return true;
    }
    case 0x000B001F: {  // XSessionModifySkill
      auto* data = reinterpret_cast<XGI_SESSION_MODIFYSKILL*>(buffer);
      auto session = LookupSession(data->obj_ptr);
      *result = session ? session->ModifySkill(data) : X_E_INVALIDARG;
      return true;
    }
    case 0x000B0019:  // XSessionInvite
    case 0x000B0025:  // XSessionWriteStats: no leaderboards
    case 0x000B0026:  // XSessionFlushStats
      *result = X_E_SUCCESS;
      return true;
    default:
      return false;
  }
}

// --- XamSession handles (fork xam_user.cc) --------------------------------------------------------------------------

uint32_t SessionCreateHandle(uint32_t* handle_out) {
  EnsureInit();
  auto session = object_ref<XSession>(new XSession(REX_KERNEL_STATE()));
  const X_STATUS status = session->Initialize();
  if (status != X_STATUS_SUCCESS) return status;
  *handle_out = session->handle();
  return X_ERROR_SUCCESS;
}

uint32_t SessionRefObjByHandle(uint32_t handle, uint32_t* obj_out) {
  auto session = REX_KERNEL_OBJECTS()->LookupObject<XSession>(handle);
  if (!session) return X_ERROR_INVALID_HANDLE;
  session->RetainHandle();
  *obj_out = session->guest_object();
  return X_ERROR_SUCCESS;
}

}  // namespace rex::kernel::xam::netplay
