// Discord Rich Presence: see nbajam_discord.h.
//
// The pipe protocol (the one Discord's own discord-rpc library used): every message is an
// opcode and a length, both 32-bit little-endian, then that many bytes of JSON. Opcode 0 is the
// handshake ({"v":1,"client_id":...}, answered by a READY event), 1 a command or its reply,
// 2 Discord closing the connection (with a code and a message), 3 and 4 ping and pong.
// SET_ACTIVITY carries this process's id and the activity; Discord takes about 5 a 20 seconds,
// so changes go out at most once every 4 seconds, the latest one winning.

#include "nbajam_discord.h"
#include "nbajam_mods.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

REXCVAR_DEFINE_BOOL(discord_presence, true, "nbajam/Game",
                    "Show what you're playing on your Discord profile (Discord Rich Presence) "
                    "while the Discord app runs on this PC");

namespace nbajam {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr std::string_view kClientId = "1579921350276022374";  // the NBA Jam OFE+ application
constexpr std::string_view kProjectUrl = "https://github.com/DockingOnly/nbajam-ofe-plus";
constexpr auto kSendInterval = 4s;    // at most one SET_ACTIVITY this often
constexpr auto kRetryInterval = 15s;  // looking for Discord again
constexpr auto kInPlay = 2s;          // the screen empty this long after a loading screen

int64_t UnixMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// --- What the player is doing, from the screens -------------------------------------------------

enum class Mode { kNone, kJamNow, kRoadTrip, kOnline, kTutorial };
enum class Phase { kBoot, kMenus, kSetup, kLoading, kMatch, kPostMatch };

struct Tracker {
  Mode mode = Mode::kNone;
  Phase phase = Phase::kBoot;
  Phase before_loading = Phase::kBoot;  // shown while a loading screen is up
  std::string menu = "In the menus";    // the menus' line with no mode
  bool paused = false;
  bool halftime = false;
  bool screen_empty = true;
  Clock::time_point screen_since = Clock::now();
  int64_t match_start_ms = 0;
};

std::mutex g_mutex;
std::condition_variable g_wake;
Tracker g_tracker;
bool g_changed = false;

bool StartsWith(std::string_view s, std::string_view prefix) {
  return s.substr(0, prefix.size()) == prefix;
}

// Online play (--online): the Online Arena's lobby is the Online Arena. Without it the lobby is
// only passed through. Read by name, so this builds and runs without the online code.
bool OnlinePlay() {
  const std::string value = rex::cvar::GetFlagByName("online");
  return value == "true" || value == "1";
}

void EnterMatch(Tracker& t, int64_t start_ms) {
  t.phase = Phase::kMatch;
  t.paused = false;
  t.halftime = false;
  t.match_start_ms = start_ms;
}

void OnScreen(Tracker& t, const std::string& screen) {
  t.screen_empty = screen.empty();
  t.screen_since = Clock::now();
  if (screen.empty()) {
    return;  // between screens, or in play: see Tick
  }
  std::string s(screen);
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

  if (StartsWith(s, "bootflow/")) {
    t.phase = Phase::kBoot;
    t.mode = Mode::kNone;
  } else if (s == "menus/mainmenu") {
    t.phase = Phase::kMenus;
    t.mode = Mode::kNone;
    t.menu = "In the menus";
  } else if (s == "roadtripcampaign/roadtriphub") {
    t.phase = Phase::kMenus;
    t.mode = Mode::kRoadTrip;
  } else if (s == "online/lobby/onlinelobby") {
    if (OnlinePlay()) {
      t.phase = Phase::kMenus;
      t.mode = Mode::kOnline;
    }
  } else if (StartsWith(s, "gamesetup/") || StartsWith(s, "playnow/")) {
    // Side and team select: JAM NOW's setup, or the next Road Trip or Online Arena match.
    t.phase = Phase::kSetup;
    if (t.mode == Mode::kNone || t.mode == Mode::kTutorial) {
      t.mode = Mode::kJamNow;
    }
  } else if (s == "extras/gamesettings") {
    // Also part of JAM NOW's setup and the pause menu, which it leaves as they are.
    if (t.phase == Phase::kMenus && t.mode == Mode::kNone) {
      t.menu = "In the settings";
    }
  } else if (s == "extras/howtoplay") {
    t.phase = Phase::kMenus;
    t.mode = Mode::kTutorial;
  } else if (s == "extras/store") {
    if (t.phase == Phase::kMenus && t.mode == Mode::kNone) {
      t.menu = "In the JAM Central store";
    }
  } else if (s == "jamprofile/jamprofile" || s == "extras/jamchallenges") {
    if (t.phase == Phase::kMatch) {
      t.paused = true;  // from the pause menu
    } else if (t.phase == Phase::kMenus && t.mode == Mode::kNone) {
      t.menu = "Checking JAM challenges";
    }
  } else if (s == "loading/loading") {
    if (t.phase != Phase::kLoading) {
      t.before_loading = t.phase;
      t.phase = Phase::kLoading;
    }
  } else if (s == "menus/pausemenu") {
    if (t.phase == Phase::kLoading) {
      EnterMatch(t, UnixMs());
    }
    if (t.phase == Phase::kMatch) {
      t.paused = true;
    }
  } else if (s == "ingame/halftimestats") {
    if (t.phase == Phase::kLoading) {
      EnterMatch(t, UnixMs());
    }
    if (t.phase == Phase::kMatch) {
      t.halftime = true;
    }
  } else if (StartsWith(s, "ingame/tutorial/")) {
    if (t.phase != Phase::kMatch) {
      EnterMatch(t, UnixMs());
    }
    t.mode = Mode::kTutorial;
  } else if (s == "ingame/matchrewards" || s == "ingame/gamestats" || s == "menus/endofgamemenu") {
    t.phase = Phase::kPostMatch;
    t.paused = false;
    t.halftime = false;
  } else if (t.phase == Phase::kMenus && t.mode == Mode::kNone) {
    t.menu = "In the menus";  // the other extras, profiles
  }
}

// What screens alone don't say: play starts when the screen stays empty after a loading screen
// (leaving a match loads into a menu screen at once), and play goes on when the pause menu or
// halftime leaves nothing behind.
void Tick(Tracker& t) {
  if (!t.screen_empty) {
    return;
  }
  const auto empty_for = Clock::now() - t.screen_since;
  if (t.phase == Phase::kLoading && empty_for >= kInPlay) {
    EnterMatch(t, UnixMs() - std::chrono::duration_cast<std::chrono::milliseconds>(empty_for).count());
  } else if (t.phase == Phase::kMatch && (t.paused || t.halftime) && empty_for >= 1s) {
    t.paused = false;
    t.halftime = false;
  }
}

// --- The activity -------------------------------------------------------------------------------

struct Presence {
  std::string details;
  std::string state;
  std::string small_image;
  std::string small_text;
  int64_t start_ms = 0;
};

std::string ModeName(Mode mode) {
  switch (mode) {
    case Mode::kJamNow:
      return "JAM NOW";
    case Mode::kRoadTrip:
      return "Road Trip";
    case Mode::kOnline:
      return "Online Arena";
    case Mode::kTutorial:
      return "How to Play";
    case Mode::kNone:
      break;
  }
  return {};
}

Presence Compose(const Tracker& t, int64_t session_start_ms) {
  Presence p;
  const Phase phase = t.phase == Phase::kLoading ? t.before_loading : t.phase;
  const std::string mode = ModeName(t.mode);
  const auto line = [&](std::string_view with_mode, std::string_view alone) {
    return mode.empty() ? std::string(alone) : mode + ": " + std::string(with_mode);
  };
  switch (phase) {
    case Phase::kBoot:
      p.details = "At the title screen";
      break;
    case Phase::kMenus:
      switch (t.mode) {
        case Mode::kRoadTrip:
          p.details = "Road Trip: choosing a challenge";
          break;
        case Mode::kOnline:
          p.details = "Online Arena: in the lobby";
          break;
        case Mode::kTutorial:
          p.details = "How to Play: choosing a lesson";
          break;
        default:
          p.details = t.menu;
          break;
      }
      break;
    case Phase::kSetup:
      p.details = line("choosing teams", "Choosing teams");
      break;
    case Phase::kLoading:
    case Phase::kMatch:
      if (t.mode == Mode::kTutorial) {
        p.details = "How to Play: in a lesson";
      } else if (t.paused) {
        p.details = line("paused", "Paused");
      } else if (t.halftime) {
        p.details = line("halftime", "Halftime");
      } else {
        p.details = line("in a match", "In a match");
      }
      break;
    case Phase::kPostMatch:
      p.details = line("match over", "Match over");
      break;
  }
  p.start_ms = phase == Phase::kMatch ? t.match_start_ms : session_start_ms;

  // A mod is credited with its author, as in the window title.
  const ModInfo* mod = ActiveMod();
  if (mod) {
    p.state = ModCredit(*mod);
  }
  if (t.mode == Mode::kOnline) {
    p.small_image = "online";
    p.small_text = "Online Arena";
  } else if (t.mode == Mode::kRoadTrip) {
    p.small_image = "roadtrip";
    p.small_text = "Road Trip";
  } else if (mod) {
    p.small_image = "mod";
    p.small_text = "Mod: " + p.state;
  }
  return p;
}

// Discord's limit is 128 characters a field; cut on a UTF-8 character's start.
std::string Clip(std::string s, size_t max_chars = 128) {
  size_t chars = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
      if (chars == max_chars) {
        s.resize(i);
        break;
      }
      ++chars;
    }
  }
  return s;
}

std::string Quote(std::string_view s) {
  std::string out = "\"";
  for (const unsigned char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      default:
        if (c < 0x20) {
          char escaped[8];
          std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
          out += escaped;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out + "\"";
}

std::string ActivityJson(const Presence& p) {
  std::string j = "{\"details\":" + Quote(Clip(p.details));
  if (!p.state.empty()) {
    j += ",\"state\":" + Quote(Clip(p.state));
  }
  j += ",\"timestamps\":{\"start\":" + std::to_string(p.start_ms) + "}";
  j += ",\"assets\":{\"large_image\":\"logo\",\"large_text\":\"NBA Jam OFE+\"";
  if (!p.small_image.empty()) {
    j += ",\"small_image\":" + Quote(p.small_image) + ",\"small_text\":" + Quote(Clip(p.small_text));
  }
  j += "},\"buttons\":[{\"label\":\"Get NBA Jam OFE+\",\"url\":" + Quote(kProjectUrl) + "}]}";
  return j;
}

// A string member of a reply, for the log: "message" of an error.
std::string StringField(const std::string& json, std::string_view key) {
  const std::string tag = "\"" + std::string(key) + "\":\"";
  const size_t start = json.find(tag);
  if (start == std::string::npos) {
    return {};
  }
  std::string out;
  for (size_t i = start + tag.size(); i < json.size() && json[i] != '"'; ++i) {
    if (json[i] == '\\' && i + 1 < json.size()) {
      ++i;
    }
    out += json[i];
  }
  return out;
}

// --- The pipe -----------------------------------------------------------------------------------

#ifdef _WIN32

class DiscordPipe {
 public:
  enum class Got { kNothing, kMessage, kBroken };

  ~DiscordPipe() { Close(); }

  // Discord serves the first free of discord-ipc-0 to -9.
  bool Open() {
    for (int i = 0; i < 10; ++i) {
      const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
      HANDLE handle = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
      if (handle != INVALID_HANDLE_VALUE) {
        handle_ = handle;
        return true;
      }
    }
    return false;
  }

  bool IsOpen() const { return handle_ != INVALID_HANDLE_VALUE; }

  void Close() {
    if (IsOpen()) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

  bool Send(uint32_t opcode, std::string_view json) {
    std::string message(8 + json.size(), '\0');
    const uint32_t header[2] = {opcode, static_cast<uint32_t>(json.size())};
    std::memcpy(message.data(), header, sizeof(header));
    std::memcpy(message.data() + 8, json.data(), json.size());
    DWORD written = 0;
    return WriteFile(handle_, message.data(), static_cast<DWORD>(message.size()), &written,
                     nullptr) &&
           written == message.size();
  }

  // One message, if a whole header is waiting (the rest follows it at once).
  Got Receive(uint32_t& opcode, std::string& json) {
    DWORD waiting = 0;
    if (!PeekNamedPipe(handle_, nullptr, 0, nullptr, &waiting, nullptr)) {
      return Got::kBroken;
    }
    if (waiting < 8) {
      return Got::kNothing;
    }
    uint32_t header[2];
    if (!ReadAll(header, sizeof(header)) || header[1] > 64 * 1024) {
      return Got::kBroken;
    }
    json.assign(header[1], '\0');
    if (header[1] && !ReadAll(json.data(), header[1])) {
      return Got::kBroken;
    }
    opcode = header[0];
    return Got::kMessage;
  }

 private:
  bool ReadAll(void* out, DWORD size) {
    auto* bytes = static_cast<uint8_t*>(out);
    while (size) {
      DWORD got = 0;
      if (!ReadFile(handle_, bytes, size, &got, nullptr) || got == 0) {
        return false;
      }
      bytes += got;
      size -= got;
    }
    return true;
  }

  HANDLE handle_ = INVALID_HANDLE_VALUE;
};

void PresenceThread() {
  SetThreadDescription(GetCurrentThread(), L"Discord presence");
  const int64_t session_start_ms = UnixMs();
  const std::string pid = std::to_string(GetCurrentProcessId());
  DiscordPipe pipe;
  bool ready = false;
  bool said_not_running = false;
  Clock::time_point next_try = Clock::now();
  Clock::time_point handshake_at{};
  Clock::time_point sent_at{};
  std::string sent;  // the activity Discord has
  std::string last_error;
  uint64_t nonce = 0;

  const auto drop = [&](std::string_view why) {
    if (pipe.IsOpen()) {
      REXLOG_INFO("discord: {}", why);
    }
    pipe.Close();
    ready = false;
    sent.clear();
  };

  for (;;) {
    Tracker tracker;
    {
      std::unique_lock lock(g_mutex);
      g_wake.wait_for(lock, 250ms, [] { return g_changed; });
      g_changed = false;
      Tick(g_tracker);
      tracker = g_tracker;
    }
    const auto now = Clock::now();

    if (!REXCVAR_GET(discord_presence)) {
      drop("presence off (discord_presence = false)");
      next_try = now;
      continue;
    }

    if (!pipe.IsOpen()) {
      if (now < next_try) {
        continue;
      }
      next_try = now + kRetryInterval;
      if (!pipe.Open()) {
        if (!said_not_running) {
          REXLOG_INFO("discord: Discord isn't running; the presence starts when it does");
          said_not_running = true;
        }
        continue;
      }
      said_not_running = false;
      handshake_at = now;
      if (!pipe.Send(0, "{\"v\":1,\"client_id\":" + Quote(kClientId) + "}")) {
        drop("the handshake didn't go through");
        continue;
      }
    }

    for (;;) {
      uint32_t opcode = 0;
      std::string message;
      const auto got = pipe.Receive(opcode, message);
      if (got == DiscordPipe::Got::kNothing) {
        break;
      }
      if (got == DiscordPipe::Got::kBroken) {
        drop("Discord closed the connection");
        break;
      }
      if (opcode == 3) {
        pipe.Send(4, message);  // ping
      } else if (opcode == 2) {
        REXLOG_WARN("discord: Discord ended the connection: {}", StringField(message, "message"));
        pipe.Close();
        ready = false;
        sent.clear();
        break;
      } else if (opcode == 1 && message.find("\"evt\":\"READY\"") != std::string::npos) {
        REXLOG_INFO("discord: connected; showing what you're playing");
        ready = true;
      } else if (opcode == 1 && message.find("\"evt\":\"ERROR\"") != std::string::npos) {
        const std::string error = StringField(message, "message");
        if (error != last_error) {
          REXLOG_WARN("discord: Discord refused the presence: {}", error);
          last_error = error;
        }
      }
    }
    if (!pipe.IsOpen()) {
      continue;
    }
    if (!ready) {
      if (now - handshake_at > 10s) {
        drop("no answer from Discord");
      }
      continue;
    }

    const Presence presence = Compose(tracker, session_start_ms);
    const std::string activity = ActivityJson(presence);
    if (activity == sent || now - sent_at < kSendInterval) {
      continue;
    }
    const std::string command = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + pid +
                                ",\"activity\":" + activity + "},\"nonce\":\"" +
                                std::to_string(++nonce) + "\"}";
    if (!pipe.Send(1, command)) {
      drop("Discord closed the connection");
      continue;
    }
    sent = activity;
    sent_at = now;
    REXLOG_INFO("discord: {}{}{}", presence.details, presence.state.empty() ? "" : " / ",
                presence.state);
  }
}

#endif  // _WIN32

}  // namespace

void StartDiscordPresence() {
#ifdef _WIN32
  std::thread(PresenceThread).detach();
#endif
}

void NoteScreenForPresence(const std::string& screen) {
  {
    std::lock_guard lock(g_mutex);
    OnScreen(g_tracker, screen);
    g_changed = true;
  }
  g_wake.notify_one();
}

}  // namespace nbajam
