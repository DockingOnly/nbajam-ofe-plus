// Xbox LIVE emulation for online play (POST_LAUNCH_ROADMAP.md, section 7).
//
// Ported from 3on3NHL-recomp's nhl3on3_net.cpp, itself from startupandhold's
// 3on3ArcadeRecomp (MIT). NBA Jam's match code is the same EA DirtySDK as NHL's (ConnApi,
// NetGameDist), so the XNet, socket and tunnel layers carry over; the lobby is Blaze, not
// NHL's text lobby, so its notes are replaced by a Blaze stream trace.
//
// The SDK's XNet layer is a stub (no link, loopback address, empty service lookups), so
// the game never gets past its network checks. With --online the overrides below present
// a signed-in LIVE profile and a working XNet stack:
//   - XNADDRs carry the machine's real IPv4 address (or the tunnel's virtual one), so
//     peers can resolve each other with XNetXnAddrToInAddr.
//   - DNS and LSP (XNetServerToInAddr) lookups resolve to --online_server, where our
//     Blaze server is expected.
// Every lookup and outgoing connection is logged with the "[net]" prefix, and the first
// bytes of each stream with "[blaze]".

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include <random>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <rex/cvar.h>
#include <rex/hash.h>
#include <rex/kernel/xboxkrnl/threading.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/thread_state.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xenumerator.h>
#include <rex/system/xsocket.h>
#include <rex/system/xmemory.h>

#include "nbajam_lockstep.h"
#include "nbajam_mods.h"
#include "nbajam_source_id.h"
#include "nbajam_runtime_export.h"

REXCVAR_DEFINE_BOOL(online, false, "nbajam/Online",
                    "Emulate a signed-in Xbox LIVE profile and network stack for online play")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// Becomes the public server's address once it is up (the goal: public online play).
REXCVAR_DEFINE_STRING(online_server, "127.0.0.1", "nbajam/Online",
                      "Host or IPv4 address of the online server; all game DNS/LSP lookups "
                      "resolve here")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(online_ip, "", "nbajam/Online",
                      "IPv4 address advertised to other players (empty = detect the LAN "
                      "address; set to a VPN address to play over it)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(online_identity, "", "nbajam/Online",
                      "File keeping this install's online identity, a random XUID and the "
                      "secret that proves it (empty = online_identity.toml in the saves "
                      "folder); two copies on one PC need different ones")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(player_name, "", "nbajam/Game",
                      "Your name: player 1's in the game and your gamertag online. Letters, "
                      "digits and single spaces, starting with a letter, up to 15 characters "
                      "(empty = the profile's, \"User\")")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(online_gamertag, "", "nbajam/Online",
                      "Gamertag shown online instead of player_name, for a second copy on "
                      "one PC: each local instance needs its own (empty = player_name)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_INT32(online_local_users, 1, "nbajam/Online",
                     "Local players signed in to LIVE (1-4), one per controller; extra "
                     "players get their own XUID and a guest-style gamertag such as 'Name(1)'")
    .range(1, 4)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_BOOL(online_tunnel, true, "nbajam/Online",
                    "Send game traffic between players through the online server, so no "
                    "ports need forwarding (falls back to direct play if it does not "
                    "answer); off = connect to players directly")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_INT32(online_service_port, 42127, "nbajam/Online",
                     "Port reported for the game's Xbox LIVE service (XOnlineGetServiceInfo)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace {

using nbajam::GuestFunc;
using nbajam::ResolveRuntimeExport;

constexpr uint32_t kSigninStateSignedInToLive = 2;
constexpr uint32_t kEthernetLinkActive100Full = 0x01 | 0x02 | 0x08;
// XNET_GET_XNADDR_DHCP | _GATEWAY | _DNS | _ONLINE
constexpr uint32_t kXnAddrStatusOnline = 0x08 | 0x20 | 0x40 | 0x80;
constexpr uint32_t kConnectStatusConnected = 2;
// XNET_XNQOSINFO_COMPLETE | _TARGET_CONTACTED
constexpr uint8_t kQosInfoContacted = 0x01 | 0x02;
constexpr uint16_t kVdpPort = 1000;

uint32_t LoadBE32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
void StoreBE16(uint8_t* p, uint16_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}
void StoreBE32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}
void StoreBE64(uint8_t* p, uint64_t v) {
  StoreBE32(p, uint32_t(v >> 32));
  StoreBE32(p + 4, uint32_t(v));
}
uint64_t LoadBE64(const uint8_t* p) {
  return (uint64_t(LoadBE32(p)) << 32) | LoadBE32(p + 4);
}

std::string FormatIp(uint32_t ip) {
  return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." +
         std::to_string((ip >> 8) & 0xFF) + "." + std::to_string(ip & 0xFF);
}

// Guest XNet structures (big-endian, IN_ADDRs stored in network order).
struct XnAddr {
  uint8_t ina[4];
  uint8_t ina_online[4];
  uint8_t port_online[2];
  uint8_t enet[6];
  uint8_t online[20];
};
static_assert(sizeof(XnAddr) == 36);

struct XnDns {
  uint8_t status[4];
  uint8_t count[4];
  uint8_t addrs[8][4];
};

struct XnQosInfo {
  uint8_t flags;
  uint8_t reserved;
  uint8_t probes_xmit[2];
  uint8_t probes_recv[2];
  uint8_t data_size[2];
  uint8_t data_ptr[4];
  uint8_t rtt_min[2];
  uint8_t rtt_med[2];
  uint8_t up_bps[4];
  uint8_t down_bps[4];
};
static_assert(sizeof(XnQosInfo) == 24);

struct XnQos {
  uint8_t count[4];
  uint8_t count_pending[4];
  XnQosInfo info[1];
};

//----------------------------------------------------------------------------
// Online identity. Each install makes a random XUID and a secret once and keeps them in
// online_identity.toml. The XUID is public (other players' games see it); the secret goes
// only to the server, in the tunnel registration, and proves the XUID belongs to this
// install. The server accepts a Blaze login only for an XUID proven from the same address.
// Local player k's XUID is the identity's with k in bits 32-33, which are 0 in the
// identity's own; the top 16 bits are 0x0009, an online XUID's.
//----------------------------------------------------------------------------

constexpr uint64_t kXuidOnline = 0x0009000000000000ull;
constexpr uint64_t kXuidUserMask = 0x0000000300000000ull;
constexpr size_t kSecretSize = 32;

struct Identity {
  uint64_t xuid = 0;
  std::array<uint8_t, kSecretSize> secret{};
};

std::filesystem::path g_online_data_folder;

bool ValidIdentityXuid(uint64_t xuid) {
  return (xuid >> 48) == (kXuidOnline >> 48) && (xuid & kXuidUserMask) == 0 &&
         uint32_t(xuid) != 0;
}

std::string ToHex(const uint8_t* data, size_t size) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (size_t i = 0; i < size; ++i) {
    out += kDigits[data[i] >> 4];
    out += kDigits[data[i] & 15];
  }
  return out;
}

bool FromHex(std::string_view text, uint8_t* out, size_t size) {
  if (text.size() != size * 2) {
    return false;
  }
  const auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < size; ++i) {
    const int high = digit(text[2 * i]), low = digit(text[2 * i + 1]);
    if (high < 0 || low < 0) {
      return false;
    }
    out[i] = uint8_t(high << 4 | low);
  }
  return true;
}

// The quoted value of `key = "..."` in the identity file, or empty.
std::string IdentityValue(const std::string& text, std::string_view key) {
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) {
      end = text.size();
    }
    std::string_view line(text.data() + at, end - at);
    at = end + 1;
    const size_t first = line.find_first_not_of(" \t");
    if (first == std::string_view::npos || line.substr(first, key.size()) != key) {
      continue;
    }
    line.remove_prefix(first + key.size());
    const size_t open = line.find('"'), close = line.rfind('"');
    if (line.find_first_not_of(" \t") != line.find('=') || open == std::string_view::npos ||
        close <= open) {
      continue;
    }
    return std::string(line.substr(open + 1, close - open - 1));
  }
  return {};
}

std::optional<Identity> ReadIdentity(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  Identity identity;
  uint8_t xuid[8];
  if (!FromHex(IdentityValue(text, "xuid"), xuid, sizeof(xuid)) ||
      !FromHex(IdentityValue(text, "secret"), identity.secret.data(), kSecretSize)) {
    return std::nullopt;
  }
  identity.xuid = LoadBE64(xuid);
  if (!ValidIdentityXuid(identity.xuid)) {
    return std::nullopt;
  }
  return identity;
}

// A new identity from the OS's random source (std::random_device: RtlGenRandom on Windows,
// /dev/urandom elsewhere).
Identity NewIdentity() {
  std::random_device random;
  Identity identity;
  for (size_t i = 0; i < kSecretSize; i += 4) {
    const uint32_t r = random();
    std::memcpy(identity.secret.data() + i, &r, 4);
  }
  do {
    const uint64_t r = (uint64_t(random()) << 32) | random();
    identity.xuid = kXuidOnline | (r & 0x0000FFFFFFFFFFFFull & ~kXuidUserMask);
  } while (!ValidIdentityXuid(identity.xuid));
  return identity;
}

bool WriteIdentity(const std::filesystem::path& path, const Identity& identity) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  uint8_t xuid[8];
  StoreBE64(xuid, identity.xuid);
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << "# NBA Jam OFE+ online identity, made on this PC the first time it went online.\n"
           "# The secret proves to the online server that this XUID, and the gamertag and\n"
           "# stats that go with it, are yours: never share it. Copy this file to another\n"
           "# PC to play as the same player there; delete it and you start over.\n"
        << "xuid = \"" << ToHex(xuid, sizeof(xuid)) << "\"\n"
        << "secret = \"" << ToHex(identity.secret.data(), kSecretSize) << "\"\n";
    if (!out.flush()) {
      return false;
    }
  }
  std::filesystem::rename(temp, path, ec);
  return !ec;
}

// online_identity: empty = online_identity.toml in the saves folder; a relative path is
// taken from that folder.
std::filesystem::path IdentityPath() {
  const std::string setting = REXCVAR_GET(online_identity);
  const std::filesystem::path name = setting.empty() ? "online_identity.toml" : setting;
  return name.is_absolute() ? name : g_online_data_folder / name;
}

// This install's identity, made the first time. A file that can't be read is kept aside as
// <name>.bad and replaced; if the new one can't be written it lasts this run only.
Identity LoadIdentity() {
  const auto path = IdentityPath();
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) {
    if (auto identity = ReadIdentity(path)) {
      REXLOG_INFO("[net] online identity {:016X} from {}", identity->xuid, path.string());
      return *identity;
    }
    auto bad = path;
    bad += ".bad";
    std::filesystem::rename(path, bad, ec);
    REXLOG_ERROR("[net] {} is not a valid online identity; kept as {} and making a new one",
                 path.string(), bad.string());
  }
  const Identity identity = NewIdentity();
  if (WriteIdentity(path, identity)) {
    REXLOG_INFO("[net] new online identity {:016X} saved to {}", identity.xuid, path.string());
  } else {
    REXLOG_ERROR("[net] could not save the online identity to {}; it lasts this run only, so "
                 "the server will not know this player next time",
                 path.string());
  }
  return identity;
}

struct NetState {
  uint32_t local_ip = 0x7F000001;
  uint32_t server_ip = 0x7F000001;
  Identity identity;
  uint64_t xuid = 0;  // identity.xuid
};

uint32_t ResolveIpv4(const std::string& host) {
  addrinfo hints{};
  hints.ai_family = AF_INET;
  addrinfo* result = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) {
    return 0;
  }
  uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr.s_addr);
  freeaddrinfo(result);
  return ip;
}

// The source address the OS would use to reach the internet; no packet is sent.
uint32_t DetectLocalIp() {
  auto sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in remote{};
  remote.sin_family = AF_INET;
  remote.sin_port = htons(53);
  inet_pton(AF_INET, "8.8.8.8", &remote.sin_addr);
  uint32_t ip = 0;
  if (connect(sock, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0) {
    sockaddr_in local{};
    socklen_t len = sizeof(local);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
      ip = ntohl(local.sin_addr.s_addr);
    }
  }
#if defined(_WIN32)
  closesocket(sock);
#else
  close(sock);
#endif
  return ip;
}

bool Online() {
  return REXCVAR_GET(online);
}

//----------------------------------------------------------------------------
// Tunnel through the dedicated server (server/tunnel.py). The server assigns
// this instance a virtual address (10.66.x.y) that it advertises instead of
// its own; datagrams to another virtual address are wrapped and sent to the
// server, which forwards them to that player. Every player only talks to the
// server, so nobody needs open ports.
//
// Packets (little-endian), header: u32 magic, u8 kind, 3 reserved bytes
//   kHello     u32 nonce, u32 wanted address, u32 game id, u32 version (3), u32 token
//              (0), u64 XUID, 32-byte secret: the identity (online_identity.toml)
//                                kWelcome  u32 nonce, u32 address, u32 token, u32 version
//                                kDenied   u32 nonce, u32 reason: the server holds another
//                                          secret for this XUID
//   kKeepalive u32 address, u32 game id, u32 version, u32 token, u32 seq (0, no
//              reply), u32 rtt (0), u64 XUID, secret: after a server restart it
//              registers this copy again, identity and all
//              game id: the compat id (NHL's roster pack field, 0 there for the
//              stock game); quick match only pairs games with the same one
//              token: the server's secret for the address, so only this copy can
//              take it back after a NAT mapping change
// The identity here only keeps an impostor off the tunnel; the sign-in is proven on the
// Blaze connection itself (see SendIdentityFrame).
//   kData      out: u32 dest ip, u16 dest port, u16 source port, payload
//              in:  u32 source ip, u16 source port, u16 dest port, payload
//   kRelay     one lockstep relay packet (NHL's team play; not used yet)
//   kHash      out: u32 address, u32 match, u32 frame, u64 hash: a desync hash
//   kDesync    in:  u32 match, u32 frame: another player's hash for that frame
//              differed (see nbajam_lockstep.h)
//----------------------------------------------------------------------------

#ifdef _WIN32
using TunnelSocket = SOCKET;
constexpr TunnelSocket kNoTunnelSocket = INVALID_SOCKET;
#else
using TunnelSocket = int;
constexpr TunnelSocket kNoTunnelSocket = -1;
#endif

constexpr uint16_t kTunnelPort = 3670;
constexpr uint32_t kTunnelMagic = 0x3154484E;  // "NHT1"
constexpr uint8_t kTunnelHello = 1, kTunnelWelcome = 2, kTunnelKeepalive = 3, kTunnelData = 4,
                  kTunnelRelay = 5, kTunnelHash = 7, kTunnelDesync = 8, kTunnelDenied = 9;
constexpr uint32_t kTunnelVersion = 3;  // v3: the identity in hellos and keepalives
constexpr uint32_t kTunnelNet = 0x0A420000, kTunnelMask = 0xFFFF0000;
constexpr size_t kTunnelHeader = 8;
constexpr size_t kTunnelQueueLimit = 256;
constexpr auto kTunnelKeepaliveInterval = std::chrono::seconds(5);

struct TunnelDatagram {
  uint32_t ip = 0;
  uint16_t port = 0;
  std::vector<uint8_t> data;
};

struct Tunnel {
  TunnelSocket socket = kNoTunnelSocket;
  sockaddr_in server{};
  std::atomic<uint32_t> vip{0};
  std::atomic<uint32_t> token{0};
  Identity identity;
  std::mutex mutex;
  std::unordered_map<uint16_t, std::deque<TunnelDatagram>> inbox;  // by virtual port
  std::deque<std::pair<std::chrono::steady_clock::time_point, std::vector<uint8_t>>> relay_inbox;
  // Datagram sockets bind an ephemeral native port; peers address them by the
  // port the game asked for (by guest socket), so instances sharing one PC
  // can all use the game's fixed ports.
  std::unordered_map<uint32_t, uint16_t> ports;
};

Tunnel g_tunnel;

// Signals overlapped receives waiting on a socket bound to `port`.
void WakeTunnelReceivers(uint16_t port);
bool IsDatagram(uint32_t socket);
bool NativeHandle(uint32_t socket, TunnelSocket& out);

uint16_t NativeLocalPort(TunnelSocket native) {
  sockaddr_in local{};
  socklen_t len = sizeof(local);
  if (::getsockname(native, reinterpret_cast<sockaddr*>(&local), &len) != 0) {
    return 0;
  }
  return ntohs(local.sin_port);
}

void PutLE16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(uint8_t(v));
  out.push_back(uint8_t(v >> 8));
}
void PutLE32(std::vector<uint8_t>& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    out.push_back(uint8_t(v >> (i * 8)));
  }
}
uint16_t GetLE16(const uint8_t* p) {
  return uint16_t(p[0] | (p[1] << 8));
}
uint32_t GetLE32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}

std::vector<uint8_t> TunnelPacket(uint8_t kind, size_t reserve = 0) {
  std::vector<uint8_t> packet;
  packet.reserve(kTunnelHeader + reserve);
  PutLE32(packet, kTunnelMagic);
  packet.push_back(kind);
  packet.insert(packet.end(), 3, 0);
  return packet;
}

// The compat id: XXH3 of the source id (a hash of the sources this build was made from,
// src/source_id.cmake), the SDK runtime it runs on and the running mod's files (path and
// contents, in path order). Quick match only pairs copies with the same one, since any other
// build or mod set would play a different game and desync in lockstep. Not the executable
// itself: two builds of the same sources differ (each holds its own source paths and link
// time), and the launcher builds the game on each PC. Never 0, NHL's id for its stock roster.
uint32_t ComputeCompatId() {
  namespace fs = std::filesystem;
  const auto start = std::chrono::steady_clock::now();
  XXH3_state_t state;
  XXH3_64bits_reset(&state);
  size_t files = 0, bytes = 0;
  std::vector<char> buffer(1 << 20);
  const auto add = [&](const fs::path& path, const std::string& name) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      return;
    }
    XXH3_64bits_update(&state, name.c_str(), name.size() + 1);
    while (in.read(buffer.data(), std::streamsize(buffer.size())) || in.gcount() > 0) {
      XXH3_64bits_update(&state, buffer.data(), size_t(in.gcount()));
      bytes += size_t(in.gcount());
    }
    ++files;
  };
  const std::string source_id = NBAJAM_SOURCE_ID;
  XXH3_64bits_update(&state, source_id.c_str(), source_id.size() + 1);
#if defined(_WIN32)
  for (const wchar_t* module : {L"rexruntime.dll", L"rexruntimerd.dll", L"rexruntimed.dll"}) {
    if (HMODULE handle = GetModuleHandleW(module)) {
      wchar_t path[MAX_PATH];
      if (GetModuleFileNameW(handle, path, MAX_PATH)) {
        add(fs::path(path), "runtime");
      }
    }
  }
#endif
  std::string mod_name = "none";
  // Every running mod, lowest first (a mod can go on another). The files count, not the
  // folders' names: the same mod under another name still matches.
  size_t layer = 0;
  for (const nbajam::ModInfo& mod : nbajam::ActiveMods()) {
    mod_name = layer++ ? mod_name + "+" + mod.id : mod.id;
    std::vector<std::pair<std::string, fs::path>> list;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(mod.root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (it->is_regular_file(ec)) {
        list.emplace_back(fs::relative(it->path(), mod.root, ec).generic_string(), it->path());
      }
    }
    std::sort(list.begin(), list.end());
    for (const auto& [name, path] : list) {
      add(path, layer == 1 ? "mod/" + name : fmt::format("mod{}/{}", layer, name));
    }
  }
  const uint64_t hash = XXH3_64bits_digest(&state);
  const uint32_t id = std::max<uint32_t>(uint32_t(hash ^ (hash >> 32)), 1);
  REXLOG_INFO("[net] compat id {:08X} (sources {}, mod {}): {} files, {} MB, {} ms", id,
              source_id.substr(0, 12), mod_name, files,
              bytes >> 20,
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - start)
                  .count());
  return id;
}

std::shared_future<uint32_t>& CompatFuture() {
  static std::shared_future<uint32_t> future =
      std::async(std::launch::async, ComputeCompatId).share();
  return future;
}

uint32_t TunnelRosterId() {
  return CompatFuture().get();
}

int TunnelSend(const std::vector<uint8_t>& packet) {
  return ::sendto(g_tunnel.socket, reinterpret_cast<const char*>(packet.data()),
                  int(packet.size()), 0, reinterpret_cast<const sockaddr*>(&g_tunnel.server),
                  sizeof(g_tunnel.server));
}

bool TunnelReadable(int timeout_ms) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(g_tunnel.socket, &set);
  timeval timeout{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  return ::select(int(g_tunnel.socket) + 1, &set, nullptr, nullptr, &timeout) > 0;
}

void TunnelReceiveOne() {
  uint8_t buffer[2048];
  const int n = ::recv(g_tunnel.socket, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
  if (n < int(kTunnelHeader) || GetLE32(buffer) != kTunnelMagic) {
    return;
  }
  const uint8_t kind = buffer[4];
  const uint8_t* body = buffer + kTunnelHeader;
  const size_t size = size_t(n) - kTunnelHeader;
  if (kind == kTunnelData && size >= 8) {
    TunnelDatagram d;
    d.ip = GetLE32(body);
    d.port = GetLE16(body + 4);
    const uint16_t dest_port = GetLE16(body + 6);
    d.data.assign(body + 8, body + size);
    {
      std::lock_guard lock(g_tunnel.mutex);
      auto& queue = g_tunnel.inbox[dest_port];
      if (queue.size() >= kTunnelQueueLimit) {
        queue.pop_front();
      }
      queue.push_back(std::move(d));
    }
    WakeTunnelReceivers(dest_port);
  } else if (kind == kTunnelDesync && size >= 8) {
    nbajam::NoteDesync(GetLE32(body), GetLE32(body + 4));
  } else if (kind == kTunnelDenied) {
    // A keepalive registering again (after a server restart) with an identity the server
    // holds another secret for; the next keepalive tries again, so say it once.
    static std::atomic<bool> said{false};
    if (!said.exchange(true)) {
      REXLOG_ERROR("[net] tunnel: the server refused this PC's online identity");
    }
  } else if (kind == kTunnelRelay) {
    std::lock_guard lock(g_tunnel.mutex);
    if (g_tunnel.relay_inbox.size() >= kTunnelQueueLimit * 2) {
      g_tunnel.relay_inbox.pop_front();
    }
    g_tunnel.relay_inbox.emplace_back(std::chrono::steady_clock::now(),
                                      std::vector<uint8_t>(body, body + size));
  }
}

void PutIdentity(std::vector<uint8_t>& out, const Identity& identity) {
  PutLE32(out, uint32_t(identity.xuid));
  PutLE32(out, uint32_t(identity.xuid >> 32));
  out.insert(out.end(), identity.secret.begin(), identity.secret.end());
}

void TunnelLoop() {
  auto next_keepalive = std::chrono::steady_clock::now();
  for (;;) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= next_keepalive) {
      auto packet = TunnelPacket(kTunnelKeepalive, 24 + 8 + kSecretSize);
      PutLE32(packet, g_tunnel.vip.load());
      PutLE32(packet, TunnelRosterId());
      PutLE32(packet, kTunnelVersion);
      PutLE32(packet, g_tunnel.token.load());
      PutLE32(packet, 0);  // seq: no acknowledgement wanted
      PutLE32(packet, 0);  // rtt
      PutIdentity(packet, g_tunnel.identity);
      TunnelSend(packet);
      next_keepalive = now + kTunnelKeepaliveInterval;
    }
    if (TunnelReadable(250)) {
      TunnelReceiveOne();
    }
  }
}

// Asks the server for a virtual address, with the identity; 0 if it does not answer or
// refuses the identity.
uint32_t TunnelRegister(uint32_t server_ip, const Identity& identity) {
  Tunnel& t = g_tunnel;
  t.identity = identity;
  t.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (t.socket == kNoTunnelSocket) {
    return 0;
  }
  sockaddr_in local{};
  local.sin_family = AF_INET;
  ::bind(t.socket, reinterpret_cast<sockaddr*>(&local), sizeof(local));
#ifdef _WIN32
  constexpr DWORD kSioUdpConnReset = _WSAIOW(IOC_VENDOR, 12);
  BOOL report = FALSE;
  DWORD returned = 0;
  WSAIoctl(t.socket, kSioUdpConnReset, &report, sizeof(report), nullptr, 0, &returned, nullptr,
           nullptr);
#endif
  t.server.sin_family = AF_INET;
  t.server.sin_port = htons(kTunnelPort);
  t.server.sin_addr.s_addr = htonl(server_ip);
  const uint32_t nonce = uint32_t(std::random_device{}());
  bool denied = false;
  for (int attempt = 0; attempt < 10 && !denied; ++attempt) {
    auto hello = TunnelPacket(kTunnelHello, 20 + 8 + kSecretSize);
    PutLE32(hello, nonce);
    PutLE32(hello, 0);
    PutLE32(hello, TunnelRosterId());
    PutLE32(hello, kTunnelVersion);
    PutLE32(hello, 0);  // token: none yet
    PutIdentity(hello, identity);
    TunnelSend(hello);
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < until && TunnelReadable(50)) {
      uint8_t buffer[64];
      const int n = ::recv(t.socket, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
      if (n < int(kTunnelHeader + 8) || GetLE32(buffer) != kTunnelMagic ||
          GetLE32(buffer + kTunnelHeader) != nonce) {
        continue;
      }
      if (buffer[4] == kTunnelDenied) {
        REXLOG_ERROR("[net] tunnel: the server refused online identity {:016X} ({}): it "
                     "holds another secret for that XUID",
                     identity.xuid, IdentityPath().string());
        denied = true;
        break;
      }
      if (buffer[4] == kTunnelWelcome) {
        const uint32_t vip = GetLE32(buffer + kTunnelHeader + 4);
        if (n >= int(kTunnelHeader + 12)) {
          t.token.store(GetLE32(buffer + kTunnelHeader + 8));
        }
        t.vip.store(vip);
        std::thread(TunnelLoop).detach();
        return vip;
      }
    }
  }
#ifdef _WIN32
  closesocket(t.socket);
#else
  close(t.socket);
#endif
  t.socket = kNoTunnelSocket;
  return 0;
}

bool TunnelActive() {
  return g_tunnel.vip.load() != 0;
}

bool IsTunnelAddress(uint32_t ip) {
  return TunnelActive() && (ip & kTunnelMask) == kTunnelNet;
}

int TunnelSendData(uint32_t ip, uint16_t port, uint16_t source_port, const uint8_t* data,
                   uint32_t length) {
  auto packet = TunnelPacket(kTunnelData, 8 + length);
  PutLE32(packet, ip);
  PutLE16(packet, port);
  PutLE16(packet, source_port);
  packet.insert(packet.end(), data, data + length);
  return TunnelSend(packet) < 0 ? -1 : int(length);
}

void SetVirtualPort(uint32_t socket, uint16_t port) {
  std::lock_guard lock(g_tunnel.mutex);
  if (port) {
    g_tunnel.ports[socket] = port;
  } else {
    g_tunnel.ports.erase(socket);
  }
}

// The port a tunneled socket is known by; 0 if it has none.
uint16_t VirtualPort(uint32_t socket) {
  std::lock_guard lock(g_tunnel.mutex);
  auto it = g_tunnel.ports.find(socket);
  return it == g_tunnel.ports.end() ? 0 : it->second;
}

bool TunnelPending(uint16_t port) {
  std::lock_guard lock(g_tunnel.mutex);
  auto it = g_tunnel.inbox.find(port);
  return it != g_tunnel.inbox.end() && !it->second.empty();
}

bool TunnelPop(uint16_t port, TunnelDatagram& out) {
  std::lock_guard lock(g_tunnel.mutex);
  auto it = g_tunnel.inbox.find(port);
  if (it == g_tunnel.inbox.end() || it->second.empty()) {
    return false;
  }
  out = std::move(it->second.front());
  it->second.pop_front();
  return true;
}

const NetState& State() {
  static const NetState state = [] {
#if defined(_WIN32)
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    NetState s;
    // Offline, the address is never used; don't look the server up at all.
    if (!Online()) {
    } else if (uint32_t server = ResolveIpv4(REXCVAR_GET(online_server))) {
      s.server_ip = server;
    } else {
      REXLOG_ERROR("[net] could not resolve online_server '{}'", REXCVAR_GET(online_server));
    }
    // Offline nothing reads the XUID from the server's side; no identity file is made.
    s.identity.xuid = kXuidOnline | 0x7F000001;
    uint32_t ip = 0;
    if (Online()) {
      s.identity = LoadIdentity();
    }
    if (Online() && REXCVAR_GET(online_tunnel)) {
      ip = TunnelRegister(s.server_ip, s.identity);
      if (ip) {
        REXLOG_INFO("[net] tunnel: server {}:{} assigned {}", FormatIp(s.server_ip), kTunnelPort,
                    FormatIp(ip));
      } else {
        REXLOG_WARN("[net] tunnel: no welcome from {}:{}; playing direct (other players must "
                    "be able to reach this address)",
                    FormatIp(s.server_ip), kTunnelPort);
      }
    }
    if (!ip) {
      const std::string ip_setting = REXCVAR_GET(online_ip);
      ip = ip_setting.empty() ? DetectLocalIp() : ResolveIpv4(ip_setting);
    }
    if (ip) {
      s.local_ip = ip;
    }
    s.xuid = s.identity.xuid;
    REXLOG_INFO("[net] online: local {} server {} xuid {:016X}", FormatIp(s.local_ip),
                FormatIp(s.server_ip), s.xuid);
    return s;
  }();
  return state;
}

// The most recent remote address handed out by XNetXnAddrToInAddr.
std::atomic<uint32_t> g_last_peer_ip{0};

// The match ConnApi's game port, and every address that exchanged datagrams on
// it. Clients only link to the host, so a client's set is just the host.
std::atomic<uint32_t> g_game_port{3659};
std::mutex g_game_peers_mutex;
std::vector<uint32_t> g_game_peers;

void NoteGamePeer(uint32_t ip, uint16_t port) {
  if (port != g_game_port.load()) {
    return;
  }
  std::lock_guard lock(g_game_peers_mutex);
  if (std::find(g_game_peers.begin(), g_game_peers.end(), ip) == g_game_peers.end()) {
    g_game_peers.push_back(ip);
    REXLOG_INFO("[net] game link peer {}:{}", FormatIp(ip), port);
  }
}

void FillXnAddr(XnAddr& xna, uint32_t ip) {
  std::memset(&xna, 0, sizeof(xna));
  StoreBE32(xna.ina, ip);
  StoreBE32(xna.ina_online, ip);
  StoreBE16(xna.port_online, kVdpPort);
  // Deterministic per-address MAC; DirtySDK and others seed IDs from abEnet.
  xna.enet[0] = 0x00;
  xna.enet[1] = 0x22;
  StoreBE32(xna.enet + 2, ip);
  StoreBE32(xna.online, ip);
}

uint32_t LocalUsers() {
  return uint32_t(std::clamp(REXCVAR_GET(online_local_users), 1, 4));
}

bool IsOnlineUser(uint32_t user_index) {
  return Online() && user_index < LocalUsers();
}

// Local player k's XUID: the identity's with k in bits 32-33 (see Identity).
uint64_t UserXuid(uint32_t user_index) {
  return State().xuid | (uint64_t(user_index & 3) << 32);
}

// A name as the online server keeps it (clean_gamertag in server/storage.py), so the game
// shows the same one: ASCII letters, digits and single spaces, starting with a letter, at
// most `limit` characters. Other characters are dropped. Empty when nothing is left.
std::string CleanName(std::string_view raw, size_t limit) {
  std::string name;
  bool space = false;
  for (const char c : raw) {
    const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    const bool digit = c >= '0' && c <= '9';
    if (c == ' ') {
      space = true;
    } else if (letter || (digit && !name.empty())) {
      if (space && !name.empty()) {
        name += ' ';
      }
      name += c;
      space = false;
    }
  }
  name.resize(std::min(name.size(), limit));
  while (!name.empty() && name.back() == ' ') {
    name.pop_back();
  }
  return name;
}

// Local player k's name: online_gamertag when online (a second copy on one PC), else
// player_name, else the profile's ("User"). Extra local players are named like Xbox
// guests: "Name(1)", "Name(2)".
std::string UserGamertag(uint32_t user_index) {
  const std::string suffix = user_index ? "(" + std::to_string(user_index) + ")" : "";
  const size_t limit = 15 - suffix.size();
  std::string name = Online() ? CleanName(REXCVAR_GET(online_gamertag), limit) : "";
  if (name.empty()) {
    name = CleanName(REXCVAR_GET(player_name), limit);
  }
  if (name.empty()) {
    name = REX_KERNEL_STATE()->user_profile()->name().substr(0, limit);
  }
  static std::atomic<bool> logged{false};
  if (user_index == 0 && !logged.exchange(true)) {
    REXLOG_INFO("[net] player 1 is named '{}'", name);
  }
  return name + suffix;
}

// Overwrites a NUL-terminated name buffer with the player's name (UserGamertag).
void StoreGamertag(uint32_t user_index, uint8_t* buffer, uint32_t size) {
  if (size == 0) {
    return;
  }
  const std::string gamertag = UserGamertag(user_index);
  const size_t n = std::min<size_t>(gamertag.size(), size - 1);
  std::memset(buffer, 0, size);
  std::memcpy(buffer, gamertag.data(), n);
}

bool IsLoopback(uint32_t ip) {
  return (ip >> 24) == 127;
}

uint32_t XnAddrToIp(const XnAddr& xna) {
  uint32_t online = LoadBE32(xna.ina_online);
  return online ? online : LoadBE32(xna.ina);
}

void SignalEvent(uint32_t handle) {
  if (handle) {
    rex::kernel::xboxkrnl::xeNtSetEvent(handle, nullptr);
  }
}

template <typename T>
T* GuestAlloc(uint8_t* base, uint32_t& guest_address) {
  guest_address = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(T));
  auto* host = reinterpret_cast<T*>(base + guest_address);
  std::memset(host, 0, sizeof(T));
  return host;
}

void LogSockaddr(const char* what, uint32_t socket, const uint8_t* sa) {
  uint16_t port = uint16_t((sa[2] << 8) | sa[3]);
  REXLOG_INFO("[net] {}(socket {:X}) -> {}:{}", what, socket, FormatIp(LoadBE32(sa + 4)), port);
}

}  // namespace

#define NBAJAM_ORIGINAL(name) \
  static const GuestFunc original = ResolveRuntimeExport(#name)

// Logs a call with its arguments and result whenever its result differs from
// the last call with the same first argument, plus every 256th call.
#define NBAJAM_TRACE(name)                                                              \
  static std::array<std::atomic<uint64_t>, 16> trace_last_{};                            \
  static std::atomic<uint32_t> trace_count_{0};                                          \
  const uint32_t trace_args_[4] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32};      \
  struct TraceOnExit {                                                                   \
    PPCContext& ctx;                                                                     \
    const uint32_t* args;                                                                \
    ~TraceOnExit() {                                                                     \
      if (!Online()) {                                                                   \
        return;                                                                          \
      }                                                                                  \
      uint64_t key = (uint64_t(args[0]) << 32) | ctx.r3.u32 | (1ull << 63);              \
      uint32_t n = trace_count_++;                                                       \
      auto& slot = trace_last_[(args[0] ^ (args[0] >> 4)) & 15];                         \
      if (slot.exchange(key) != key || n % 256 == 0) {                                   \
        REXLOG_INFO("[net] " name "({:X}, {:X}, {:X}, {:X}) = {:X}  [call {}]", args[0], \
                    args[1], args[2], args[3], ctx.r3.u32, n + 1);                       \
      }                                                                                  \
    }                                                                                    \
  } trace_on_exit_{ctx, trace_args_}

// Forwards to the SDK implementation, tracing the call.
#define NBAJAM_TRACE_PASSTHROUGH(name)          \
  extern "C" REX_FUNC(__imp__##name) {           \
    NBAJAM_ORIGINAL(__imp__##name);             \
    NBAJAM_TRACE(#name);                        \
    original(ctx, base);                         \
  }

//----------------------------------------------------------------------------
// Profile: signed in to LIVE with an online XUID.
//----------------------------------------------------------------------------

extern "C" REX_FUNC(__imp__XamUserGetSigninState) {
  NBAJAM_TRACE("XamUserGetSigninState");
  NBAJAM_ORIGINAL(__imp__XamUserGetSigninState);
  if (!Online()) {
    return original(ctx, base);
  }
  ctx.r3.u64 = IsOnlineUser(ctx.r3.u32) ? kSigninStateSignedInToLive : 0;
}

extern "C" REX_FUNC(__imp__XamUserGetSigninInfo) {
  NBAJAM_TRACE("XamUserGetSigninInfo");
  NBAJAM_ORIGINAL(__imp__XamUserGetSigninInfo);
  const uint32_t user_index = ctx.r3.u32;
  const uint32_t info = ctx.r5.u32;
  original(ctx, base);
  if (IsOnlineUser(user_index) && info) {
    StoreBE64(base + info, UserXuid(user_index));
    StoreBE32(base + info + 12, kSigninStateSignedInToLive);
    // X_USER_SIGNIN_INFO::szUserName[16]
    StoreGamertag(user_index, base + info + 0x18, 16);
    ctx.r3.u64 = 0;
  } else if (user_index == 0 && info && ctx.r3.u32 == 0) {
    // Offline, player 1 keeps the profile and goes by player_name.
    StoreGamertag(0, base + info + 0x18, 16);
  }
}

// (user_index, char* buffer, buffer_len)
extern "C" REX_FUNC(__imp__XamUserGetName) {
  NBAJAM_TRACE("XamUserGetName");
  NBAJAM_ORIGINAL(__imp__XamUserGetName);
  const uint32_t user_index = ctx.r3.u32, buffer = ctx.r4.u32, length = ctx.r5.u32;
  original(ctx, base);
  const bool named = IsOnlineUser(user_index) || (user_index == 0 && ctx.r3.u32 == 0);
  if (named && buffer && length) {
    StoreGamertag(user_index, base + buffer, std::min<uint32_t>(length, 16));
    ctx.r3.u64 = 0;
  }
}

extern "C" REX_FUNC(__imp__XamUserGetXUID) {
  NBAJAM_TRACE("XamUserGetXUID");
  NBAJAM_ORIGINAL(__imp__XamUserGetXUID);
  if (!IsOnlineUser(ctx.r3.u32) || !ctx.r5.u32) {
    return original(ctx, base);
  }
  StoreBE64(base + ctx.r5.u32, UserXuid(ctx.r3.u32));
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__XamUserCheckPrivilege) {
  NBAJAM_TRACE("XamUserCheckPrivilege");
  NBAJAM_ORIGINAL(__imp__XamUserCheckPrivilege);
  if (!Online()) {
    return original(ctx, base);
  }
  if (ctx.r5.u32) {
    StoreBE32(base + ctx.r5.u32, 1);
  }
  ctx.r3.u64 = 0;
}

//----------------------------------------------------------------------------
// XNet addressing.
//----------------------------------------------------------------------------

extern "C" REX_FUNC(__imp__NetDll_XNetGetEthernetLinkStatus) {
  NBAJAM_TRACE("XNetGetEthernetLinkStatus");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetGetEthernetLinkStatus);
  if (!Online()) {
    return original(ctx, base);
  }
  ctx.r3.u64 = kEthernetLinkActive100Full;
}

extern "C" REX_FUNC(__imp__NetDll_XNetGetTitleXnAddr) {
  NBAJAM_TRACE("XNetGetTitleXnAddr");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetGetTitleXnAddr);
  if (!Online()) {
    return original(ctx, base);
  }
  if (ctx.r4.u32) {
    FillXnAddr(*reinterpret_cast<XnAddr*>(base + ctx.r4.u32), State().local_ip);
  }
  ctx.r3.u64 = kXnAddrStatusOnline;
}

// (caller, const XNADDR*, const XNKID*, IN_ADDR* out)
extern "C" REX_FUNC(__imp__NetDll_XNetXnAddrToInAddr) {
  NBAJAM_TRACE("XNetXnAddrToInAddr");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetXnAddrToInAddr);
  if (!Online()) {
    return original(ctx, base);
  }
  if (!ctx.r4.u32 || !ctx.r6.u32) {
    ctx.r3.u64 = 0x2726;  // WSAEINVAL
    return;
  }
  uint32_t ip = XnAddrToIp(*reinterpret_cast<const XnAddr*>(base + ctx.r4.u32));
  StoreBE32(base + ctx.r6.u32, ip);
  if (ip != State().local_ip) {
    g_last_peer_ip.store(ip);
  }
  REXLOG_INFO("[net] XNetXnAddrToInAddr -> {}", FormatIp(ip));
  ctx.r3.u64 = 0;
}

// (caller, IN_ADDR, XNADDR* out, XNKID* out)
extern "C" REX_FUNC(__imp__NetDll_XNetInAddrToXnAddr) {
  NBAJAM_TRACE("XNetInAddrToXnAddr");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetInAddrToXnAddr);
  if (!Online()) {
    return original(ctx, base);
  }
  if (ctx.r5.u32) {
    FillXnAddr(*reinterpret_cast<XnAddr*>(base + ctx.r5.u32), ctx.r4.u32);
  }
  if (ctx.r6.u32) {
    std::memset(base + ctx.r6.u32, 0, 8);
  }
  ctx.r3.u64 = 0;
}

// (caller, IN_ADDR server, DWORD service_id, IN_ADDR* out)
extern "C" REX_FUNC(__imp__NetDll_XNetServerToInAddr) {
  NBAJAM_TRACE("XNetServerToInAddr");
  if (!Online()) {
    ctx.r3.u64 = 0x2726;
    return;
  }
  REXLOG_INFO("[net] XNetServerToInAddr({}, service {:08X})", FormatIp(ctx.r4.u32),
              ctx.r5.u32);
  if (ctx.r6.u32) {
    StoreBE32(base + ctx.r6.u32, ctx.r4.u32);
  }
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetConnect) {
  NBAJAM_TRACE("XNetConnect");
  if (Online()) {
    REXLOG_INFO("[net] XNetConnect({})", FormatIp(ctx.r4.u32));
  }
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetGetConnectStatus) {
  NBAJAM_TRACE("XNetGetConnectStatus");
  ctx.r3.u64 = Online() ? kConnectStatusConnected : 0;
}

//----------------------------------------------------------------------------
// Session keys. Secure-association keys are meaningless without the real XNet
// crypto, but the game must get valid-looking ones back.
//----------------------------------------------------------------------------

// (caller, XNKID* out, XNKEY* out)
extern "C" REX_FUNC(__imp__NetDll_XNetCreateKey) {
  NBAJAM_TRACE("XNetCreateKey");
  static std::mutex mutex;
  static std::mt19937_64 rng{std::random_device{}()};
  std::lock_guard lock(mutex);
  if (ctx.r4.u32) {
    uint8_t* kid = base + ctx.r4.u32;
    StoreBE64(kid, rng());
    kid[0] = uint8_t((kid[0] & 0x0F) | 0x80);  // XNET_XNKID_ONLINE_PEER
  }
  if (ctx.r5.u32) {
    StoreBE64(base + ctx.r5.u32, rng());
    StoreBE64(base + ctx.r5.u32 + 8, rng());
  }
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetRegisterKey) {
  NBAJAM_TRACE("XNetRegisterKey");
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetUnregisterKey) {
  NBAJAM_TRACE("XNetUnregisterKey");
  ctx.r3.u64 = 0;
}

// (app, message, arg1, arg2). DirtySDK requires XOnlineGetServiceInfo (app FC,
// message 58007) to report an address for the title's LIVE service, otherwise
// NetConn fails with '-svc' and the game shows "sign-in required".
extern "C" REX_FUNC(__imp__XMsgInProcessCall) {
  NBAJAM_ORIGINAL(__imp__XMsgInProcessCall);
  constexpr uint32_t kXLiveBaseApp = 0xFC;
  constexpr uint32_t kGetServiceInfo = 0x00058007;
  if (!Online() || ctx.r3.u32 != kXLiveBaseApp || ctx.r4.u32 != kGetServiceInfo) {
    static std::mutex seen_mutex;
    static std::set<uint64_t> seen;
    const uint64_t key = (uint64_t(ctx.r3.u32) << 32) | ctx.r4.u32;
    const uint32_t app = ctx.r3.u32, message = ctx.r4.u32;
    original(ctx, base);
    std::lock_guard lock(seen_mutex);
    if (seen.insert(key).second) {
      REXLOG_INFO("[save] XMsgInProcessCall(app {:X}, message {:X}) = {:X} (first call)", app,
                  message, ctx.r3.u32);
    }
    return;
  }
  const uint32_t service_id = ctx.r5.u32, info = ctx.r6.u32;
  const uint16_t port = uint16_t(REXCVAR_GET(online_service_port));
  REXLOG_INFO("[net] XOnlineGetServiceInfo(service {:08X}) -> {}:{}", service_id,
              FormatIp(State().server_ip), port);
  if (info) {
    // XONLINE_SERVICE_INFO { DWORD dwServiceID; IN_ADDR serviceIP; WORD wServicePort; WORD wReserved; }
    StoreBE32(base + info, service_id);
    StoreBE32(base + info + 4, State().server_ip);
    StoreBE16(base + info + 8, port);
    StoreBE16(base + info + 10, 0);
  }
  ctx.r3.u64 = 0;
}

//----------------------------------------------------------------------------
// Service discovery: everything points at the configured server.
//----------------------------------------------------------------------------

namespace {

using rex::X_RESULT;

// XTitleServerCreateEnumerator (XLiveBase app FC, messages 58039/5803A): the Xbox LIVE
// title servers (LSP) whose name starts with the filter the game writes into the
// enumerator's private data. NBA Jam reaches EA's redirector this way; the answer is one
// server, ours, under the name the game asked for.
constexpr uint32_t kXLiveBaseApp = 0xFC;
constexpr uint32_t kTitleServerOpen = 0x00058039;
constexpr uint32_t kTitleServerInfoSize = 208;  // XTITLE_SERVER_INFO

class TitleServerEnumerator : public rex::system::XEnumerator {
 public:
  TitleServerEnumerator(rex::system::KernelState* kernel_state, size_t items)
      : XEnumerator(kernel_state, items, kTitleServerInfoSize) {}

  // The private data: the name filter (char[200]) comes first.
  void* extra = nullptr;

  uint32_t WriteItems(uint32_t, uint8_t* data, uint32_t* written_count) override {
    if (done_) {
      return X_ERROR_NO_MORE_FILES;
    }
    done_ = true;
    // XTITLE_SERVER_INFO { IN_ADDR inaServer; DWORD dwFlags; CHAR szServerInfo[200]; }
    std::memset(data, 0, kTitleServerInfoSize);
    StoreBE32(data, State().server_ip);
    const char* filter = extra ? static_cast<const char*>(extra) : "";
    const size_t length = strnlen(filter, 199);
    std::memcpy(data + 8, filter, length);
    REXLOG_INFO("[net] title servers '{}' -> {}", std::string(filter, length),
                FormatIp(State().server_ip));
    if (written_count) {
      *written_count = 1;
    }
    return X_ERROR_SUCCESS;
  }

 private:
  bool done_ = false;
};

}  // namespace

// (user, app, open message, close message, private size, items, flags, HANDLE* out). The SDK
// creates none of these; online, the title server enumerator gets one of ours.
extern "C" REX_FUNC(__imp__XamCreateEnumeratorHandle) {
  NBAJAM_ORIGINAL(__imp__XamCreateEnumeratorHandle);
  const uint32_t user = ctx.r3.u32, app = ctx.r4.u32, open = ctx.r5.u32, close = ctx.r6.u32;
  const uint32_t extra_size = ctx.r7.u32, items = ctx.r8.u32, flags = ctx.r9.u32;
  const uint32_t handle_out = ctx.r10.u32;
  if (!Online() || app != kXLiveBaseApp || open != kTitleServerOpen || !handle_out) {
    original(ctx, base);
    if (Online()) {
      REXLOG_INFO("[net] XamCreateEnumeratorHandle(app {:X}, message {:X}) = {:X}", app, open,
                  ctx.r3.u32);
    }
    return;
  }
  auto e = rex::system::make_object<TitleServerEnumerator>(REX_KERNEL_STATE(),
                                                           std::max<uint32_t>(items, 1));
  const auto result = e->Initialize(user, app, open, close, flags, extra_size, &e->extra);
  if (XFAILED(result)) {
    ctx.r3.u64 = result;
    return;
  }
  StoreBE32(base + handle_out, e->handle());
  ctx.r3.u64 = 0;  // X_ERROR_SUCCESS
}

// (caller, const char* host, WSAEVENT, XNDNS** out)
extern "C" REX_FUNC(__imp__NetDll_XNetDnsLookup) {
  NBAJAM_TRACE("XNetDnsLookup");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetDnsLookup);
  if (!Online()) {
    return original(ctx, base);
  }
  const char* host = ctx.r4.u32 ? reinterpret_cast<const char*>(base + ctx.r4.u32) : "";
  const uint32_t ip = State().server_ip;
  REXLOG_INFO("[net] XNetDnsLookup('{}') -> {}", host, FormatIp(ip));
  if (ctx.r6.u32) {
    uint32_t guest = 0;
    XnDns* dns = GuestAlloc<XnDns>(base, guest);
    StoreBE32(dns->count, 1);
    StoreBE32(dns->addrs[0], ip);
    StoreBE32(base + ctx.r6.u32, guest);
  }
  SignalEvent(ctx.r5.u32);
  ctx.r3.u64 = 0;
}

// (caller, DWORD flags, WSAEVENT, XNQOS** out)
extern "C" REX_FUNC(__imp__NetDll_XNetQosServiceLookup) {
  NBAJAM_TRACE("XNetQosServiceLookup");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetQosServiceLookup);
  if (!Online()) {
    return original(ctx, base);
  }
  REXLOG_INFO("[net] XNetQosServiceLookup(flags {:X})", ctx.r4.u32);
  if (ctx.r6.u32) {
    uint32_t guest = 0;
    XnQos* qos = GuestAlloc<XnQos>(base, guest);
    StoreBE32(qos->count, 1);
    XnQosInfo& info = qos->info[0];
    info.flags = kQosInfoContacted;
    StoreBE16(info.probes_xmit, 4);
    StoreBE16(info.probes_recv, 4);
    StoreBE16(info.rtt_min, 20);
    StoreBE16(info.rtt_med, 25);
    StoreBE32(info.up_bps, 10'000'000);
    StoreBE32(info.down_bps, 50'000'000);
    StoreBE32(base + ctx.r6.u32, guest);
  }
  SignalEvent(ctx.r5.u32);
  ctx.r3.u64 = 0;
}

//----------------------------------------------------------------------------
// The identity frame. Every TCP connection the game makes to the online server starts with
// it, ahead of the game's own bytes (little-endian): "NJID", u32 version (1), u64 XUID, the
// 32-byte secret. The server reads it before the Blaze stream and accepts a sign-in only for
// the XUID it proves, so the proof belongs to that connection and not to an address other
// players may share (a household, or a carrier's NAT).
//----------------------------------------------------------------------------

namespace {

constexpr uint32_t kIdentityFrameVersion = 1;

std::mutex g_identity_frame_mutex;
std::unordered_set<uint32_t> g_identity_frame_pending;  // guest stream sockets to the server

void NoteServerConnect(uint32_t socket, const uint8_t* sa) {
  if (LoadBE32(sa + 4) != State().server_ip || IsDatagram(socket)) {
    return;
  }
  std::lock_guard lock(g_identity_frame_mutex);
  g_identity_frame_pending.insert(socket);
}

void ForgetIdentityFrame(uint32_t socket) {
  std::lock_guard lock(g_identity_frame_mutex);
  g_identity_frame_pending.erase(socket);
}

// Before the first send on a connection to the server. A new connection's buffer always
// has room for 48 bytes; if a send would still block, waits for it a little.
void SendIdentityFrame(uint32_t socket) {
  if (!Online()) {
    return;
  }
  {
    std::lock_guard lock(g_identity_frame_mutex);
    if (!g_identity_frame_pending.erase(socket)) {
      return;
    }
  }
  TunnelSocket native;
  if (!NativeHandle(socket, native)) {
    return;
  }
  const Identity& identity = State().identity;
  std::vector<uint8_t> frame = {'N', 'J', 'I', 'D'};
  PutLE32(frame, kIdentityFrameVersion);
  PutLE32(frame, uint32_t(identity.xuid));
  PutLE32(frame, uint32_t(identity.xuid >> 32));
  frame.insert(frame.end(), identity.secret.begin(), identity.secret.end());
  size_t sent = 0;
  for (int tries = 0; sent < frame.size() && tries < 100; ++tries) {
    const int n = ::send(native, reinterpret_cast<const char*>(frame.data() + sent),
                         int(frame.size() - sent), 0);
    if (n > 0) {
      sent += size_t(n);
      continue;
    }
    fd_set set;
    FD_ZERO(&set);
    FD_SET(native, &set);
    timeval timeout{0, 10'000};
    ::select(int(native) + 1, nullptr, &set, nullptr, &timeout);
  }
  if (sent == frame.size()) {
    REXLOG_INFO("[net] identity {:016X} sent on socket {:X}", identity.xuid, socket);
  } else {
    REXLOG_ERROR("[net] could not send the identity on socket {:X} ({} of {} bytes); the "
                 "server will refuse the sign-in",
                 socket, sent, frame.size());
  }
}

}  // namespace

//----------------------------------------------------------------------------
// Socket tracing, to discover which servers and ports the game expects.
//----------------------------------------------------------------------------

extern "C" REX_FUNC(__imp__NetDll_connect) {
  NBAJAM_TRACE("connect");
  NBAJAM_ORIGINAL(__imp__NetDll_connect);
  if (Online() && ctx.r5.u32) {
    LogSockaddr("connect", ctx.r4.u32, base + ctx.r5.u32);
    NoteServerConnect(ctx.r4.u32, base + ctx.r5.u32);
  }
  original(ctx, base);
}

// (caller, socket, const sockaddr*, namelen). Instances sharing one PC advertise
// distinct loopback addresses (127.0.0.2, 127.0.0.3, ...); binding each one's
// wildcard sockets to its own address lets both use the game's fixed ports.
// Through the tunnel, datagram sockets bind an ephemeral port instead and are
// known to peers by the requested one (see Tunnel::ports).
extern "C" REX_FUNC(__imp__NetDll_bind) {
  NBAJAM_TRACE("bind");
  NBAJAM_ORIGINAL(__imp__NetDll_bind);
  const uint32_t socket = ctx.r4.u32;
  uint8_t* sa = ctx.r5.u32 ? base + ctx.r5.u32 : nullptr;
  const bool tunneled = Online() && sa && (State(), TunnelActive()) && IsDatagram(socket);
  const bool pin = !tunneled && Online() && sa && LoadBE32(sa + 4) == 0 &&
                   IsLoopback(State().local_ip);
  if (Online() && sa) {
    LogSockaddr("bind", socket, sa);
  }
  uint8_t saved[6];
  if (tunneled) {
    std::memcpy(saved, sa + 2, 6);
    std::memset(sa + 2, 0, 6);
  }
  if (pin) {
    StoreBE32(sa + 4, State().local_ip);
  }
  original(ctx, base);
  if (pin) {
    StoreBE32(sa + 4, 0);
  }
  if (tunneled) {
    std::memcpy(sa + 2, saved, 6);
    TunnelSocket native;
    if (ctx.r3.u32 == 0 && NativeHandle(socket, native)) {
      const uint16_t requested = uint16_t((saved[0] << 8) | saved[1]);
      SetVirtualPort(socket, requested ? requested : NativeLocalPort(native));
    }
  }
}

namespace {

// Logs a socket call unless it repeats the previous call to the same function
// with the same arguments and result.
void LogSocketCall(const char* name, std::atomic<uint64_t>& last, const uint32_t args[3],
                   uint32_t result, uint32_t last_error) {
  // A select that finds nothing ready is polling (hundreds a second while a connect is
  // pending) and would rotate the log away.
  if (!Online() || (result == 0 && std::string_view(name) == "select")) {
    return;
  }
  const uint64_t key = (uint64_t(args[0] ^ args[1] * 31 ^ args[2] * 131) << 32) | result;
  if (last.exchange(key) == key) {
    return;
  }
  REXLOG_INFO("[net] {}({:X}, {:X}, {:X}) = {:X}  (WSAGetLastError {})", name, args[0], args[1],
              args[2], result, last_error);
}

}  // namespace

extern "C" REX_FUNC(__imp__NetDll_WSAGetLastError);

namespace {

// The runtime reads the host's last error lazily, so any host call made on the
// guest thread between a failed socket call and WSAGetLastError (logging, XAM)
// can reset it to 0, which DirtySDK treats as a fatal socket error. Socket
// wrappers capture the error at the point of failure instead.
thread_local uint32_t t_socket_error = 0;

// Error the guest's next WSAGetLastError on this thread reports, ahead of the
// runtime's own.
thread_local uint32_t t_forced_error = 0;

uint32_t ResolveStaleSocketError(uint32_t socket, uint32_t error);

uint32_t CaptureSocketError(PPCContext& ctx, uint8_t* base) {
  PPCContext probe = ctx;
  probe.r3.u64 = 1;
  __imp__NetDll_WSAGetLastError(probe, base);
  if (probe.r3.u32) {
    t_socket_error = probe.r3.u32;
  }
  return probe.r3.u32;
}

}  // namespace

// Traces (socket, arg, arg) and the error code the game will see on failure,
// after running `before`; `after` sees `args` and `result`.
#define NBAJAM_SOCKET_TRACE_WITH(name, before, after)                         \
  extern "C" REX_FUNC(__imp__NetDll_##name) {                                  \
    NBAJAM_ORIGINAL(__imp__NetDll_##name);                                    \
    before;                                                                    \
    static std::atomic<uint64_t> last{0};                                      \
    const uint32_t args[3] = {ctx.r4.u32, ctx.r5.u32, ctx.r6.u32};             \
    original(ctx, base);                                                       \
    const uint32_t result = ctx.r3.u32;                                        \
    after;                                                                     \
    uint32_t error = 0;                                                        \
    if (result == 0xFFFFFFFF) {                                                \
      error = CaptureSocketError(ctx, base);                                   \
      const uint32_t resolved = ResolveStaleSocketError(args[0], error);       \
      if (resolved != error) {                                                 \
        error = t_socket_error = t_forced_error = resolved;                    \
      }                                                                        \
      if (Online() && error != 10035) {                                        \
        last.store(0);                                                         \
      }                                                                        \
    }                                                                          \
    LogSocketCall(#name, last, args, result, error);                           \
    ctx.r3.u64 = result;                                                       \
  }
#define NBAJAM_SOCKET_TRACE(name) NBAJAM_SOCKET_TRACE_WITH(name, (void)0, (void)0)

namespace {

uint16_t LoadBE16(const uint8_t* p) {
  return uint16_t((p[0] << 8) | p[1]);
}

// What a stream packet looks like. Blaze 3.x packets start with a 12-byte header (u16
// length, u16 component, u16 command, u16 error, u16 type, u16 id); a secure connection
// starts with an SSL/TLS handshake record (16 03 xx).
std::string DescribeStream(const uint8_t* data, uint32_t length) {
  if (length >= 3 && data[1] == 0x03 && data[0] >= 0x14 && data[0] <= 0x17) {
    static constexpr const char* kRecord[] = {"change cipher spec", "alert", "handshake",
                                              "application data"};
    return fmt::format("SSL/TLS {} record, version 3.{}", kRecord[data[0] - 0x14], data[2]);
  }
  if (length >= 4 && (std::memcmp(data, "GET ", 4) == 0 || std::memcmp(data, "POST", 4) == 0 ||
                      std::memcmp(data, "HTTP", 4) == 0)) {
    const auto* text = reinterpret_cast<const char*>(data);
    const size_t end = std::string_view(text, std::min<uint32_t>(length, 160)).find('\r');
    return "HTTP: " + std::string(text, end == std::string_view::npos ? std::min<uint32_t>(length, 160) : end);
  }
  if (length >= 12) {
    return fmt::format("as Blaze: length {} component {:X} command {:X} error {:X} type {:X} id {}",
                       LoadBE16(data), LoadBE16(data + 2), LoadBE16(data + 4), LoadBE16(data + 6),
                       LoadBE16(data + 8), LoadBE16(data + 10));
  }
  return "";
}

// Logs the first 16 packets, then every power-of-two count, per socket and direction, as hex
// with DescribeStream's reading: phase 0 of online play, learning what the game sends EA's
// servers.
void TraceStream(const char* what, uint32_t socket, const uint8_t* base, uint32_t buffer,
                 uint32_t length) {
  if (!Online() || !buffer || length == 0 || length == 0xFFFFFFFF) {
    return;
  }
  static std::mutex mutex;
  static std::unordered_map<uint64_t, uint32_t> counts;
  uint32_t n;
  {
    std::lock_guard lock(mutex);
    n = ++counts[(uint64_t(socket) << 1) | (what[0] == 'r')];
  }
  if (n > 16 && (n & (n - 1)) != 0) {
    return;
  }
  const uint8_t* data = base + buffer;
  std::string hex;
  for (uint32_t i = 0; i < std::min<uint32_t>(length, 64); ++i) {
    hex += fmt::format("{:02X}", data[i]);
  }
  REXLOG_INFO("[blaze] {} {:X} #{} len {} {} [{}]", what, socket, n, length,
              DescribeStream(data, length), hex);
}

}  // namespace

NBAJAM_SOCKET_TRACE_WITH(recv, (void)0, TraceStream("recv", args[0], base, args[1], result))
NBAJAM_SOCKET_TRACE_WITH(send,
                         (SendIdentityFrame(ctx.r4.u32),
                          TraceStream("send", ctx.r4.u32, base, ctx.r5.u32, ctx.r6.u32)),
                         (void)0)
std::string NbajamGuestBacktrace(const PPCContext& ctx, const uint8_t* base);

//----------------------------------------------------------------------------
// Datagram sockets. The runtime's UDP path cannot carry peer traffic: sendto
// byte-swaps the destination twice and WSARecvFrom is a stub that fails
// without an error code. Online, datagram sockets bypass it and use their
// native handles directly.
//----------------------------------------------------------------------------

namespace {

void LogOnChange(const char* what, uint64_t key, const std::string& text);

constexpr uint32_t kWsaIoIncomplete = 996;
constexpr uint32_t kWsaIoPending = 997;
constexpr uint32_t kWsaEWouldBlock = 10035;
constexpr uint32_t kWsaEConnReset = 10054;
constexpr uint32_t kLoopbackIp = 0x7F000001;

#ifdef _WIN32
using NativeSocket = SOCKET;
using NativeSockLen = int;
#else
using NativeSocket = int;
using NativeSockLen = socklen_t;
#endif

// An overlapped WSARecvFrom waiting for data; the watcher thread signals its
// event once the socket is readable.
struct PendingRecv {
  uint32_t socket;
  NativeSocket native;
  uint32_t buffer, length, from, fromlen, event;
  bool signaled = false;
  uint16_t port = 0;  // local port, for tunneled datagrams
};

std::mutex g_dgram_mutex;
std::condition_variable g_dgram_cv;
std::unordered_set<uint32_t> g_dgram_sockets;
std::unordered_map<uint32_t, PendingRecv> g_pending_recvs;  // by guest OVERLAPPED

// Logs the first datagram and then every power-of-two count per socket and
// direction, so both ends' traffic is visible without flooding the log.
void CountDatagram(const char* what, uint32_t socket, uint32_t ip, uint16_t port,
                   const uint8_t* data, int length) {
  static std::mutex mutex;
  static std::unordered_map<uint64_t, uint32_t> counts;
  uint32_t n;
  {
    std::lock_guard lock(mutex);
    n = ++counts[(uint64_t(socket) << 1) | (what[0] == 'r')];
  }
  // OSDK session control messages ("osdkctrl" + u32 length + "name|CMD|args"),
  // which carry each player's session attributes.
  const std::string_view view(reinterpret_cast<const char*>(data), size_t(std::max(length, 0)));
  if (const size_t at = view.find("osdkctrl"); at != std::string_view::npos && at + 12 <= view.size()) {
    const uint8_t* p = data + at + 8;
    const size_t text_length = (size_t(p[0]) << 24) | (size_t(p[1]) << 16) | (size_t(p[2]) << 8) | p[3];
    const std::string_view text = view.substr(at + 12, std::min(text_length, view.size() - at - 12));
    REXLOG_INFO("[osdk] {} {} {}: {}", what, what[0] == 'r' ? "from" : "to", FormatIp(ip), text);
  }
  if (n <= 12 || (n & (n - 1)) == 0) {
    std::string hex;
    for (int i = 0; i < std::min(length, 48); ++i) {
      hex += fmt::format("{:02X}", data[i]);
    }
    REXLOG_INFO("[net] {} {:X} #{} {} {}:{} len {} [{}]", what, socket, n,
                what[0] == 'r' ? "from" : "to", FormatIp(ip), port, length, hex);
  }
}

// Logs each distinct guest call stack that sends on a datagram socket, to find
// the game code behind its in-match traffic.
void LogDatagramStack(uint32_t socket, const PPCContext& ctx, const uint8_t* base) {
  constexpr size_t kMaxStacks = 64;
  static std::mutex mutex;
  static std::unordered_set<std::string> seen;
  const std::string stack = NbajamGuestBacktrace(ctx, base);
  std::lock_guard lock(mutex);
  if (seen.size() < kMaxStacks && seen.insert(stack).second) {
    REXLOG_INFO("[net] send stack {:X}: {}", socket, stack);
  }
}

bool IsDatagram(uint32_t socket) {
  std::lock_guard lock(g_dgram_mutex);
  return g_dgram_sockets.count(socket) != 0;
}

bool NativeHandle(uint32_t socket, NativeSocket& out) {
  auto object = REX_KERNEL_OBJECTS()->LookupObject<rex::system::XSocket>(socket);
  if (!object) {
    return false;
  }
  out = NativeSocket(object->native_handle());
  return true;
}

// The runtime's stream recv/send can fail without setting a socket error, so
// the guest reads whatever the thread last left behind (e.g. 2 from a missing
// game file, or 0x8007065B from an unimplemented XSession call when a player
// leaves) and DirtySDK drops the lobby connection. A non-Winsock code is
// replaced by the socket's real pending error, or WSAEWOULDBLOCK if none.
// WSAENOTCONN is stale too when the socket is connected: a failed connect elsewhere on
// the thread (online, the game's HTTP request to port 8008) leaves it behind, and Blaze's
// next empty recv then reports it and drops the login (SDK_ERR_SERVER_DISCONNECT).
uint32_t ResolveStaleSocketError(uint32_t socket, uint32_t error) {
  constexpr uint32_t kSdkWouldBlock = 31;
  constexpr uint32_t kWsaENotConn = 10057;
  const bool winsock = error >= 10000 && error < 12000;
  if ((winsock && error != kWsaENotConn) || error == kSdkWouldBlock || error == 996 ||
      error == 997) {
    return error;
  }
  NativeSocket native;
  if (!NativeHandle(socket, native)) {
    return error;
  }
  if (error == kWsaENotConn) {
    sockaddr_storage peer{};
    NativeSockLen peer_len = sizeof(peer);
    if (::getpeername(native, reinterpret_cast<sockaddr*>(&peer), &peer_len) != 0) {
      return error;  // really not connected
    }
  }
  int pending = 0;
  NativeSockLen len = sizeof(pending);
  if (::getsockopt(native, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &len) != 0) {
    return error;
  }
  const uint32_t resolved = pending ? uint32_t(pending) : kWsaEWouldBlock;
  static std::atomic<uint64_t> last{0};
  const uint64_t key = (uint64_t(socket) << 32) | (error << 16) ^ resolved;
  if (Online() && last.exchange(key) != key) {
    REXLOG_INFO("[net] socket {:X}: stale error {} replaced by {}", socket, error, resolved);
  }
  return resolved;
}

uint32_t NativeError() {
#ifdef _WIN32
  return uint32_t(WSAGetLastError());
#else
  if (errno == EAGAIN || errno == EWOULDBLOCK) {
    return kWsaEWouldBlock;
  }
  return errno == ECONNREFUSED ? kWsaEConnReset : 10000 + uint32_t(errno);
#endif
}

bool Readable(NativeSocket native) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(native, &set);
  timeval timeout{};
  return ::select(int(native) + 1, &set, nullptr, nullptr, &timeout) > 0;
}

// Receives one pending datagram without blocking, reporting the sender in
// guest XSOCKADDR_IN form. Returns the length, or -1 with `error` set.
// The port peers address `socket` by: its virtual port through the tunnel.
uint16_t SocketPort(uint32_t socket, NativeSocket native) {
  const uint16_t port = VirtualPort(socket);
  return port ? port : NativeLocalPort(native);
}

void StoreFrom(uint8_t* base, uint32_t from, uint32_t fromlen, uint32_t ip, uint16_t port) {
  if (from) {
    uint8_t* sa = base + from;
    StoreBE16(sa, AF_INET);
    StoreBE16(sa + 2, port);
    StoreBE32(sa + 4, ip);
    std::memset(sa + 8, 0, 8);
  }
  if (fromlen) {
    StoreBE32(base + fromlen, 16);
  }
}

int ReceiveDatagram(uint8_t* base, uint32_t socket, NativeSocket native, uint32_t buffer,
                    uint32_t length, uint32_t from, uint32_t fromlen, uint32_t& error) {
  if (TunnelActive()) {
    TunnelDatagram d;
    if (TunnelPop(SocketPort(socket, native), d)) {
      const int n = int(std::min<size_t>(length, d.data.size()));
      std::memcpy(base + buffer, d.data.data(), size_t(n));
      CountDatagram("recv", socket, d.ip, d.port, base + buffer, n);
      NoteGamePeer(d.ip, d.port);
      StoreFrom(base, from, fromlen, d.ip, d.port);
      return n;
    }
  }
  for (;;) {
    if (!Readable(native)) {
      error = kWsaEWouldBlock;
      return -1;
    }
    sockaddr_in addr{};
    NativeSockLen addr_len = sizeof(addr);
    const int n = ::recvfrom(native, reinterpret_cast<char*>(base + buffer), int(length), 0,
                             reinterpret_cast<sockaddr*>(&addr), &addr_len);
    if (n < 0) {
      error = NativeError();
      // An ICMP port-unreachable from an earlier send; not a receive failure.
      if (error == kWsaEConnReset) {
        continue;
      }
      return -1;
    }
    const uint32_t ip = ntohl(addr.sin_addr.s_addr);
    CountDatagram("recv", socket, ip, ntohs(addr.sin_port), base + buffer, n);
    NoteGamePeer(ip, ntohs(addr.sin_port));
    StoreFrom(base, from, fromlen, ip, ntohs(addr.sin_port));
    return n;
  }
}

void WakeTunnelReceivers(uint16_t port) {
  std::vector<uint32_t> events;
  {
    std::lock_guard lock(g_dgram_mutex);
    for (auto& [overlapped, op] : g_pending_recvs) {
      if (!op.signaled && op.port == port) {
        op.signaled = true;
        events.push_back(op.event);
      }
    }
  }
  for (uint32_t event : events) {
    SignalEvent(event);
  }
}

void WatchPendingRecvs() {
  for (;;) {
    struct Armed {
      uint32_t overlapped;
      NativeSocket native;
      uint16_t port;
    };
    std::vector<Armed> armed;
    {
      std::unique_lock lock(g_dgram_mutex);
      g_dgram_cv.wait(lock, [&] {
        armed.clear();
        for (const auto& [overlapped, op] : g_pending_recvs) {
          if (!op.signaled) {
            armed.push_back({overlapped, op.native, op.port});
          }
        }
        return !armed.empty();
      });
    }
    fd_set set;
    FD_ZERO(&set);
    int max_fd = 0;
    for (const Armed& a : armed) {
      FD_SET(a.native, &set);
      max_fd = std::max(max_fd, int(a.native));
    }
    timeval timeout{0, 5000};
    int ready = ::select(max_fd + 1, &set, nullptr, nullptr, &timeout);
    if (ready < 0) {
      FD_ZERO(&set);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::vector<uint16_t> tunneled;
    for (const Armed& a : armed) {
      if (TunnelActive() && TunnelPending(a.port)) {
        tunneled.push_back(a.port);
      }
    }
    if (ready <= 0 && tunneled.empty()) {
      continue;
    }
    std::vector<uint32_t> events;
    {
      std::lock_guard lock(g_dgram_mutex);
      for (const Armed& a : armed) {
        auto it = g_pending_recvs.find(a.overlapped);
        const bool has_data =
            (ready > 0 && FD_ISSET(a.native, &set)) ||
            std::find(tunneled.begin(), tunneled.end(), a.port) != tunneled.end();
        if (has_data && it != g_pending_recvs.end() && !it->second.signaled &&
            it->second.native == a.native) {
          it->second.signaled = true;
          events.push_back(it->second.event);
        }
      }
    }
    for (uint32_t event : events) {
      static std::atomic<uint32_t> signals{0};
      const uint32_t n = ++signals;
      if ((n & (n - 1)) == 0) {
        REXLOG_INFO("[net] recv watcher signal #{} event {:X}", n, event);
      }
      SignalEvent(event);
    }
  }
}

void StartRecvWatcher() {
  static std::once_flag once;
  std::call_once(once, [] { std::thread(WatchPendingRecvs).detach(); });
}

}  // namespace

// (caller, socket, buffer, length, flags, sockaddr* from, int* fromlen)
extern "C" REX_FUNC(__imp__NetDll_recvfrom) {
  NBAJAM_ORIGINAL(__imp__NetDll_recvfrom);
  const uint32_t socket = ctx.r4.u32;
  NativeSocket native;
  if (!Online() || !IsDatagram(socket) || !NativeHandle(socket, native)) {
    return original(ctx, base);
  }
  uint32_t error = 0;
  const int n = ReceiveDatagram(base, socket, native, ctx.r5.u32, ctx.r6.u32, ctx.r8.u32, ctx.r9.u32,
                                error);
  if (n < 0) {
    t_forced_error = error;
  }
  ctx.r3.u64 = uint32_t(n);
}

// (caller, socket, sockaddr* name, int* namelen). The runtime only stubs this.
// CommUDP reads each open socket's bound port to share one socket between all
// peers on the game port; without it a second peer gets a socket of its own
// whose bind fails, and that connection never comes up.
extern "C" REX_FUNC(__imp__NetDll_getsockname) {
  const uint32_t socket = ctx.r4.u32, name = ctx.r5.u32, namelen = ctx.r6.u32;
  NativeSocket native;
  sockaddr_in local{};
  NativeSockLen len = sizeof(local);
  if (!name || !namelen || LoadBE32(base + namelen) < 16 || !NativeHandle(socket, native) ||
      ::getsockname(native, reinterpret_cast<sockaddr*>(&local), &len) != 0) {
    t_forced_error = 10022;  // WSAEINVAL
    ctx.r3.u64 = 0xFFFFFFFF;
    return;
  }
  uint8_t* sa = base + name;
  std::memset(sa, 0, 16);
  StoreBE16(sa, AF_INET);
  const uint16_t virtual_port = VirtualPort(socket);
  StoreBE16(sa + 2, virtual_port ? virtual_port : ntohs(local.sin_port));
  StoreBE32(sa + 4, ntohl(local.sin_addr.s_addr));
  StoreBE32(base + namelen, 16);
  ctx.r3.u64 = 0;
}

// (caller, socket, buffer, length, flags, const sockaddr* to, tolen)
// DirtySDK's send-address remap table turns the peer's address into 127.0.0.1
// on the wire, while CommUDP keeps matching replies against the real peer
// address. Instances sharing one PC listen on their own loopback address, so
// that traffic is redirected to the peer XNetXnAddrToInAddr resolved.
extern "C" REX_FUNC(__imp__NetDll_sendto) {
  NBAJAM_ORIGINAL(__imp__NetDll_sendto);
  const uint32_t socket = ctx.r4.u32, buffer = ctx.r5.u32, length = ctx.r6.u32,
                 to = ctx.r8.u32;
  NativeSocket native;
  if (!Online() || !to || !IsDatagram(socket) || !NativeHandle(socket, native)) {
    return original(ctx, base);
  }
  const uint8_t* sa = base + to;
  const uint32_t requested = LoadBE32(sa + 4);
  const uint16_t port = uint16_t((sa[2] << 8) | sa[3]);
  const uint32_t peer = g_last_peer_ip.load();
  uint32_t ip = requested;
  if (requested == kLoopbackIp && peer && IsLoopback(State().local_ip) &&
      State().local_ip != kLoopbackIp) {
    ip = peer;
  }
  int n;
  if (IsTunnelAddress(ip)) {
    n = TunnelSendData(ip, port, SocketPort(socket, native), base + buffer, length);
  } else {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(ip);
    n = ::sendto(native, reinterpret_cast<const char*>(base + buffer), int(length), 0,
                 reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
  }
  uint32_t error = 0;
  if (n < 0) {
    error = NativeError();
    t_forced_error = error;
  } else {
    CountDatagram("send", socket, ip, port, base + buffer, n);
    NoteGamePeer(ip, port);
    LogDatagramStack(socket, ctx, base);
  }
  LogOnChange("sendto", socket,
              fmt::format("to {}:{}{} = {} error {}", FormatIp(requested), port,
                          ip != requested ? " -> " + FormatIp(ip) : "",
                          n < 0 ? "fail" : "ok", error));
  ctx.r3.u64 = uint32_t(n);
}

extern "C" REX_FUNC(__imp__sub_82827F88);

// DirtySDK's send-address remap(context, out, in) -> the sockaddr to use (NHL's
// sub_82753958, with a context first). It turns the lobby's 127.0.0.1 into the online
// server's address, but also rewrites a peer's address to the server's (127.0.0.1 with a
// local server), which sends peer traffic to the server instead of the peer, so peers keep
// their own address (real, virtual or another instance's loopback).
extern "C" REX_FUNC(sub_82827F88) {
  const uint32_t in = ctx.r5.u32;
  const uint32_t requested = in ? LoadBE32(base + in + 4) : 0;
  __imp__sub_82827F88(ctx, base);
  const uint32_t out = ctx.r3.u32;
  if (!Online() || !out || out == in || !requested) {
    return;
  }
  const uint32_t server = State().server_ip, local = State().local_ip;
  const uint32_t remapped = LoadBE32(base + out + 4);
  const bool peer = IsLoopback(requested)
                        ? IsLoopback(local) && requested != kLoopbackIp
                        : requested != server && requested != local;
  if (peer && requested != remapped && (remapped == server || remapped == kLoopbackIp)) {
    StoreBE32(base + out + 4, requested);
  }
}

extern "C" REX_FUNC(__imp__sub_82859F60);

// DirtySDK's XSession wrapper status(session, selector, ...). Its state is at +664: 0 idle,
// 22 and up failed ('fail'), which makes ConnApi drop every peer. Logs each session's state
// as it changes (ConnApi polls 'fail' every frame).
extern "C" REX_FUNC(sub_82859F60) {
  const uint32_t session = ctx.r3.u32;
  __imp__sub_82859F60(ctx, base);
  if (Online() && session) {
    LogOnChange("xsession", session,
                fmt::format("state {}", int32_t(LoadBE32(base + session + 664))));
  }
}

// (caller, socket, WSABUF* buffers, count, DWORD* received, DWORD* flags,
//  sockaddr* from, int* fromlen, [stack] OVERLAPPED*, completion routine)
extern "C" REX_FUNC(__imp__NetDll_WSARecvFrom) {
  NBAJAM_ORIGINAL(__imp__NetDll_WSARecvFrom);
  const uint32_t socket = ctx.r4.u32, buffers = ctx.r5.u32, count = ctx.r6.u32,
                 received = ctx.r7.u32, flags = ctx.r8.u32, from = ctx.r9.u32,
                 fromlen = ctx.r10.u32;
  const uint32_t overlapped = LoadBE32(base + ctx.r1.u32 + 84);
  NativeSocket native;
  if (!Online() || !IsDatagram(socket) || !count || !NativeHandle(socket, native)) {
    return original(ctx, base);
  }
  const uint32_t length = LoadBE32(base + buffers), buffer = LoadBE32(base + buffers + 4);
  const uint32_t event = overlapped ? LoadBE32(base + overlapped + 16) : 0;
  uint32_t error = 0;
  const int n = ReceiveDatagram(base, socket, native, buffer, length, from, fromlen, error);
  if (n >= 0) {
    if (received) {
      StoreBE32(base + received, uint32_t(n));
    }
    if (flags) {
      StoreBE32(base + flags, 0);
    }
    if (overlapped) {
      StoreBE32(base + overlapped + 4, uint32_t(n));
    }
    SignalEvent(event);
    ctx.r3.u64 = 0;
    return;
  }
  if (error != kWsaEWouldBlock || !overlapped) {
    t_forced_error = error;
    ctx.r3.u64 = 0xFFFFFFFF;
    return;
  }
  {
    std::lock_guard lock(g_dgram_mutex);
    g_pending_recvs[overlapped] = {socket, native, buffer, length, from,
                                   fromlen, event, false, SocketPort(socket, native)};
  }
  StartRecvWatcher();
  g_dgram_cv.notify_one();
  t_forced_error = kWsaIoPending;
  ctx.r3.u64 = 0xFFFFFFFF;
}

// (caller, socket, OVERLAPPED*, DWORD* transferred, wait, DWORD* flags)
extern "C" REX_FUNC(__imp__NetDll_WSAGetOverlappedResult) {
  NBAJAM_ORIGINAL(__imp__NetDll_WSAGetOverlappedResult);
  const uint32_t overlapped = ctx.r5.u32, transferred = ctx.r6.u32, flags = ctx.r8.u32;
  PendingRecv op;
  {
    std::lock_guard lock(g_dgram_mutex);
    auto it = g_pending_recvs.find(overlapped);
    if (it == g_pending_recvs.end()) {
      return original(ctx, base);
    }
    op = it->second;
  }
  uint32_t error = 0;
  const int n =
      ReceiveDatagram(base, op.socket, op.native, op.buffer, op.length, op.from, op.fromlen, error);
  {
    std::lock_guard lock(g_dgram_mutex);
    auto it = g_pending_recvs.find(overlapped);
    if (it != g_pending_recvs.end()) {
      if (n < 0 && error == kWsaEWouldBlock) {
        it->second.signaled = false;
      } else {
        g_pending_recvs.erase(it);
      }
    }
  }
  if (n >= 0) {
    if (transferred) {
      StoreBE32(base + transferred, uint32_t(n));
    }
    if (flags) {
      StoreBE32(base + flags, 0);
    }
    StoreBE32(base + overlapped + 4, uint32_t(n));
    ctx.r3.u64 = 1;
    return;
  }
  g_dgram_cv.notify_one();
  t_forced_error = error == kWsaEWouldBlock ? kWsaIoIncomplete : error;
  ctx.r3.u64 = 0;
}

// (count, WSAEVENT* events, wait_all, timeout_ms, alertable)
// The runtime passes wait_all straight through as the NT wait type, where 0
// is WaitAll, so a wait for any one event (DirtySDK's receive thread) sleeps
// until every event fires. It also passes finite timeouts as absolute times.
extern "C" REX_FUNC(__imp__NetDll_WSAWaitForMultipleEvents) {
  constexpr uint32_t kWaitAll = 0, kWaitAny = 1, kUserMode = 1;
  constexpr uint32_t kStatusAlerted = 0x101;
  constexpr uint32_t kWsaWaitFailed = 0xFFFFFFFF, kErrorInvalidParameter = 87;
  const uint32_t count = ctx.r3.u32, events = ctx.r4.u32, wait_all = ctx.r5.u32,
                 timeout_ms = ctx.r6.u32, alertable = ctx.r7.u32;
  if (count == 0 || count > 64 || !events) {
    t_forced_error = kErrorInvalidParameter;
    ctx.r3.u64 = kWsaWaitFailed;
    return;
  }
  uint64_t timeout = uint64_t(-int64_t(timeout_ms) * 10000);
  uint32_t status;
  do {
    status = rex::kernel::xboxkrnl::xeNtWaitForMultipleObjectsEx(
        count, reinterpret_cast<rex::be<uint32_t>*>(base + events),
        wait_all ? kWaitAll : kWaitAny, kUserMode, alertable,
        timeout_ms == 0xFFFFFFFF ? nullptr : &timeout);
  } while (status == kStatusAlerted);
  if (status >= 0x40000000) {
    t_forced_error = kErrorInvalidParameter;
    ctx.r3.u64 = kWsaWaitFailed;
    return;
  }
  ctx.r3.u64 = status;
}

extern "C" REX_FUNC(__imp__NetDll_closesocket) {
  NBAJAM_ORIGINAL(__imp__NetDll_closesocket);
  const uint32_t socket = ctx.r4.u32;
  {
    std::lock_guard lock(g_dgram_mutex);
    g_dgram_sockets.erase(socket);
    for (auto it = g_pending_recvs.begin(); it != g_pending_recvs.end();) {
      it = it->second.socket == socket ? g_pending_recvs.erase(it) : std::next(it);
    }
  }
  SetVirtualPort(socket, 0);
  ForgetIdentityFrame(socket);
  original(ctx, base);
}

NBAJAM_SOCKET_TRACE(getsockopt)
NBAJAM_SOCKET_TRACE(setsockopt)

#ifdef _WIN32
NBAJAM_SOCKET_TRACE(select)
NBAJAM_SOCKET_TRACE(ioctlsocket)
#else
// Winsock fd_sets are a count plus a handle array and ignore nfds; passing
// them through to POSIX select checks the wrong descriptors (nfds is 1), so a
// connecting socket never reports writable. Poll the native handles instead.
extern "C" REX_FUNC(__imp__NetDll_select) {
  constexpr uint32_t kMaxSet = 64;
  const uint32_t sets[3] = {ctx.r5.u32, ctx.r6.u32, ctx.r7.u32};
  const uint32_t timeout = ctx.r8.u32;
  std::vector<pollfd> fds;
  std::vector<std::pair<uint32_t, uint32_t>> entries;  // (set index, guest socket)
  for (uint32_t s = 0; s < 3; ++s) {
    if (!sets[s]) continue;
    const uint32_t count = std::min(LoadBE32(base + sets[s]), kMaxSet);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t socket = LoadBE32(base + sets[s] + 4 + i * 4);
      NativeSocket native;
      if (!NativeHandle(socket, native)) {
        t_forced_error = 10038;  // WSAENOTSOCK
        ctx.r3.u64 = 0xFFFFFFFF;
        return;
      }
      const short events = s == 0 ? POLLIN : s == 1 ? POLLOUT : POLLPRI;
      fds.push_back({native, events, 0});
      entries.emplace_back(s, socket);
    }
  }
  int wait_ms = -1;
  if (timeout) {
    const uint64_t ms = uint64_t(LoadBE32(base + timeout)) * 1000 +
                        (LoadBE32(base + timeout + 4) + 999) / 1000;
    wait_ms = int(std::min<uint64_t>(ms, INT32_MAX));
  }
  int ready = ::poll(fds.data(), fds.size(), wait_ms);
  if (ready < 0) {
    t_forced_error = errno == EINTR ? 10004 : 10022;  // WSAEINTR / WSAEINVAL
    ctx.r3.u64 = 0xFFFFFFFF;
    return;
  }
  // A failed connect surfaces as an error: Winsock reports it in exceptfds,
  // but also flag it writable when no exceptfds was given so the caller
  // still wakes up and reads SO_ERROR.
  uint32_t counts[3] = {0, 0, 0};
  uint32_t total = 0;
  for (size_t i = 0; i < fds.size(); ++i) {
    const auto [s, socket] = entries[i];
    const short got = fds[i].revents;
    const bool failed = got & (POLLERR | POLLHUP);
    bool hit = got & fds[i].events;
    if (s == 0 && (got & POLLHUP)) hit = true;
    if (s == 1 && failed && !sets[2]) hit = true;
    if (s == 2 && failed) hit = true;
    if (!hit) continue;
    StoreBE32(base + sets[s] + 4 + counts[s] * 4, socket);
    ++counts[s];
    ++total;
  }
  for (uint32_t s = 0; s < 3; ++s) {
    if (sets[s]) StoreBE32(base + sets[s], counts[s]);
  }
  ctx.r3.u64 = total;
}

// FIONBIO's Winsock code means nothing to the POSIX ioctl, so non-blocking
// mode never took effect and recv could stall the game thread.
extern "C" REX_FUNC(__imp__NetDll_ioctlsocket) {
  NBAJAM_ORIGINAL(__imp__NetDll_ioctlsocket);
  constexpr uint32_t kFionbio = 0x8004667E;
  constexpr uint32_t kFionread = 0x4004667F;
  const uint32_t socket = ctx.r4.u32, cmd = ctx.r5.u32, argp = ctx.r6.u32;
  NativeSocket native;
  if ((cmd != kFionbio && cmd != kFionread) || !argp || !NativeHandle(socket, native)) {
    original(ctx, base);
    return;
  }
  if (cmd == kFionbio) {
    const int flags = ::fcntl(native, F_GETFL, 0);
    const bool on = LoadBE32(base + argp) != 0;
    if (flags < 0 || ::fcntl(native, F_SETFL, on ? flags | O_NONBLOCK : flags & ~O_NONBLOCK) < 0) {
      t_forced_error = 10022;
      ctx.r3.u64 = 0xFFFFFFFF;
      return;
    }
  } else {
    int pending = 0;
    if (::ioctl(native, FIONREAD, &pending) < 0) {
      t_forced_error = 10022;
      ctx.r3.u64 = 0xFFFFFFFF;
      return;
    }
    StoreBE32(base + argp, uint32_t(std::max(pending, 0)));
  }
  ctx.r3.u64 = 0;
}
#endif

extern "C" REX_FUNC(__imp__NetDll_shutdown) {
  NBAJAM_ORIGINAL(__imp__NetDll_shutdown);
  if (Online()) {
    REXLOG_INFO("[net] shutdown({:X}, {}) backtrace: {}", ctx.r4.u32, ctx.r5.u32,
                NbajamGuestBacktrace(ctx, base));
  }
  original(ctx, base);
}
NBAJAM_SOCKET_TRACE(WSARecv)

// The SDK reports a pending non-blocking connect/recv as 31; DirtySDK only
// treats WSAEWOULDBLOCK (10035) and WSA_IO_PENDING (997) as "try again" and
// closes the socket on anything else.
extern "C" REX_FUNC(__imp__NetDll_WSAGetLastError) {
  NBAJAM_ORIGINAL(__imp__NetDll_WSAGetLastError);
  constexpr uint32_t kSdkWouldBlock = 31;
  original(ctx, base);
  if (t_forced_error) {
    ctx.r3.u64 = t_forced_error;
    t_forced_error = 0;
  }
  if (ctx.r3.u32 == kSdkWouldBlock) {
    ctx.r3.u64 = kWsaEWouldBlock;
  }
  if (ctx.r3.u32 == 0 && t_socket_error != 0) {
    ctx.r3.u64 = t_socket_error;
  }
  const uint32_t error = ctx.r3.u32;
  const bool routine = error == 0 || error == kWsaEWouldBlock || error == 996 || error == 997;
  static std::atomic<uint32_t> last{0};
  if (Online() && !routine && last.exchange(error) != error) {
    REXLOG_INFO("[net] WSAGetLastError() = {}", error);
  }
}

extern "C" REX_FUNC(__imp__NetDll_socket) {
  NBAJAM_TRACE("socket");
  NBAJAM_ORIGINAL(__imp__NetDll_socket);
  const uint32_t af = ctx.r4.u32, type = ctx.r5.u32, proto = ctx.r6.u32;
  original(ctx, base);
  if (!Online()) {
    return;
  }
  const uint32_t socket = ctx.r3.u32;
  REXLOG_INFO("[net] socket(af {}, type {}, proto {}) = {:X}", af, type, proto, socket);
  NativeSocket native;
  if (type != 2 || socket == 0xFFFFFFFF || !NativeHandle(socket, native)) {
    return;
  }
  {
    std::lock_guard lock(g_dgram_mutex);
    g_dgram_sockets.insert(socket);
  }
#ifdef _WIN32
  // Otherwise an ICMP port-unreachable fails the next recvfrom.
  constexpr DWORD kSioUdpConnReset = _WSAIOW(IOC_VENDOR, 12);
  BOOL report = FALSE;
  DWORD returned = 0;
  WSAIoctl(native, kSioUdpConnReset, &report, sizeof(report), nullptr, 0, &returned, nullptr,
           nullptr);
#endif
}

//----------------------------------------------------------------------------
// Diagnostics for the LIVE flow: other XAM/XNet calls the game makes while
// connecting, and the text of any error dialog it raises.
//----------------------------------------------------------------------------

namespace {

std::string GuestWideString(const uint8_t* base, uint32_t address) {
  std::string out;
  if (!address) {
    return out;
  }
  for (const uint8_t* p = base + address; out.size() < 512; p += 2) {
    char16_t c = char16_t((p[0] << 8) | p[1]);
    if (!c) {
      break;
    }
    out.push_back(c < 0x80 ? char(c) : '?');
  }
  return out;
}

}  // namespace

namespace {

// Logs `text` for `key` only when it differs from the last text logged for it.
void LogOnChange(const char* what, uint64_t key, const std::string& text) {
  static std::mutex mutex;
  static std::unordered_map<std::string, std::string> last;
  std::lock_guard lock(mutex);
  auto& seen = last[std::string(what) + ":" + std::to_string(key)];
  if (seen != text) {
    seen = text;
    REXLOG_INFO("[net] {} {:08X}: {}", what, uint32_t(key), text);
  }
}

}  // namespace

// (user, title, text, button_count, buttons, active, flags, result, overlapped)
extern "C" REX_FUNC(__imp__XamShowMessageBoxUIEx) {
  NBAJAM_ORIGINAL(__imp__XamShowMessageBoxUIEx);
  if (Online()) {
    REXLOG_INFO("[net] XamShowMessageBoxUIEx title='{}' text='{}'",
                GuestWideString(base, ctx.r4.u32), GuestWideString(base, ctx.r5.u32));
  }
  original(ctx, base);
}

// (app id, message id, buffer, buffer size, overlapped)
extern "C" REX_FUNC(__imp__XMsgStartIORequestEx) {
  NBAJAM_ORIGINAL(__imp__XMsgStartIORequestEx);
  const uint32_t app = ctx.r3.u32, message = ctx.r4.u32;
  original(ctx, base);
  if (Online()) {
    REXLOG_INFO("[net] XMsgStartIORequestEx(app {:X}, message {:X}) = {:X}", app, message,
                ctx.r3.u32);
  }
}

// (listener, match id, DWORD* id out, ULONG_PTR* param out); logs deliveries only.
extern "C" REX_FUNC(__imp__XNotifyGetNext) {
  NBAJAM_ORIGINAL(__imp__XNotifyGetNext);
  const uint32_t id_ptr = ctx.r5.u32, param_ptr = ctx.r6.u32;
  original(ctx, base);
  if (Online() && ctx.r3.u32 && id_ptr) {
    REXLOG_INFO("[net] XNotifyGetNext delivered id {:08X} param {:08X}",
                LoadBE32(base + id_ptr), param_ptr ? LoadBE32(base + param_ptr) : 0);
  }
}
NBAJAM_TRACE_PASSTHROUGH(XamShowSigninUI)
NBAJAM_TRACE_PASSTHROUGH(XamSessionCreateHandle)
NBAJAM_TRACE_PASSTHROUGH(XamSessionRefObjByHandle)
NBAJAM_TRACE_PASSTHROUGH(XamUserAreUsersFriends)
// (title, user_index, xuid_count, xuids, ...). The SDK only has user 0's
// profile, so extra local players read its settings.
extern "C" REX_FUNC(__imp__XamUserReadProfileSettings) {
  NBAJAM_ORIGINAL(__imp__XamUserReadProfileSettings);
  NBAJAM_TRACE("XamUserReadProfileSettings");
  if (ctx.r4.u32 != 0 && ctx.r5.u32 == 0 && IsOnlineUser(ctx.r4.u32)) {
    ctx.r4.u64 = 0;
  }
  original(ctx, base);
}
NBAJAM_TRACE_PASSTHROUGH(XamUserCreateStatsEnumerator)

// Save data calls, logged every time, online or not.
#define NBAJAM_SAVE_TRACE(name)                                                         \
  extern "C" REX_FUNC(__imp__##name) {                                                   \
    NBAJAM_ORIGINAL(__imp__##name);                                                     \
    const uint32_t a[4] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32};              \
    original(ctx, base);                                                                 \
    REXLOG_INFO("[save] " #name "({:X}, {:X}, {:X}, {:X}) = {:X}", a[0], a[1], a[2], a[3], \
                ctx.r3.u32);                                                             \
  }
NBAJAM_SAVE_TRACE(XamShowDeviceSelectorUI)
NBAJAM_SAVE_TRACE(XamContentGetDeviceState)
NBAJAM_SAVE_TRACE(XamContentGetDeviceData)
NBAJAM_SAVE_TRACE(XamContentCreateEnumerator)
NBAJAM_SAVE_TRACE(XamContentCreateEx)
NBAJAM_SAVE_TRACE(XamContentClose)
NBAJAM_SAVE_TRACE(XamContentDelete)

namespace {

// XSession members by session object, from XSessionJoinLocal/JoinRemote, for the
// arbitration results below. The runtime keeps no session state.
std::mutex g_session_mutex;
std::unordered_map<uint32_t, std::vector<uint64_t>> g_session_members;
// Sessions with members, for nbajam::OnlineSessionActive (read on every frame clock check).
std::atomic<size_t> g_sessions_live{0};

constexpr uint32_t kXgiApp = 0xFB;
constexpr uint32_t kXSessionDelete = 0xB0011, kXSessionJoin = 0xB0012,
                   kXSessionArbitrationRegister = 0xB001A;

void NoteSessionJoin(const uint8_t* base, uint32_t buffer) {
  // (session, user count, XUID array or 0, user index array, private slot array)
  const uint32_t session = LoadBE32(base + buffer), count = LoadBE32(base + buffer + 4),
                 xuids = LoadBE32(base + buffer + 8), indices = LoadBE32(base + buffer + 12);
  std::lock_guard lock(g_session_mutex);
  auto& members = g_session_members[session];
  for (uint32_t i = 0; i < std::min(count, 16u); ++i) {
    const uint64_t xuid = xuids ? LoadBE64(base + xuids + 8 * i)
                                : UserXuid(LoadBE32(base + indices + 4 * i));
    if (std::find(members.begin(), members.end(), xuid) == members.end()) {
      members.push_back(xuid);
    }
  }
}

// XSessionArbitrationRegister(session, flags, nonce, duration, results size, results).
// The runtime succeeds without writing the results, and the match host waits for as many
// registrants as players (DirtySDK's XSession wrapper retries 5 times a second apart,
// then fails, and ConnApi drops every peer as the match loads). Every session member
// registers, one registrant per machine (an XUID's low 32 bits are its machine's).
void FillArbitrationResults(uint8_t* base, uint32_t buffer) {
  const uint32_t session = LoadBE32(base + buffer), size = LoadBE32(base + buffer + 20),
                 results = LoadBE32(base + buffer + 24);
  if (!results || size < 8) {
    return;
  }
  std::vector<std::pair<uint64_t, std::vector<uint64_t>>> machines;
  {
    std::lock_guard lock(g_session_mutex);
    for (const uint64_t xuid : g_session_members[session]) {
      const uint64_t machine = 0xFA00000000000000ull | (xuid & 0xFFFFFFFFull);
      auto it = std::find_if(machines.begin(), machines.end(),
                             [&](const auto& m) { return m.first == machine; });
      (it == machines.end() ? machines.emplace_back(machine, std::vector<uint64_t>{}).second
                            : it->second)
          .push_back(xuid);
    }
  }
  // XSESSION_REGISTRATION_RESULTS { DWORD count; XSESSION_REGISTRANT* registrants; }, then
  // XSESSION_REGISTRANT { u64 machine; DWORD trustworthiness; DWORD users; XUID* xuids; }
  // (24 bytes with padding), then the XUIDs.
  const uint32_t registrants = results + 8;
  uint32_t xuids = registrants + 24 * uint32_t(machines.size());
  size_t total = 0;
  for (const auto& m : machines) total += m.second.size();
  if (8 + 24 * machines.size() + 8 * total > size) {
    REXLOG_WARN("[net] arbitration results don't fit ({} bytes)", size);
    return;
  }
  StoreBE32(base + results, uint32_t(machines.size()));
  StoreBE32(base + results + 4, registrants);
  for (size_t i = 0; i < machines.size(); ++i) {
    uint8_t* r = base + registrants + 24 * i;
    std::memset(r, 0, 24);
    StoreBE64(r, machines[i].first);
    StoreBE32(r + 8, 1);
    StoreBE32(r + 12, uint32_t(machines[i].second.size()));
    StoreBE32(r + 16, xuids);
    for (const uint64_t xuid : machines[i].second) {
      StoreBE64(base + xuids, xuid);
      xuids += 8;
    }
  }
  REXLOG_INFO("[net] XSessionArbitrationRegister({:08X}): {} registrants, {} players", session,
              machines.size(), total);
}

}  // namespace

// (app, message, overlapped, buffer, size). Save data calls are logged; with --online,
// XSession calls are tracked to answer arbitration (see FillArbitrationResults).
extern "C" REX_FUNC(__imp__XMsgStartIORequest) {
  NBAJAM_ORIGINAL(__imp__XMsgStartIORequest);
  const uint32_t a[4] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32};
  const uint32_t app = a[0], message = a[1], buffer = a[3];
  if (Online() && app == kXgiApp && buffer &&
      (message == kXSessionJoin || message == kXSessionDelete)) {
    if (message == kXSessionJoin) {
      NoteSessionJoin(base, buffer);
    }
    std::lock_guard lock(g_session_mutex);
    if (message == kXSessionDelete) {
      g_session_members.erase(LoadBE32(base + buffer));
    }
    const size_t live = g_session_members.size();
    if (g_sessions_live.exchange(live) != live) {
      REXLOG_INFO("[net] {} XSession(s) with members", live);
    }
  }
  original(ctx, base);
  if (Online() && app == kXgiApp && buffer && message == kXSessionArbitrationRegister) {
    FillArbitrationResults(base, buffer);
  }
  REXLOG_INFO("[save] XMsgStartIORequest({:X}, {:X}, {:X}, {:X}) = {:X}", a[0], a[1], a[2],
              a[3], ctx.r3.u32);
}
// The title ID the LIVE logon is for. The SDK's is a stub that returns its first argument.
extern "C" REX_FUNC(__imp__XNetLogonGetTitleID) {
  NBAJAM_TRACE("XNetLogonGetTitleID");
  ctx.r3.u64 = 0x584111EC;  // NBA JAM: On Fire Edition
}

// (ULONGLONG* machine_id). Xbox machine IDs start with FA; the rest follows the XUID, so
// copies on one PC differ. The SDK's is a stub that fails.
extern "C" REX_FUNC(__imp__XNetLogonGetMachineID) {
  NBAJAM_TRACE("XNetLogonGetMachineID");
  if (ctx.r3.u32) {
    StoreBE64(base + ctx.r3.u32, 0xFA00000000000000ull | (State().xuid & 0xFFFFFFFFull));
  }
  ctx.r3.u64 = 0;
}
NBAJAM_TRACE_PASSTHROUGH(NetDll_XNetStartup)
NBAJAM_TRACE_PASSTHROUGH(NetDll_WSAStartup)
NBAJAM_TRACE_PASSTHROUGH(NetDll_XNetQosListen)

// (caller, cxna, XNADDR* apxna[], XNKID* apxnkid[], XNKEY* apxnkey[], cina,
//  IN_ADDR aina[], DWORD adwServiceId[], cProbes, dwBitsPerSec, dwFlags,
//  WSAEVENT, XNQOS** out): QoS probes of other consoles (cxna) and servers
// (cina). The SDK's is a stub that never completes, and the lobby waits on
// it, so every target is reported as reached with a good connection.
extern "C" REX_FUNC(__imp__NetDll_XNetQosLookup) {
  NBAJAM_TRACE("XNetQosLookup");
  NBAJAM_ORIGINAL(__imp__NetDll_XNetQosLookup);
  if (!Online()) {
    return original(ctx, base);
  }
  const auto stack_arg = [&](int arg) {
    return LoadBE32(base + ctx.r1.u32 + 0x54 + (arg - 8) * 8);
  };
  const uint32_t targets = ctx.r4.u32 + ctx.r8.u32;
  const uint32_t event = stack_arg(11), out = stack_arg(12);
  REXLOG_INFO("[net] XNetQosLookup({} consoles, {} servers)", ctx.r4.u32, ctx.r8.u32);
  if (out) {
    const uint32_t entries = std::max<uint32_t>(targets, 1);
    const uint32_t size = uint32_t(offsetof(XnQos, info) + sizeof(XnQosInfo) * entries);
    const uint32_t guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(size);
    std::memset(base + guest, 0, size);
    auto* qos = reinterpret_cast<XnQos*>(base + guest);
    StoreBE32(qos->count, targets);
    for (uint32_t i = 0; i < targets; ++i) {
      XnQosInfo& info = qos->info[i];
      info.flags = kQosInfoContacted;
      StoreBE16(info.probes_xmit, 4);
      StoreBE16(info.probes_recv, 4);
      StoreBE16(info.rtt_min, 20);
      StoreBE16(info.rtt_med, 25);
      StoreBE32(info.up_bps, 10'000'000);
      StoreBE32(info.down_bps, 50'000'000);
    }
    StoreBE32(base + out, guest);
  }
  SignalEvent(event);
  ctx.r3.u64 = 0;
}

namespace nbajam {

void StartOnline() {
  if (Online()) {
    CompatFuture();  // hashing the build and mod takes a moment; start it before the tunnel
  }
}

void SetOnlineDataFolder(const std::filesystem::path& folder) {
  g_online_data_folder = folder;
}

bool OnlineSessionActive() {
  return g_sessions_live.load(std::memory_order_relaxed) != 0;
}

void SendLockstepHash(uint32_t match, uint32_t frame, uint64_t hash) {
  if (!TunnelActive()) {
    return;
  }
  auto packet = TunnelPacket(kTunnelHash, 20);
  PutLE32(packet, g_tunnel.vip.load());
  PutLE32(packet, match);
  PutLE32(packet, frame);
  PutLE32(packet, uint32_t(hash));
  PutLE32(packet, uint32_t(hash >> 32));
  TunnelSend(packet);
}

}  // namespace nbajam
