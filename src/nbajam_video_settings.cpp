// Video settings in the game's own menu: see nbajam_video_settings.h.
//
// Help and Options > Settings (Extras/GameSettings) is built entirely from the answers of a
// native object the script calls Bounce_Settings: GetCategories(filter) gives the tabs
// ({id, name, message}), GetSettings(category) a tab's rows ({id, control, name, canedit}),
// GetSettingListValues(id) a row's choices, GetCurrentSettingValue(id) the chosen one, and
// SetSettingValue(id, _, value) a change. Each script call goes through a small wrapper
// (0x828A8A58...) to one method of the settings adapter (vtable 0x8201CD7C), which fills a
// result object the wrapper hands back to the script:
//
//   GetCategories           sub_822D7688(adapter, filter, records)
//   GetSettings             sub_822E2308(adapter, category, ignore_lock, records)
//   GetSettingListValues    sub_822DCC58(adapter, id, _, strings)
//   ResetCategoryToDefault  sub_822DD628(adapter, category)
//   GetCurrentSettingValue  sub_822DD800(adapter, id, number)
//   SetSettingValue         sub_822DD980(adapter, id, _, value)
//
// The records object (vtable set at runtime) holds an array of plain objects at +4:
// BeginArray(n) [slot 1] puts n new objects in it, and SetBool / SetInt / SetString(index,
// key, value) [slots 2, 3, 5] set a member of one. The strings object's slot 2 sets element i
// to a string; the number object's slot 3 sets the value (GetCurrentSettingValue) or, for the
// value SetSettingValue receives, reads it.
//
// The hooks add a VIDEO category (kVideoCategory) to the Help and Options list (filter 2: the
// game's own categories there are Gameplay 0, Privileges 7 and Audio 4) and answer every call
// about it and its rows (ids from kFirstRowId) themselves; nothing about them reaches the game.
// The game's own settings ids are below 15 and from 1000 up.
//
// After the quality preset changes the rows it sets, the screen is asked to read its rows
// again, as the game does after its own linked settings: sub_823CFBD0 gives the script runner,
// and sub_823D0940(runner, "_global", "RefreshSettings", 0) calls the screen's handler.
//
// Restart rows keep the running value: the row shows the choice, the file holds it, and the
// runtime uses it next start. Changing one writes video.pending beside nbajam.toml with the
// values the game runs with; the next start marks it as being tried and reaching the main menu
// removes it. A start that finds it already being tried means the last one never got to the
// menu (crash, hang, black screen), so those values go back. (As in the NHL port.)

#include "nbajam_video_settings.h"

#include "nbajam_mods.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#endif

extern "C" REX_FUNC(__imp__sub_822D7688);  // GetCategories
extern "C" REX_FUNC(__imp__sub_822E2308);  // GetSettings
extern "C" REX_FUNC(__imp__sub_822DCC58);  // GetSettingListValues
extern "C" REX_FUNC(__imp__sub_822DD628);  // ResetCategoryToDefault
extern "C" REX_FUNC(__imp__sub_822DD800);  // GetCurrentSettingValue
extern "C" REX_FUNC(__imp__sub_822DD980);  // SetSettingValue

namespace nbajam {
namespace {

constexpr uint32_t kHelpAndOptionsFilter = 2;
constexpr int32_t kVideoCategory = 100;
constexpr int32_t kFirstRowId = 9000;

// Guest functions and strings.
constexpr uint32_t kNewObject = 0x82342C60;     // () -> a new script object
constexpr uint32_t kArraySet = 0x82334D68;      // (array, index, value), grows the array
constexpr uint32_t kArrayLength = 0x28;         // the array's element count
constexpr uint32_t kScriptRunner = 0x823CFBD0;  // () -> runner
constexpr uint32_t kCallGlobal = 0x823D0940;    // (runner, scope, name, arg)
constexpr uint32_t kStrId = 0x82022F1C;         // "id"
constexpr uint32_t kStrName = 0x82022F20;       // "name"
constexpr uint32_t kStrMessage = 0x82022F28;    // "message"
constexpr uint32_t kStrControl = 0x82022FD0;    // "control"
constexpr uint32_t kStrCanEdit = 0x82022FF4;    // "canedit"
constexpr uint32_t kStrGlobal = 0x82023374;     // "_global"
constexpr uint32_t kStrRefreshSettings = 0x82023364;  // "RefreshSettings"
constexpr int32_t kControlList = 0;             // CONTROL_TYPE.ALPHANUMERIC_LIST

// Slots of the result objects' vtables.
constexpr int kRecordsBegin = 1, kRecordsSetBool = 2, kRecordsSetInt = 3, kRecordsSetString = 5;
constexpr int kStringsBegin = 1, kStringsSet = 2;
constexpr int kNumberSlot = 3;  // set (GetCurrentSettingValue) or get (SetSettingValue)

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

// Calls into the game from a hook, on a copy of the hook's context. Its stack starts well below
// the caller's, and strings the game is given are written into the space between.
class Guest {
 public:
  Guest(const PPCContext& ctx, uint8_t* base) : c_(ctx), base_(base) {
    const uint32_t caller_sp = ctx.r1.u32;
    sp_ = (caller_sp - 0x2000) & ~0xFu;
    next_ = sp_ + 0x200;  // above anything a callee writes into its caller's frame
    end_ = caller_sp - 0x100;
  }

  // A NUL-terminated copy of s in guest memory, for this Guest's lifetime.
  uint32_t Str(std::string_view s) {
    const uint32_t size = static_cast<uint32_t>(s.size()) + 1;
    if (next_ + size > end_) {
      REXLOG_ERROR("video settings: out of room for strings");
      return Str0();
    }
    const uint32_t at = next_;
    std::memcpy(base_ + at, s.data(), s.size());
    base_[at + s.size()] = 0;
    next_ += (size + 7) & ~7u;
    return at;
  }

  uint32_t Call(uint32_t fn, std::initializer_list<uint64_t> args) {
    PPCFunc* f = rex::runtime::ResolveIndirectFunction(fn);
    if (!f) {
      REXLOG_ERROR("video settings: no function at {:08X}", fn);
      return 0;
    }
    uint64_t* regs[] = {&c_.r3.u64, &c_.r4.u64, &c_.r5.u64, &c_.r6.u64, &c_.r7.u64};
    size_t i = 0;
    for (uint64_t a : args) {
      *regs[i++] = a;
    }
    c_.r1.u64 = sp_;
    f(c_, base_);
    return c_.r3.u32;
  }

  // obj->vtable[slot](obj, args...)
  uint32_t Method(uint32_t obj, int slot, std::initializer_list<uint64_t> args) {
    const uint32_t fn = Load32(base_, Load32(base_, obj) + 4 * slot);
    std::vector<uint64_t> all{obj};
    all.insert(all.end(), args.begin(), args.end());
    PPCFunc* f = rex::runtime::ResolveIndirectFunction(fn);
    if (!f) {
      REXLOG_ERROR("video settings: no method at {:08X}", fn);
      return 0;
    }
    uint64_t* regs[] = {&c_.r3.u64, &c_.r4.u64, &c_.r5.u64, &c_.r6.u64, &c_.r7.u64};
    for (size_t i = 0; i < all.size(); ++i) {
      *regs[i] = all[i];
    }
    c_.r1.u64 = sp_;
    f(c_, base_);
    return c_.r3.u32;
  }

 private:
  uint32_t Str0() {
    base_[end_] = 0;
    return end_;
  }

  PPCContext c_;
  uint8_t* base_;
  uint32_t sp_, next_, end_;
};

// --- The rows ----------------------------------------------------------------------------

// kPreset: no value of its own; sets the rows kPresets names.
enum class Apply { kLive, kUiThread, kRestart, kPreset };

struct Row {
  std::string title;
  std::string cvar;
  Apply apply;
  std::vector<std::string> labels;  // shown, in the row's order
  std::vector<std::string> values;  // the cvar value of each
  int32_t default_choice;
  int32_t pending = -1;  // restart rows: the choice saved for next time
  // UI thread rows: the choice asked for until the UI thread applies it (the screen reads the
  // row again at once after Restore Defaults).
  int32_t requested = -1;
  int32_t category = kVideoCategory;
  bool quoted = false;  // a string setting (TOML value in quotes)
};

std::mutex g_mutex;
// Display sync (display_frame_sync) is left to nbajam.toml: next to VSYNC it reads as the same
// thing, and it only matters on fixed refresh displays.
// The MODS tab's one row is added at startup (AddModRow).
std::vector<Row> g_rows{{
    {"QUALITY PRESET", "", Apply::kPreset, {"LOW", "MEDIUM", "HIGH", "CUSTOM"}, {}, 0},
    {"FULLSCREEN", "fullscreen", Apply::kUiThread, {"OFF", "ON"}, {"false", "true"}, 1},
    {"VSYNC", "vsync", Apply::kLive, {"OFF", "ON"}, {"false", "true"}, 1},
    {"LETTERBOX", "present_letterbox", Apply::kLive, {"OFF", "ON"}, {"false", "true"}, 1},
    {"TEXTURE FILTERING", "anisotropic_override", Apply::kLive, {"OFF", "4X", "8X", "16X"},
     {"0", "3", "4", "5"}, 1},
    {"RESOLUTION (RESTART)", "resolution_scale", Apply::kRestart,
     {"720P", "1440P", "2160P"}, {"1", "2", "3"}, 0},
    {"ANTI-ALIASING (RESTART)", "msaa_max_samples", Apply::kRestart, {"OFF", "2X", "4X"},
     {"1", "2", "4"}, 2},
    {"FRAME RATE (RESTART)", "frame_rate", Apply::kRestart, {"60", "120", "144", "DISPLAY"},
     {"60", "120", "144", "0"}, 0},
}};
constexpr int32_t kModsCategory = 101;
constexpr int32_t kPresetRow = 0;
constexpr int32_t kPresetCustom = 3;

// The presets, in the preset row's order: the value each sets. Low is the defaults (the game's
// own 720p); High draws at 2160p. Fewer MSAA samples, for slower GPUs, is the AA row's.
struct Preset {
  const char* cvar;
  const char* values[3];  // low, medium, high
};
constexpr Preset kPresets[] = {
    {"resolution_scale", {"1", "2", "3"}},
    {"msaa_max_samples", {"4", "4", "4"}},
    {"anisotropic_override", {"3", "4", "5"}},
};

std::filesystem::path g_config_path;
std::filesystem::path g_pending_path;
std::function<void(std::function<void()>)> g_ui_thread;
std::string g_notice;  // the VIDEO tab's message after a rollback or a reset
bool g_mods_tab = false;
std::vector<std::string> g_mod_names;    // per choice of the EDITION row
std::vector<std::string> g_mod_credits;  // the same with the mod's author
bool g_menu_reached = false;
bool g_restart_failed = false;  // the game couldn't start itself again for a new edition

Row* RowById(int32_t id) {
  const int32_t i = id - kFirstRowId;
  return i >= 0 && i < static_cast<int32_t>(g_rows.size()) ? &g_rows[i] : nullptr;
}

Row* RowByCvar(std::string_view cvar) {
  for (auto& row : g_rows) {
    if (row.cvar == cvar) {
      return &row;
    }
  }
  return nullptr;
}

int32_t CurrentChoice(const Row& row);

int32_t PresetChoice() {
  for (int32_t preset = 0; preset < kPresetCustom; ++preset) {
    bool matches = true;
    for (const auto& setting : kPresets) {
      const Row* other = RowByCvar(setting.cvar);
      matches = matches && other &&
                other->values[CurrentChoice(*other)] == std::string_view(setting.values[preset]);
    }
    if (matches) {
      return preset;
    }
  }
  return kPresetCustom;
}

// The choice showing the setting's value; a value the row doesn't offer shows as the nearest.
int32_t CurrentChoice(const Row& row) {
  if (row.apply == Apply::kPreset) {
    return PresetChoice();
  }
  if (row.pending >= 0) {
    return row.pending;
  }
  if (row.requested >= 0) {
    return row.requested;
  }
  const std::string value = rex::cvar::GetFlagByName(row.cvar);
  for (size_t i = 0; i < row.values.size(); ++i) {
    if (value == row.values[i]) {
      return static_cast<int32_t>(i);
    }
  }
  if (value == "true" || value == "false" || row.quoted) {
    return row.default_choice;
  }
  // Numbers: the nearest choice (frame rates, scales, sample counts, filtering levels). The
  // frame rate's 0 (follow the display) is matched exactly above.
  const double v = std::atof(value.c_str());
  int32_t best = row.default_choice;
  double best_d = 1e18;
  for (size_t i = 0; i < row.values.size(); ++i) {
    const double d = std::abs(std::atof(row.values[i].c_str()) - v);
    if (row.values[i] != "0" && d < best_d) {
      best = static_cast<int32_t>(i);
      best_d = d;
    }
  }
  return best;
}

// --- The settings file ---------------------------------------------------------------------

// Writes `key = toml_value` into nbajam.toml (replacing the key's line, else adding one), or
// removes the key's line; the rest of the file is left alone.
void WriteConfigLine(std::string_view key, std::optional<std::string_view> toml_value) {
  if (g_config_path.empty()) {
    return;
  }
  std::vector<std::string> lines;
  bool crlf = false, replaced = !toml_value;
  const std::string line = toml_value ? fmt::format("{} = {}", key, *toml_value) : "";
  if (std::ifstream in(g_config_path, std::ios::binary); in) {
    for (std::string l; std::getline(in, l);) {
      crlf = crlf || (!l.empty() && l.back() == '\r');
      const size_t start = l.find_first_not_of(" \t");
      std::string_view rest =
          start == std::string::npos ? std::string_view{} : std::string_view(l).substr(start);
      if (rest.starts_with(key)) {
        rest.remove_prefix(key.size());
        const size_t eq = rest.find_first_not_of(" \t");
        if (eq != std::string_view::npos && rest[eq] == '=') {
          if (!replaced) {
            lines.push_back(line);
            replaced = true;
          }
          continue;  // a later duplicate, or the line being removed
        }
      }
      if (!l.empty() && l.back() == '\r') {
        l.pop_back();
      }
      lines.push_back(std::move(l));
    }
  }
  if (!replaced) {
    while (!lines.empty() && lines.back().empty()) {
      lines.pop_back();
    }
    lines.push_back(line);
  }
  const auto temp = std::filesystem::path(g_config_path).concat(".tmp");
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      REXLOG_WARN("video settings: can't write {}", temp.string());
      return;
    }
    for (const auto& l : lines) {
      out << l << (crlf ? "\r\n" : "\n");
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, g_config_path, ec);
  if (ec) {
    REXLOG_WARN("video settings: can't replace {}: {}", g_config_path.string(), ec.message());
  }
}

std::string Toml(const Row& row, std::string_view value) {
  return row.quoted ? fmt::format("\"{}\"", value) : std::string(value);
}

bool IsVideo(const Row& row) { return row.category == kVideoCategory; }

// --- Rollback ------------------------------------------------------------------------------

struct PendingFile {
  bool trying = false;
  std::vector<std::pair<std::string, std::string>> values;  // key, TOML value
};

std::optional<PendingFile> ReadPending() {
  if (g_pending_path.empty()) {
    return std::nullopt;
  }
  std::ifstream in(g_pending_path);
  if (!in) {
    return std::nullopt;
  }
  PendingFile file;
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const size_t eq = line.find(" = ");
    if (line.empty() || line[0] == '#' || eq == std::string::npos) {
      continue;
    }
    const std::string key = line.substr(0, eq), value = line.substr(eq + 3);
    if (key == "state") {
      file.trying = value == "\"trying\"";
    } else {
      file.values.emplace_back(key, value);
    }
  }
  return file;
}

void WritePending(const PendingFile& file) {
  std::ofstream out(g_pending_path, std::ios::trunc);
  out << "# Written by nbajam when a video setting that applies on restart changed.\n"
         "# The values below are the ones the game ran with before. If the game does\n"
         "# not reach its main menu with the new ones, it puts these back.\n"
      << "state = \"" << (file.trying ? "trying" : "saved") << "\"\n";
  for (const auto& [key, value] : file.values) {
    out << key << " = " << value << "\n";
  }
}

void RemovePending() {
  std::error_code ec;
  std::filesystem::remove(g_pending_path, ec);
}

// Caller holds g_mutex. Records the running values of the restart rows changed this session;
// no file once none differs from what the game runs with.
void UpdatePending() {
  if (g_pending_path.empty()) {
    return;
  }
  PendingFile file;
  for (const auto& row : g_rows) {
    if (row.pending >= 0 && IsVideo(row)) {
      file.values.emplace_back(row.cvar, Toml(row, rex::cvar::GetFlagByName(row.cvar)));
    }
  }
  if (file.values.empty()) {
    RemovePending();
  } else {
    WritePending(file);
  }
}

// --- Changes -------------------------------------------------------------------------------

// Caller holds g_mutex. Changes a row to a choice and saves it; the fullscreen switch is added
// to on_ui_thread.
void SetChoice(Row& row, int32_t choice, std::vector<std::function<void()>>& on_ui_thread) {
  if (choice < 0 || choice >= static_cast<int32_t>(row.values.size()) ||
      choice == CurrentChoice(row)) {
    return;
  }
  const std::string value = row.values[choice];
  REXLOG_INFO("video settings: {} = {}{}", row.title, row.labels[choice],
              row.apply == Apply::kRestart ? " (on restart)" : "");
  switch (row.apply) {
    case Apply::kRestart:
      // Back to what the game runs with: nothing left to restart for.
      row.pending = value == rex::cvar::GetFlagByName(row.cvar) ? -1 : choice;
      UpdatePending();
      break;
    case Apply::kLive:
      rex::cvar::SetFlagByName(row.cvar, value);
      break;
    case Apply::kUiThread:
      row.requested = choice;
      on_ui_thread.push_back([&row, choice, value] {
        rex::cvar::SetFlagByName(row.cvar, value);
        std::lock_guard lock(g_mutex);
        if (row.requested == choice) {
          row.requested = -1;
        }
      });
      break;
    case Apply::kPreset:
      return;
  }
  WriteConfigLine(row.cvar, Toml(row, value));
}

// Caller holds g_mutex. The row's name as shown. The tab's message is read only when Settings
// opens, so the EDITION row itself says when backing out will switch.
std::string RowTitle(const Row& row) {
  if (row.category == kModsCategory && row.pending >= 0) {
    return g_restart_failed ? "EDITION (RESTART THE GAME)" : "EDITION (BACK OUT TO SWITCH)";
  }
  return row.title;
}

// Caller holds g_mutex. Returns whether the screen should read its rows again: other rows
// changed, or the EDITION row's name.
bool SetRow(Row& row, int32_t choice, std::vector<std::function<void()>>& on_ui_thread) {
  if (row.apply != Apply::kPreset) {
    const std::string before = RowTitle(row);
    SetChoice(row, choice, on_ui_thread);
    return RowTitle(row) != before;
  }
  // Custom changes nothing: it is what the row shows when the others match no preset.
  if (choice < 0 || choice >= kPresetCustom || choice == PresetChoice()) {
    return false;
  }
  REXLOG_INFO("video settings: {} = {}", row.title, row.labels[choice]);
  for (const auto& setting : kPresets) {
    if (Row* other = RowByCvar(setting.cvar)) {
      for (size_t i = 0; i < other->values.size(); ++i) {
        if (other->values[i] == std::string_view(setting.values[choice])) {
          SetChoice(*other, static_cast<int32_t>(i), on_ui_thread);
        }
      }
    }
  }
  return true;
}

void RunOnUiThread(std::vector<std::function<void()>>& work) {
  std::function<void(std::function<void()>)> ui;
  {
    std::lock_guard lock(g_mutex);
    ui = g_ui_thread;
  }
  for (auto& w : work) {
    if (ui) {
      ui(std::move(w));
    } else {
      w();
    }
  }
}

// Caller holds g_mutex. The edition picked on the MODS tab when it isn't the running one, else -1.
int32_t PendingEdition() {
  for (const auto& row : g_rows) {
    if (row.category == kModsCategory) {
      return row.pending;
    }
  }
  return -1;
}

// The VIDEO tab's message: a rollback or reset this session, else the restart rows changed.
std::string Message(int32_t category) {
  if (category == kModsCategory) {
    if (const int32_t pending = PendingEdition(); pending >= 0) {
      // The game restarts into it at the main menu (NoteScreenForVideoSettings), unless it
      // couldn't start itself again.
      const std::string text =
          g_restart_failed ? fmt::format("Restart the game to play {}", g_mod_names[pending])
                           : fmt::format("Back out to switch to {}", g_mod_names[pending]);
      return text.size() <= 55 ? text
             : g_restart_failed ? "Restart the game to play the chosen edition"
                                : "Back out of Settings to switch editions";
    }
    for (const auto& row : g_rows) {
      if (row.category == kModsCategory) {
        const int32_t now = CurrentChoice(row);
        if (now > 0) {
          // Credit the author when it fits the line.
          for (const auto& name : {g_mod_credits[now], g_mod_names[now]}) {
            const std::string text = fmt::format("Playing {}", name);
            if (text.size() <= 55) {
              return text;
            }
          }
          return "Playing a mod, with its own saves";
        }
      }
    }
    return "The game restarts into the edition you pick";
  }
  if (!g_notice.empty()) {
    return g_notice;
  }
  std::string names;
  for (const auto& row : g_rows) {
    if (row.pending >= 0 && IsVideo(row)) {
      std::string_view title = row.title;
      title = title.substr(0, title.find(" ("));
      names += fmt::format("{}{}", names.empty() ? "" : ", ", title);
    }
  }
  // One line of the panel holds about 55 characters.
  if (!names.empty()) {
    const std::string text = fmt::format("Restart the game to apply: {}", names);
    return text.size() <= 55 ? text : "Restart the game to apply the new settings";
  }
  return "Rows marked RESTART apply when the game starts again";
}

bool BootKeyHeld() {
#ifdef _WIN32
  if (GetAsyncKeyState(VK_SHIFT) & 0x8000) {
    return true;
  }
  // Loaded here rather than linked, so a missing DLL costs only the controller half.
  HMODULE xinput = LoadLibraryW(L"xinput1_4.dll");
  if (!xinput) {
    xinput = LoadLibraryW(L"xinput9_1_0.dll");
  }
  if (!xinput) {
    return false;
  }
  using GetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
  const auto get_state = reinterpret_cast<GetState>(GetProcAddress(xinput, "XInputGetState"));
  bool held = false;
  constexpr WORD kBoth = XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER;
  for (DWORD pad = 0; get_state && pad < XUSER_MAX_COUNT && !held; ++pad) {
    XINPUT_STATE state{};
    held = get_state(pad, &state) == ERROR_SUCCESS && (state.Gamepad.wButtons & kBoth) == kBoth;
  }
  FreeLibrary(xinput);
  return held;
#else
  return false;
#endif
}

}  // namespace

void SetVideoConfigPath(const std::filesystem::path& path) {
  std::lock_guard lock(g_mutex);
  g_config_path = path;
  g_pending_path = path.empty() ? path : path.parent_path() / "video.pending";
}

// The MODS tab: one row, EDITION, the mod to play (the `mod` setting, read at startup) or the
// original game, if any mods are there. Picking another restarts the game into it once the
// player backs out to the main menu (NoteScreenForVideoSettings).
static void AddModRow() {
  const auto mods = InstalledMods();
  if (mods.empty()) {
    return;
  }
  Row row{"EDITION", "mod", Apply::kRestart, {"ORIGINAL"}, {""}, 0};
  row.category = kModsCategory;
  row.quoted = true;
  // The value field holds about 10 characters: the row shows the folder name, the tab's
  // message the mod's own name.
  g_mod_names.push_back("the original game");
  g_mod_credits.push_back("the original game");
  for (const auto& mod : mods) {
    std::string label = mod.id;
    std::transform(label.begin(), label.end(), label.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (label.size() > 10) {
      label = label.substr(0, 9) + ".";
    }
    row.labels.push_back(label);
    row.values.push_back(mod.id);
    g_mod_names.push_back(mod.name);
    g_mod_credits.push_back(ModCredit(mod));
  }
  g_rows.push_back(std::move(row));
  g_mods_tab = true;
}

void StartVideoSettings() {
  std::lock_guard lock(g_mutex);
  AddModRow();
  // The GPU plugin's settings (resolution_scale, msaa_max_samples) register only once it loads,
  // after this; until then the runtime holds the values it parsed from the file, so the file is
  // fixed and read again rather than the settings set.
  if (BootKeyHeld()) {
    for (const auto& row : g_rows) {
      if (row.apply != Apply::kPreset && IsVideo(row)) {
        WriteConfigLine(row.cvar, Toml(row, row.values[row.default_choice]));
      }
    }
    rex::cvar::LoadConfig(g_config_path);
    rex::cvar::ClearPendingRestartFlags();
    RemovePending();
    g_notice = "Video settings are back to their defaults";
    REXLOG_WARN("video settings: boot key held, video settings back to their defaults");
    return;
  }
  auto file = ReadPending();
  if (!file) {
    return;
  }
  if (!file->trying) {
    file->trying = true;
    WritePending(*file);
    REXLOG_INFO("video settings: starting with changed restart settings; they stay once the "
                "main menu shows");
    return;
  }
  // The last start with these settings never reached the main menu.
  for (const auto& [key, value] : file->values) {
    WriteConfigLine(key, value);
    REXLOG_WARN("video settings: the last start never reached the main menu; {} back to {}",
                key, value);
  }
  rex::cvar::LoadConfig(g_config_path);
  rex::cvar::ClearPendingRestartFlags();
  RemovePending();
  g_notice = "Video settings put back after a start that failed";
}

void SetVideoUiThreadCaller(std::function<void(std::function<void()>)> caller) {
  std::lock_guard lock(g_mutex);
  g_ui_thread = std::move(caller);
}

// After the game's own settings are saved on the way out of Settings, before closing it.
constexpr auto kRestartDelay = std::chrono::milliseconds(1500);

void NoteScreenForVideoSettings(std::string_view screen) {
  if (screen != "Menus/MainMenu") {
    return;
  }
  std::lock_guard lock(g_mutex);
  if (g_menu_reached) {
    // Back from Settings with another edition picked: restart into it.
    if (PendingEdition() < 0 || g_restart_failed) {
      return;
    }
    REXLOG_INFO("video settings: switching to {}", g_mod_names[PendingEdition()]);
    std::thread([] {
      std::this_thread::sleep_for(kRestartDelay);
      {
        std::lock_guard lock(g_mutex);
        if (PendingEdition() < 0) {
          return;  // picked the running one again meanwhile
        }
      }
      if (!RestartGame()) {
        std::lock_guard lock(g_mutex);
        g_restart_failed = true;
      }
    }).detach();
    return;
  }
  g_menu_reached = true;
  if (const auto file = ReadPending(); file && file->trying) {
    RemovePending();
    REXLOG_INFO("video settings: main menu reached; the changed restart settings stay");
  }
}

}  // namespace nbajam

using nbajam::g_rows;
using nbajam::kFirstRowId;
using nbajam::kModsCategory;
using nbajam::kVideoCategory;

namespace nbajam {
namespace {
bool IsOurCategory(int32_t category) {
  return category == kVideoCategory || (category == kModsCategory && g_mods_tab);
}

// Appends a {id, name, message} record to GetCategories' result.
void AddCategory(Guest& g, uint8_t* base, uint32_t records, int32_t id, std::string_view name,
                 std::string_view message) {
  const uint32_t array = Load32(base, records + 4);
  if (!array) {
    return;
  }
  const uint32_t index = Load32(base, array + kArrayLength);
  const uint32_t object = g.Call(kNewObject, {});
  g.Call(kArraySet, {array, index, object});
  g.Method(records, kRecordsSetInt, {index, kStrId, uint64_t(int64_t(id))});
  g.Method(records, kRecordsSetString, {index, kStrName, g.Str(name)});
  g.Method(records, kRecordsSetString, {index, kStrMessage, g.Str(message)});
}
}  // namespace
}  // namespace nbajam

// GetCategories(adapter, filter, records): Help and Options gets VIDEO and MODS tabs after the
// game's.
extern "C" REX_FUNC(sub_822D7688) {
  const uint32_t filter = ctx.r4.u32;
  const uint32_t records = ctx.r5.u32;
  const PPCContext entry = ctx;
  __imp__sub_822D7688(ctx, base);
  if (filter != nbajam::kHelpAndOptionsFilter) {
    return;
  }
  std::string video, mods;
  bool mods_tab;
  {
    std::lock_guard lock(nbajam::g_mutex);
    video = nbajam::Message(kVideoCategory);
    mods = nbajam::Message(kModsCategory);
    mods_tab = nbajam::g_mods_tab;
  }
  nbajam::Guest g(entry, base);
  nbajam::AddCategory(g, base, records, kVideoCategory, "VIDEO", video);
  if (mods_tab) {
    nbajam::AddCategory(g, base, records, kModsCategory, "MODS", mods);
  }
}

// GetSettings(adapter, category, ignore_lock, records)
extern "C" REX_FUNC(sub_822E2308) {
  const int32_t category = ctx.r4.s32;
  if (!nbajam::IsOurCategory(category)) {
    __imp__sub_822E2308(ctx, base);
    return;
  }
  const uint32_t records = ctx.r6.u32;
  std::vector<uint32_t> rows;
  std::vector<std::string> titles;
  {
    std::lock_guard lock(nbajam::g_mutex);
    for (uint32_t i = 0; i < g_rows.size(); ++i) {
      if (g_rows[i].category == category) {
        rows.push_back(i);
        titles.push_back(nbajam::RowTitle(g_rows[i]));
      }
    }
  }
  nbajam::Guest g(ctx, base);
  g.Method(records, nbajam::kRecordsBegin, {rows.size()});
  for (uint32_t n = 0; n < rows.size(); ++n) {
    const uint32_t i = rows[n];
    g.Method(records, nbajam::kRecordsSetInt, {n, nbajam::kStrId, uint64_t(kFirstRowId + i)});
    g.Method(records, nbajam::kRecordsSetInt,
             {n, nbajam::kStrControl, uint64_t(nbajam::kControlList)});
    g.Method(records, nbajam::kRecordsSetString, {n, nbajam::kStrName, g.Str(titles[n])});
    g.Method(records, nbajam::kRecordsSetBool, {n, nbajam::kStrCanEdit, 1});
  }
}

// GetSettingListValues(adapter, id, _, strings)
extern "C" REX_FUNC(sub_822DCC58) {
  const nbajam::Row* row = nbajam::RowById(ctx.r4.s32);
  if (!row) {
    __imp__sub_822DCC58(ctx, base);
    return;
  }
  const uint32_t strings = ctx.r6.u32;
  nbajam::Guest g(ctx, base);
  g.Method(strings, nbajam::kStringsBegin, {row->labels.size()});
  for (uint32_t i = 0; i < row->labels.size(); ++i) {
    g.Method(strings, nbajam::kStringsSet, {i, g.Str(row->labels[i])});
  }
}

// ResetCategoryToDefault(adapter, category): Restore Defaults on the VIDEO or MODS tab.
extern "C" REX_FUNC(sub_822DD628) {
  const int32_t category = ctx.r4.s32;
  if (!nbajam::IsOurCategory(category)) {
    __imp__sub_822DD628(ctx, base);
    return;
  }
  std::vector<std::function<void()>> on_ui_thread;
  {
    std::lock_guard lock(nbajam::g_mutex);
    REXLOG_INFO("video settings: back to the defaults");
    for (auto& row : g_rows) {
      if (row.apply != nbajam::Apply::kPreset && row.category == category) {
        nbajam::SetChoice(row, row.default_choice, on_ui_thread);
      }
    }
  }
  nbajam::RunOnUiThread(on_ui_thread);
}

// GetCurrentSettingValue(adapter, id, number)
extern "C" REX_FUNC(sub_822DD800) {
  const nbajam::Row* row = nbajam::RowById(ctx.r4.s32);
  if (!row) {
    __imp__sub_822DD800(ctx, base);
    return;
  }
  int32_t choice;
  {
    std::lock_guard lock(nbajam::g_mutex);
    choice = nbajam::CurrentChoice(*row);
  }
  nbajam::Guest g(ctx, base);
  g.Method(ctx.r5.u32, nbajam::kNumberSlot, {uint64_t(int64_t(choice))});
}

// SetSettingValue(adapter, id, _, value)
extern "C" REX_FUNC(sub_822DD980) {
  nbajam::Row* row = nbajam::RowById(ctx.r4.s32);
  if (!row) {
    __imp__sub_822DD980(ctx, base);
    return;
  }
  nbajam::Guest g(ctx, base);
  const auto choice = static_cast<int32_t>(g.Method(ctx.r6.u32, nbajam::kNumberSlot, {}));
  std::vector<std::function<void()>> on_ui_thread;
  bool refresh;
  {
    std::lock_guard lock(nbajam::g_mutex);
    refresh = nbajam::SetRow(*row, choice, on_ui_thread);
  }
  nbajam::RunOnUiThread(on_ui_thread);
  if (refresh) {
    const uint32_t runner = g.Call(nbajam::kScriptRunner, {});
    g.Call(nbajam::kCallGlobal,
           {runner, nbajam::kStrGlobal, nbajam::kStrRefreshSettings, 0});
  }
}
