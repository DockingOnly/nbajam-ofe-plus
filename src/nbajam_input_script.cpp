// Scripted input: see nbajam_input_script.h.

#include "nbajam_input_script.h"
#include "nbajam_screens.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/device_assignment.h>
#include <rex/input/input_driver.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>

#include <dock/dock_input.h>

REXCVAR_DEFINE_STRING(input_script, "", "NBAJam/Testing",
                      "Scripted input file to run at boot (see nbajam_input_script.h)");
REXCVAR_DEFINE_BOOL(input_inbox, false, "NBAJam/Testing",
                    "Run scripted input commands written to input_inbox.txt next to the exe");

namespace nbajam {
namespace {

// The SDK's X_* types and the macros that use them are unqualified.
using namespace rex;
using namespace rex::input;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kPlayers = rex::input::kMaxGuestUsers;
constexpr int kScreenSettleMs = 500;  // after waitscreen finds its screen
constexpr uint64_t kDeviceBase = 0x53435200;  // "SCR\0"
// The input system keeps the highest packet number when devices share a player,
// so start well above any real pad's for the game to see our changes.
constexpr uint32_t kFirstPacket = 0x40000000;

DeviceId DeviceFor(uint32_t player) { return static_cast<DeviceId>(kDeviceBase + player); }

bool PlayerFor(DeviceId id, uint32_t* player) {
  const auto value = static_cast<uint64_t>(id);
  if (value < kDeviceBase || value >= kDeviceBase + kPlayers) {
    return false;
  }
  *player = static_cast<uint32_t>(value - kDeviceBase);
  return true;
}

struct Pad {
  bool used = false;
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
  uint32_t packet = kFirstPacket;
  uint64_t polls = 0;
  uint16_t rumble_left = 0, rumble_right = 0;
  // Button events for XamInputGetKeystrokeEx, which the front end reads.
  std::deque<X_INPUT_KEYSTROKE> keystrokes;
};

// Pad virtual keys (VK_PAD_*), as ui::VirtualKey numbers them.
constexpr std::pair<uint16_t, uint16_t> kButtonKeys[] = {
    {X_INPUT_GAMEPAD_A, 0x5800},
    {X_INPUT_GAMEPAD_B, 0x5801},
    {X_INPUT_GAMEPAD_X, 0x5802},
    {X_INPUT_GAMEPAD_Y, 0x5803},
    {X_INPUT_GAMEPAD_RIGHT_SHOULDER, 0x5804},
    {X_INPUT_GAMEPAD_LEFT_SHOULDER, 0x5805},
    {X_INPUT_GAMEPAD_DPAD_UP, 0x5810},
    {X_INPUT_GAMEPAD_DPAD_DOWN, 0x5811},
    {X_INPUT_GAMEPAD_DPAD_LEFT, 0x5812},
    {X_INPUT_GAMEPAD_DPAD_RIGHT, 0x5813},
    {X_INPUT_GAMEPAD_START, 0x5814},
    {X_INPUT_GAMEPAD_BACK, 0x5815},
    {X_INPUT_GAMEPAD_LEFT_THUMB, 0x5816},
    {X_INPUT_GAMEPAD_RIGHT_THUMB, 0x5817},
};
constexpr uint16_t kLeftTriggerKey = 0x5806;
constexpr uint16_t kRightTriggerKey = 0x5807;
constexpr uint16_t kLeftStickKeys = 0x5820;   // up, down, right, left, then diagonals
constexpr uint16_t kRightStickKeys = 0x5830;

// The VK_PAD direction key a stick is held in, or 0 when centred.
uint16_t StickKey(uint16_t base, int16_t x, int16_t y) {
  constexpr int kThreshold = 16384;
  const bool up = y > kThreshold, down = y < -kThreshold;
  const bool right = x > kThreshold, left = x < -kThreshold;
  if (up && left) return base + 4;
  if (up && right) return base + 5;
  if (down && right) return base + 6;
  if (down && left) return base + 7;
  if (up) return base + 0;
  if (down) return base + 1;
  if (right) return base + 2;
  if (left) return base + 3;
  return 0;
}

void QueueKey(Pad& p, uint16_t key, bool down) {
  if (!key) {
    return;
  }
  X_INPUT_KEYSTROKE ks = {};
  ks.virtual_key = key;
  ks.flags = down ? X_INPUT_KEYSTROKE_KEYDOWN : X_INPUT_KEYSTROKE_KEYUP;
  // Screens that only read pad state never drain the queue; keep the latest.
  if (p.keystrokes.size() >= 64) {
    p.keystrokes.pop_front();
  }
  p.keystrokes.push_back(ks);
}

// Key events for everything that changed between two pad states.
void QueueKeyChanges(const Pad& before, Pad& after) {
  for (const auto& [bit, key] : kButtonKeys) {
    const bool was = before.buttons & bit, is = after.buttons & bit;
    if (was != is) {
      QueueKey(after, key, is);
    }
  }
  constexpr uint8_t kTriggerThreshold = 128;
  if ((before.left_trigger >= kTriggerThreshold) != (after.left_trigger >= kTriggerThreshold)) {
    QueueKey(after, kLeftTriggerKey, after.left_trigger >= kTriggerThreshold);
  }
  if ((before.right_trigger >= kTriggerThreshold) != (after.right_trigger >= kTriggerThreshold)) {
    QueueKey(after, kRightTriggerKey, after.right_trigger >= kTriggerThreshold);
  }
  for (auto [base, bx, by, ax, ay] :
       {std::tuple{kLeftStickKeys, before.lx, before.ly, after.lx, after.ly},
        std::tuple{kRightStickKeys, before.rx, before.ry, after.rx, after.ry}}) {
    const uint16_t was = StickKey(base, bx, by), is = StickKey(base, ax, ay);
    if (was != is) {
      QueueKey(after, was, false);
      QueueKey(after, is, true);
    }
  }
}

// Shared by the driver (read on guest threads) and the runner thread.
struct Pads {
  std::mutex mutex;
  std::array<Pad, kPlayers> pad;
};

class ScriptInputDriver final : public rex::input::InputDriver {
 public:
  explicit ScriptInputDriver(std::shared_ptr<Pads> pads)
      : InputDriver(nullptr, 0), pads_(std::move(pads)) {}

  X_STATUS Setup() override { return X_STATUS_SUCCESS; }

  void EnumerateDevices(std::vector<DeviceInfo>& out) override {
    std::lock_guard lock(pads_->mutex);
    for (uint32_t i = 0; i < kPlayers; i++) {
      if (!pads_->pad[i].used) {
        continue;
      }
      DeviceInfo info;
      info.id = DeviceFor(i);
      info.name = "Script P" + std::to_string(i + 1);
      // Synthetic: takes no ordinal, so real pads keep theirs. ScriptAssignment
      // routes it to its own player.
      info.synthetic = true;
      out.push_back(info);
    }
  }

  X_RESULT GetDeviceState(DeviceId id, X_INPUT_STATE* out_state) override {
    uint32_t i;
    if (!PlayerFor(id, &i)) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    std::lock_guard lock(pads_->mutex);
    Pad& p = pads_->pad[i];
    if (!p.used) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    p.polls++;
    if (out_state) {
      std::memset(out_state, 0, sizeof(*out_state));
      out_state->packet_number = p.packet;
      out_state->gamepad.buttons = p.buttons;
      out_state->gamepad.left_trigger = p.left_trigger;
      out_state->gamepad.right_trigger = p.right_trigger;
      out_state->gamepad.thumb_lx = p.lx;
      out_state->gamepad.thumb_ly = p.ly;
      out_state->gamepad.thumb_rx = p.rx;
      out_state->gamepad.thumb_ry = p.ry;
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t /*flags*/,
                                 X_INPUT_CAPABILITIES* out_caps) override {
    uint32_t i;
    if (!PlayerFor(id, &i)) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    if (out_caps) {
      std::memset(out_caps, 0, sizeof(*out_caps));
      out_caps->type = 0x01;      // gamepad
      out_caps->sub_type = 0x01;  // standard controller
      out_caps->gamepad.buttons = 0xFFFF;
      out_caps->gamepad.left_trigger = 0xFF;
      out_caps->gamepad.right_trigger = 0xFF;
      out_caps->gamepad.thumb_lx = static_cast<int16_t>(0x7FFF);
      out_caps->gamepad.thumb_ly = static_cast<int16_t>(0x7FFF);
      out_caps->gamepad.thumb_rx = static_cast<int16_t>(0x7FFF);
      out_caps->gamepad.thumb_ry = static_cast<int16_t>(0x7FFF);
      out_caps->vibration.left_motor_speed = 0xFFFF;
      out_caps->vibration.right_motor_speed = 0xFFFF;
    }
    return X_ERROR_SUCCESS;
  }

  // Kept and logged on change, so tests can see the game ask for rumble.
  X_RESULT SetDeviceVibration(DeviceId id, X_INPUT_VIBRATION* vibration) override {
    uint32_t i;
    if (!PlayerFor(id, &i)) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    if (vibration) {
      const uint16_t left = vibration->left_motor_speed;
      const uint16_t right = vibration->right_motor_speed;
      std::lock_guard lock(pads_->mutex);
      Pad& p = pads_->pad[i];
      if (left != p.rumble_left || right != p.rumble_right) {
        p.rumble_left = left;
        p.rumble_right = right;
        REXLOG_DEBUG("input script: player {} rumble {:04X} {:04X}", i + 1, left, right);
      }
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT GetDeviceKeystroke(DeviceId id, uint32_t /*flags*/,
                              X_INPUT_KEYSTROKE* out_keystroke) override {
    uint32_t i;
    if (!PlayerFor(id, &i)) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    std::lock_guard lock(pads_->mutex);
    Pad& p = pads_->pad[i];
    if (!p.used) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    if (p.keystrokes.empty()) {
      return X_ERROR_EMPTY;
    }
    if (out_keystroke) {
      *out_keystroke = p.keystrokes.front();  // InputSystem stamps the user
    }
    p.keystrokes.pop_front();
    return X_ERROR_SUCCESS;
  }

 private:
  std::shared_ptr<Pads> pads_;
};

// The runtime's slot assignment for every other device; each scripted controller
// goes to its own player.
class ScriptAssignment final : public rex::input::DeviceAssignment {
 public:
  void OnDevicesChanged(const std::vector<DeviceInfo>& devices) override {
    std::vector<DeviceInfo> others;
    for (auto& users : script_) {
      users.clear();
    }
    for (const auto& device : devices) {
      uint32_t i;
      if (PlayerFor(device.id, &i)) {
        script_[i].push_back(device.id);
      } else {
        others.push_back(device);
      }
    }
    slots_.OnDevicesChanged(others);
  }

  void DevicesForUser(uint32_t user_index, std::vector<DeviceId>& out) const override {
    slots_.DevicesForUser(user_index, out);
    if (user_index < kPlayers) {
      out.insert(out.end(), script_[user_index].begin(), script_[user_index].end());
    }
  }

 private:
  rex::input::SlotAssignment slots_;
  std::array<std::vector<DeviceId>, kPlayers> script_;
};

int ProcessId() {
#ifdef _WIN32
  return _getpid();
#else
  return getpid();
#endif
}

std::string Lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

uint16_t ButtonBit(const std::string& name) {
  static const std::pair<const char*, uint16_t> kButtons[] = {
      {"a", X_INPUT_GAMEPAD_A},
      {"b", X_INPUT_GAMEPAD_B},
      {"x", X_INPUT_GAMEPAD_X},
      {"y", X_INPUT_GAMEPAD_Y},
      {"start", X_INPUT_GAMEPAD_START},
      {"back", X_INPUT_GAMEPAD_BACK},
      {"lb", X_INPUT_GAMEPAD_LEFT_SHOULDER},
      {"rb", X_INPUT_GAMEPAD_RIGHT_SHOULDER},
      {"ls", X_INPUT_GAMEPAD_LEFT_THUMB},
      {"rs", X_INPUT_GAMEPAD_RIGHT_THUMB},
      {"up", X_INPUT_GAMEPAD_DPAD_UP},
      {"down", X_INPUT_GAMEPAD_DPAD_DOWN},
      {"left", X_INPUT_GAMEPAD_DPAD_LEFT},
      {"right", X_INPUT_GAMEPAD_DPAD_RIGHT},
      {"guide", X_INPUT_GAMEPAD_GUIDE},
  };
  for (const auto& [n, bit] : kButtons) {
    if (name == n) {
      return bit;
    }
  }
  return 0;
}

bool ParseNumber(const std::string& s, double* out) {
  try {
    size_t used = 0;
    *out = std::stod(s, &used);
    return used == s.size();
  } catch (...) {
    return false;
  }
}

class Runner {
 public:
  Runner(std::shared_ptr<Pads> pads, std::filesystem::path folder)
      : pads_(std::move(pads)),
        inbox_(folder / "input_inbox.txt"),
        status_(folder / "input_status.txt") {}

  void Queue(std::vector<std::string> lines, std::string source) {
    std::lock_guard lock(queue_mutex_);
    batches_.push_back({std::move(lines), std::move(source)});
    queued_++;
  }

  void Run(bool watch_inbox) {
    if (watch_inbox) {
      std::error_code ec;
      std::filesystem::remove(inbox_, ec);
      WriteStatus("idle");
      REXLOG_INFO("input script: watching {}", inbox_.string());
    }
    for (;;) {
      Batch batch;
      bool have = false;
      {
        std::lock_guard lock(queue_mutex_);
        if (!batches_.empty()) {
          batch = std::move(batches_.front());
          batches_.pop_front();
          have = true;
        }
      }
      if (have) {
        if (watch_inbox) {
          WriteStatus("busy");
        }
        stop_ = false;
        for (size_t n = 0; n < batch.lines.size() && !stop_; n++) {
          Execute(batch.lines[n], batch.source, n + 1);
          if (stop_) {
            REXLOG_ERROR("input script: {} line {}: skipping the rest of it", batch.source, n + 1);
          }
        }
        done_++;
        if (watch_inbox) {
          WriteStatus("idle");
        }
        continue;
      }
      if (!watch_inbox) {
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      ReadInbox();
    }
  }

 private:
  struct Batch {
    std::vector<std::string> lines;
    std::string source;
  };

  void ReadInbox() {
    std::error_code ec;
    if (!std::filesystem::exists(inbox_, ec)) {
      return;
    }
    std::vector<std::string> lines;
    {
      std::ifstream in(inbox_);
      if (!in) {
        return;
      }
      for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
      }
    }
    // Status first, then take the file: once the inbox is gone, the status already counts
    // this batch, so tools/input.ps1 knows which number to wait for.
    Queue(std::move(lines), "inbox");
    WriteStatus("idle");
    std::filesystem::remove(inbox_, ec);
  }

  void WriteStatus(const char* state) {
    const auto tmp = status_.string() + ".tmp";
    {
      // The process id tells tools/input.ps1 this game wrote it, not an earlier one.
      std::ofstream out(tmp, std::ios::trunc);
      // "<pid> <batches done> <idle|busy> <batches queued>", the boot script included.
      out << ProcessId() << ' ' << done_ << ' ' << state << ' ' << queued_.load() << '\n';
    }
    // tools/input.ps1 reads the status file many times a second, and Windows
    // refuses to replace a file that is open, so retry for a while rather than
    // leave a stale "busy" that the client waits on forever.
    std::error_code ec;
    for (int attempt = 0; attempt < 200; attempt++) {
      std::filesystem::rename(tmp, status_, ec);
      if (!ec) {
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REXLOG_WARN("input script: couldn't update {}: {}", status_.string(), ec.message());
  }

  // Plugs in player `player_`'s pad if it isn't yet and lets the game see it idle
  // for a moment: a button already down when the pad first appears reads as held,
  // not pressed, and the game ignores it.
  void Connect() {
    {
      std::lock_guard lock(pads_->mutex);
      Pad& p = pads_->pad[player_];
      if (p.used) {
        return;
      }
      p.used = true;
    }
    WaitForReads(Polls(), 500);
  }

  // Changes player `player_`'s pad under the lock and marks a new packet.
  template <typename F>
  void Change(F&& f) {
    Connect();
    std::lock_guard lock(pads_->mutex);
    Pad& p = pads_->pad[player_];
    const Pad before = p;
    f(p);
    QueueKeyChanges(before, p);
    p.packet++;
  }

  uint64_t Polls() {
    std::lock_guard lock(pads_->mutex);
    return pads_->pad[player_].polls;
  }

  // Until the game has read the pad twice since `since` and `min_ms` have passed.
  // Gives up after 3 s (the game may not read this player at all).
  void WaitForReads(uint64_t since, int min_ms) {
    const auto start = Clock::now();
    for (;;) {
      const auto elapsed = Clock::now() - start;
      if (Polls() >= since + 2 && elapsed >= std::chrono::milliseconds(min_ms)) {
        return;
      }
      if (elapsed > std::chrono::seconds(3)) {
        REXLOG_WARN("input script: player {} wasn't read for 3 s", player_ + 1);
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }

  // Button names, with an optional trailing number (ms) when `ms` is given.
  bool Buttons(const std::vector<std::string>& args, size_t from, uint16_t* bits, int* ms) {
    *bits = 0;
    for (size_t i = from; i < args.size(); i++) {
      double value;
      if (ms && i == args.size() - 1 && ParseNumber(args[i], &value)) {
        *ms = static_cast<int>(value);
        continue;
      }
      const uint16_t bit = ButtonBit(args[i]);
      if (!bit) {
        return false;
      }
      *bits |= bit;
    }
    return true;
  }

  void Execute(const std::string& raw, const std::string& source, size_t line) {
    std::string text = raw;
    if (auto hash = text.find('#'); hash != std::string::npos) {
      text.erase(hash);
    }
    std::istringstream words(text);
    std::vector<std::string> args;
    for (std::string w; words >> w;) {
      args.push_back(w);
    }
    if (args.empty()) {
      return;
    }
    if (!Command(args, raw)) {
      REXLOG_WARN("input script: {} line {}: can't run '{}'", source, line, raw);
    }
  }

  bool Command(std::vector<std::string> args, const std::string& raw) {
    const std::string cmd = Lower(args[0]);
    for (size_t i = 1; i < args.size(); i++) {
      if (cmd != "log") {
        args[i] = Lower(args[i]);
      }
    }
    double value = 0;

    if (cmd == "repeat") {
      if (args.size() < 3 || !ParseNumber(args[1], &value) || value < 0) {
        return false;
      }
      std::vector<std::string> rest(args.begin() + 2, args.end());
      for (int n = 0; n < static_cast<int>(value); n++) {
        if (!Command(rest, raw)) {
          return false;
        }
      }
      return true;
    }
    if (cmd == "player") {
      if (args.size() != 2 || !ParseNumber(args[1], &value) || value < 1 || value > kPlayers) {
        return false;
      }
      player_ = static_cast<uint32_t>(value) - 1;
      Change([](Pad&) {});  // connects it
      return true;
    }
    if (cmd == "unplug") {
      // As if this player's pad were pulled out; any later command plugs it back in.
      if (args.size() != 1) {
        return false;
      }
      {
        std::lock_guard lock(pads_->mutex);
        Pad& p = pads_->pad[player_];
        const uint64_t polls = p.polls;
        const uint32_t packet = p.packet;
        p = Pad{};
        p.polls = polls;
        p.packet = packet;
      }
      REXLOG_INFO("input script: player {} unplugged", player_ + 1);
      return true;
    }
    if (cmd == "wait") {
      if (args.size() != 2 || !ParseNumber(args[1], &value) || value < 0) {
        return false;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(value)));
      return true;
    }
    if (cmd == "until") {
      if (args.size() < 3) {
        return false;
      }
      std::vector<std::string> rest(args.begin() + 2, args.end());
      const auto deadline = Clock::now() + std::chrono::seconds(60);
      std::string last;
      while (!WaitForScreen(args[1], std::chrono::milliseconds(300), &last)) {
        if (Clock::now() > deadline) {
          REXLOG_ERROR("input script: until {}: still on '{}' after 60 s", args[1],
                       last.empty() ? "no screen" : last);
          stop_ = true;
          return true;
        }
        if (!Command(rest, raw)) {
          return false;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(kScreenSettleMs));
      return true;
    }
    if (cmd == "waitscreen") {
      if (args.size() < 2 || args.size() > 3) {
        return false;
      }
      double seconds = 60;
      if (args.size() == 3 && (!ParseNumber(args[2], &seconds) || seconds <= 0)) {
        return false;
      }
      std::string last;
      const auto timeout = std::chrono::milliseconds(static_cast<int64_t>(seconds * 1000));
      if (!WaitForScreen(args[1], timeout, &last)) {
        REXLOG_ERROR("input script: waitscreen {}: still on '{}' after {} s", args[1],
                     last.empty() ? "no screen" : last, seconds);
        stop_ = true;
        return true;
      }
      // The screen announces itself as it starts to show; give it a moment to take input.
      std::this_thread::sleep_for(std::chrono::milliseconds(kScreenSettleMs));
      return true;
    }
    if (cmd == "log") {
      const auto at = raw.find(args[0]) + args[0].size();
      REXLOG_INFO("input script: {}", raw.substr(std::min(at + 1, raw.size())));
      return true;
    }
    if (cmd == "press") {
      uint16_t bits;
      int ms = 100;
      if (args.size() < 2 || !Buttons(args, 1, &bits, &ms) || !bits) {
        return false;
      }
      uint64_t polls = Polls();
      Change([bits](Pad& p) { p.buttons |= bits; });
      WaitForReads(polls, ms);
      polls = Polls();
      Change([bits](Pad& p) { p.buttons &= static_cast<uint16_t>(~bits); });
      WaitForReads(polls, 50);
      return true;
    }
    if (cmd == "hold") {
      uint16_t bits;
      if (args.size() < 2 || !Buttons(args, 1, &bits, nullptr)) {
        return false;
      }
      const uint64_t polls = Polls();
      Change([bits](Pad& p) { p.buttons |= bits; });
      WaitForReads(polls, 0);
      return true;
    }
    if (cmd == "release") {
      uint16_t bits = 0xFFFF;
      if (args.size() > 1 && !Buttons(args, 1, &bits, nullptr)) {
        return false;
      }
      const uint64_t polls = Polls();
      Change([bits](Pad& p) { p.buttons &= static_cast<uint16_t>(~bits); });
      WaitForReads(polls, 0);
      return true;
    }
    if (cmd == "stick") {
      double x, y;
      if (args.size() != 4 || (args[1] != "left" && args[1] != "right") ||
          !ParseNumber(args[2], &x) || !ParseNumber(args[3], &y)) {
        return false;
      }
      auto axis = [](double v) {
        return static_cast<int16_t>(std::clamp(v, -1.0, 1.0) * 32767.0);
      };
      const bool left = args[1] == "left";
      const uint64_t polls = Polls();
      Change([&](Pad& p) {
        (left ? p.lx : p.rx) = axis(x);
        (left ? p.ly : p.ry) = axis(y);
      });
      WaitForReads(polls, 0);
      return true;
    }
    if (cmd == "trigger") {
      if (args.size() != 3 || (args[1] != "left" && args[1] != "right") ||
          !ParseNumber(args[2], &value)) {
        return false;
      }
      const auto v = static_cast<uint8_t>(std::clamp(value, 0.0, 1.0) * 255.0);
      const bool left = args[1] == "left";
      const uint64_t polls = Polls();
      Change([&](Pad& p) { (left ? p.left_trigger : p.right_trigger) = v; });
      WaitForReads(polls, 0);
      return true;
    }
    return false;
  }

  std::shared_ptr<Pads> pads_;
  std::filesystem::path inbox_;
  std::filesystem::path status_;
  std::mutex queue_mutex_;
  std::deque<Batch> batches_;
  uint32_t player_ = 0;
  uint64_t done_ = 0;
  std::atomic<uint64_t> queued_ = 0;  // every batch ever queued, boot script and inbox
  bool stop_ = false;
};

}  // namespace

void StartInputScript(rex::Runtime* runtime) {
  const std::string script = REXCVAR_GET(input_script);
  const bool inbox = REXCVAR_GET(input_inbox);
  if (script.empty() && !inbox) {
    return;
  }
  auto* input = runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
  if (!input) {
    REXLOG_ERROR("input script: no input system");
    return;
  }

  auto pads = std::make_shared<Pads>();
  input->AddDriver(std::make_unique<ScriptInputDriver>(pads));
  // Wrapped, so Dock UI's prompts still follow the controller pressed last (dock_input.h).
  input->SetDeviceAssignment(dock::WatchPadAssignment(std::make_unique<ScriptAssignment>()));

  auto runner = std::make_shared<Runner>(pads, rex::filesystem::GetExecutableFolder());
  if (!script.empty()) {
    std::ifstream in(script);
    if (!in) {
      REXLOG_ERROR("input script: can't open {}", script);
    } else {
      std::vector<std::string> lines;
      for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
      }
      REXLOG_INFO("input script: running {} ({} lines)", script, lines.size());
      runner->Queue(std::move(lines), std::filesystem::path(script).filename().string());
    }
  }
  std::thread([runner, inbox] { runner->Run(inbox); }).detach();
}

}  // namespace nbajam
