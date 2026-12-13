// The PC settings: see nbajam_settings.h.
//
// Each row stands for one setting (a cvar, saved in nbajam.toml) with a few values in plain
// words. Live rows set the cvar at once; the fullscreen row sets it on the UI thread's next turn
// (it changes the window, and the menu calls in the middle of drawing); restart rows keep the
// running value: the row shows the choice, the file holds it, and the runtime uses it next start.
// The quality preset has no value of its own: it sets the rows kPresets names.
//
// Changing a video restart row writes video.pending beside nbajam.toml with the values the game
// runs with; the next start marks it as being tried and reaching the main menu removes it. A
// start that finds it already being tried means the last one never got to the menu (crash, hang,
// black screen), so those values go back. (As in the NHL port.)

#include "nbajam_settings.h"

#include "nbajam_mods.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include <dock/dock_performance.h>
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
#include <xinput.h>
#endif

namespace nbajam {
namespace {

// --- The rows ----------------------------------------------------------------------------

// kPreset: no value of its own; sets the rows kPresets names.
enum class Apply { kLive, kUiThread, kRestart, kPreset };

struct Row {
  std::string section;
  std::string label;
  std::string help;
  std::string cvar;
  Apply apply;
  std::vector<std::string> labels;  // shown, in the row's order
  std::vector<std::string> values;  // the cvar value of each
  int32_t default_choice = 0;
  // Video: the boot key puts it back to its default, and a restart row's change is rolled back
  // after a start that failed.
  bool video = false;
  bool confirm = false;          // a change asks to be kept (it can leave the screen black)
  bool restorable = true;        // Restore defaults changes it
  bool quoted = false;           // a string setting (TOML value in quotes)
  int32_t pending = -1;          // restart rows: the choice saved for next time
  // UI thread rows: the choice asked for until the UI thread applies it (the menu reads the row
  // again at once).
  int32_t requested = -1;
};

Row MakeRow(std::string section, std::string label, std::string help, std::string cvar,
            Apply apply, std::vector<std::string> labels, std::vector<std::string> values,
            int32_t default_choice) {
  Row row;
  row.section = std::move(section);
  row.label = std::move(label);
  row.help = std::move(help);
  row.cvar = std::move(cvar);
  row.apply = apply;
  row.labels = std::move(labels);
  row.values = std::move(values);
  row.default_choice = default_choice;
  return row;
}

std::vector<Row> MakeRows() {
  std::vector<Row> rows;
  auto video = [&rows](Row row) {
    row.video = true;
    rows.push_back(std::move(row));
    return &rows.back();
  };

  video(MakeRow("Display", "Window",
                "Windowed keeps the game in a window you can move and size. Fullscreen covers "
                "the whole display.",
                "fullscreen", Apply::kUiThread, {"Windowed", "Fullscreen"}, {"false", "true"}, 1))
      ->confirm = true;
  video(MakeRow("Display", "VSync",
                "On waits for the display before showing each frame, so the picture doesn't "
                "tear.",
                "vsync", Apply::kLive, {"Off", "On"}, {"false", "true"}, 1));
  video(MakeRow("Display", "Picture shape",
                "Keep 16:9 adds black bars on a display of another shape, so nothing is "
                "stretched.",
                "present_letterbox", Apply::kLive, {"Keep 16:9", "Stretch to fill"},
                {"true", "false"}, 0));
  video(MakeRow("Display", "Frame rate",
                "The game plays at its normal speed at any rate. Match display follows the "
                "display's refresh rate, or a frame cap set in the graphics driver, up to 240.",
                "frame_rate", Apply::kRestart, {"60 fps", "120 fps", "144 fps", "Match display"},
                {"60", "120", "144", "0"}, 0));

  video(MakeRow("Graphics", "Quality preset",
                "Sets Resolution, Anti-aliasing and Texture filtering together. Low draws at "
                "720p, as on the Xbox 360; High at 2160p.",
                "", Apply::kPreset, {"Low", "Medium", "High"}, {}, 0));
  video(MakeRow("Graphics", "Resolution",
                "The size the game draws at, whatever the window's size. Higher is sharper and "
                "needs a faster graphics card.",
                "resolution_scale", Apply::kRestart, {"720p", "1440p", "2160p"},
                {"1", "2", "3"}, 0));
  video(MakeRow("Graphics", "Anti-aliasing",
                "Smooths jagged edges. Lower it first on a slower graphics card.",
                "msaa_max_samples", Apply::kRestart, {"Off", "2x", "4x"}, {"1", "2", "4"}, 2));
  video(MakeRow("Graphics", "Texture filtering",
                "Keeps the court and the crowd sharp when seen at an angle.",
                "anisotropic_override", Apply::kLive, {"Off", "4x", "8x", "16x"},
                {"0", "3", "4", "5"}, 1));

  // The Edition row goes first in Game when there are mods (AddEditionRow).
  rows.push_back(MakeRow("Game", "Intro",
                         "Skip goes straight to the title screen, about 3 seconds after the game "
                         "starts instead of 18.",
                         "skip_intro", Apply::kRestart, {"Play", "Skip"}, {"false", "true"}, 0));
  rows.push_back(MakeRow("Game", "Button prompts",
                         "Automatic shows PlayStation buttons when a PlayStation controller is "
                         "connected as the game starts; this menu's follow the controller.",
                         "button_prompts", Apply::kRestart, {"Automatic", "Xbox", "PlayStation"},
                         {"auto", "xbox", "playstation"}, 0));
  rows.back().quoted = true;
  rows.push_back(MakeRow("Game", "Discord status",
                         "Shows what you're playing on your Discord profile while Discord runs "
                         "on this PC.",
                         "discord_presence", Apply::kLive, {"Off", "On"}, {"false", "true"}, 1));
  return rows;
}

std::mutex g_mutex;
std::vector<Row> g_rows = MakeRows();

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
constexpr int32_t kPresetCount = 3;

std::filesystem::path g_config_path;
std::filesystem::path g_pending_path;
std::function<void(std::function<void()>)> g_ui_thread;
std::string g_notice;  // a rollback or a reset at startup, for a notice
std::vector<std::string> g_edition_credits;  // per choice of the Edition row
bool g_menu_reached = false;

Row* RowByCvar(std::string_view cvar) {
  for (auto& row : g_rows) {
    if (row.cvar == cvar) {
      return &row;
    }
  }
  return nullptr;
}

// Set on the command line: the menu shows the value but can't change it.
bool Locked(const Row& row) {
  return !row.cvar.empty() && row.cvar != "mod" &&  // a restart drops --mod (RestartGame)
         rex::cvar::GetFlagSource(row.cvar) == rex::cvar::Source::kCommandLine;
}

int32_t CurrentChoice(const Row& row);

// The preset the rows it sets match, else -1 (shown as Custom).
int32_t PresetChoice() {
  for (int32_t preset = 0; preset < kPresetCount; ++preset) {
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
  return -1;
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
// removes the key's line; the rest of the file is left alone. Returns whether it was written.
bool WriteConfigLine(std::string_view key, std::optional<std::string_view> toml_value) {
  if (g_config_path.empty()) {
    return false;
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
      REXLOG_WARN("settings: can't write {}", temp.string());
      return false;
    }
    for (const auto& l : lines) {
      out << l << (crlf ? "\r\n" : "\n");
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, g_config_path, ec);
  if (ec) {
    REXLOG_WARN("settings: can't replace {}: {}", g_config_path.string(), ec.message());
    return false;
  }
  return true;
}

std::string Toml(const Row& row, std::string_view value) {
  return row.quoted ? fmt::format("\"{}\"", value) : std::string(value);
}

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

// Caller holds g_mutex. Records the running values of the video restart rows changed this
// session; no file once none differs from what the game runs with.
void UpdatePending() {
  if (g_pending_path.empty()) {
    return;
  }
  PendingFile file;
  for (const auto& row : g_rows) {
    if (row.pending >= 0 && row.video) {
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
// to on_ui_thread. Returns an empty string, or what went wrong.
std::string SetChoice(Row& row, int32_t choice, std::vector<std::function<void()>>& on_ui_thread) {
  if (choice < 0 || choice >= static_cast<int32_t>(row.values.size()) ||
      choice == CurrentChoice(row) || Locked(row)) {
    return {};
  }
  const std::string value = row.values[choice];
  REXLOG_INFO("settings: {} = {}{}", row.label, row.labels[choice],
              row.apply == Apply::kRestart ? " (next start)" : "");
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
      return {};
  }
  if (!WriteConfigLine(row.cvar, Toml(row, value))) {
    return "Couldn't save to nbajam.toml";
  }
  return {};
}

// Caller holds g_mutex.
std::string SetRow(Row& row, int32_t choice, std::vector<std::function<void()>>& on_ui_thread) {
  if (row.apply != Apply::kPreset) {
    return SetChoice(row, choice, on_ui_thread);
  }
  if (choice < 0 || choice >= kPresetCount || choice == PresetChoice()) {
    return {};
  }
  REXLOG_INFO("settings: {} = {}", row.label, row.labels[choice]);
  std::string error;
  for (const auto& setting : kPresets) {
    if (Row* other = RowByCvar(setting.cvar)) {
      for (size_t i = 0; i < other->values.size(); ++i) {
        if (other->values[i] == std::string_view(setting.values[choice])) {
          if (auto e = SetChoice(*other, static_cast<int32_t>(i), on_ui_thread); !e.empty()) {
            error = std::move(e);
          }
        }
      }
    }
  }
  return error;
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

// The Edition row: the mod to play (the `mod` setting, read at startup) or the original game,
// if any mods are there. It goes first in the Game section.
void AddEditionRow() {
  const auto mods = InstalledMods();
  if (mods.empty()) {
    return;
  }
  Row row = MakeRow("Game", "Edition", "", "mod", Apply::kRestart, {"Original"}, {""}, 0);
  row.quoted = true;
  row.restorable = false;
  g_edition_credits.push_back("the original game");
  for (const auto& mod : mods) {
    // The value well holds a short name: a long one shows as its folder name.
    row.labels.push_back(mod.name.size() <= 24 ? mod.name : mod.id);
    row.values.push_back(mod.id);
    g_edition_credits.push_back(ModCredit(mod));
  }
  const auto game = std::find_if(g_rows.begin(), g_rows.end(),
                                 [](const Row& r) { return r.section == "Game"; });
  g_rows.insert(game, std::move(row));
}

}  // namespace

void SetSettingsConfigPath(const std::filesystem::path& path) {
  std::lock_guard lock(g_mutex);
  g_config_path = path;
  g_pending_path = path.empty() ? path : path.parent_path() / "video.pending";
}

void StartSettings() {
  std::lock_guard lock(g_mutex);
  AddEditionRow();
  // The GPU plugin's settings (resolution_scale, msaa_max_samples) register only once it loads,
  // after this; until then the runtime holds the values it parsed from the file, so the file is
  // fixed and read again rather than the settings set.
  if (BootKeyHeld()) {
    for (const auto& row : g_rows) {
      if (row.apply != Apply::kPreset && row.video) {
        WriteConfigLine(row.cvar, Toml(row, row.values[row.default_choice]));
      }
    }
    rex::cvar::LoadConfig(g_config_path);
    rex::cvar::ClearPendingRestartFlags();
    RemovePending();
    g_notice = "Video settings are back to their defaults.";
    REXLOG_WARN("settings: boot key held, video settings back to their defaults");
    return;
  }
  auto file = ReadPending();
  if (!file) {
    return;
  }
  if (!file->trying) {
    file->trying = true;
    WritePending(*file);
    REXLOG_INFO("settings: starting with changed video settings; they stay once the main menu "
                "shows");
    return;
  }
  // The last start with these settings never reached the main menu.
  for (const auto& [key, value] : file->values) {
    WriteConfigLine(key, value);
    REXLOG_WARN("settings: the last start never reached the main menu; {} back to {}", key,
                value);
  }
  rex::cvar::LoadConfig(g_config_path);
  rex::cvar::ClearPendingRestartFlags();
  RemovePending();
  g_notice = "The last start with the new video settings failed, so they were put back.";
}

void SetSettingsUiThreadCaller(std::function<void(std::function<void()>)> caller) {
  std::lock_guard lock(g_mutex);
  g_ui_thread = std::move(caller);
}

void NoteScreenForSettings(std::string_view screen) {
  if (screen != "Menus/MainMenu") {
    return;
  }
  std::lock_guard lock(g_mutex);
  if (g_menu_reached) {
    return;
  }
  g_menu_reached = true;
  if (const auto file = ReadPending(); file && file->trying) {
    RemovePending();
    REXLOG_INFO("settings: main menu reached; the changed video settings stay");
  }
}

void SaveSetting(std::string_view key, std::string_view toml_value) {
  std::lock_guard lock(g_mutex);
  WriteConfigLine(key, toml_value);
}

std::string TakeSettingsNotice() {
  std::lock_guard lock(g_mutex);
  return std::exchange(g_notice, {});
}

std::vector<dock::SettingRow> SettingsRows(std::function<void(std::string)> show_status) {
  std::lock_guard lock(g_mutex);
  std::vector<dock::SettingRow> rows;
  for (Row& row : g_rows) {
    dock::SettingRow out;
    out.section = row.section;
    out.label = row.label;
    out.help = row.help;
    out.choices = row.labels;
    out.next_start = row.apply == Apply::kRestart;
    out.confirm = row.confirm;
    Row* r = &row;  // g_rows doesn't change size after StartSettings
    out.current = [r] {
      std::lock_guard lock(g_mutex);
      return int(CurrentChoice(*r));
    };
    out.choose = [r](int choice) {
      std::vector<std::function<void()>> on_ui_thread;
      std::string error;
      {
        std::lock_guard lock(g_mutex);
        error = SetRow(*r, choice, on_ui_thread);
      }
      RunOnUiThread(on_ui_thread);
      return error;
    };
    if (!row.cvar.empty()) {
      out.locked = [r] { return Locked(*r); };
    }
    if (row.cvar == "mod") {
      const int32_t now = CurrentChoice(row);
      out.help = fmt::format("The original game or a mod, each with its own saves. Playing {}.",
                             now >= 0 && now < int32_t(g_edition_credits.size())
                                 ? g_edition_credits[now]
                                 : "a mod");
    }
    rows.push_back(std::move(out));
  }

  // Dock UI's performance overlay, which F9 also cycles. Saved, so it comes back next start.
  dock::SettingRow overlay;
  overlay.section = "Display";
  overlay.label = "Performance overlay";
  overlay.help = "A frame counter in the corner, or a window with a frame time graph, pacing and "
                 "input latency. F9 switches between them during play.";
  overlay.choices = {"Off", "Frame counter", "Full window"};
  overlay.current = [] {
    return std::clamp(std::atoi(rex::cvar::GetFlagByName("performance_overlay").c_str()), 0, 2);
  };
  overlay.choose = [](int choice) {
    const std::string value = std::to_string(choice);
    rex::cvar::SetFlagByName("performance_overlay", value);  // the row reads it back at once
    std::vector<std::function<void()>> work{
        [choice] { dock::SetPerformanceOverlay(static_cast<dock::DebugMode>(choice)); }};
    RunOnUiThread(work);
    std::lock_guard lock(g_mutex);
    return WriteConfigLine("performance_overlay", value)
               ? std::string()
               : std::string("Couldn't save it to nbajam.toml");
  };
  rows.push_back(std::move(overlay));

  dock::SettingRow restart;
  restart.section = "Game";
  restart.label = "Restart the game";
  restart.help = "Starts the game again, so the changes marked Next start apply. A match in "
                 "progress is lost.";
  restart.button = "Restart now";
  restart.press = [show_status = std::move(show_status)] {
    if (!RestartGame() && show_status) {
      show_status("The game can't restart itself here: close it and start it again.");
    }
  };
  rows.push_back(std::move(restart));
  return rows;
}

std::string RestoreDefaultSettings() {
  std::vector<std::function<void()>> on_ui_thread;
  std::string error;
  {
    std::lock_guard lock(g_mutex);
    REXLOG_INFO("settings: back to the defaults");
    for (auto& row : g_rows) {
      if (row.apply != Apply::kPreset && row.restorable) {
        if (auto e = SetChoice(row, row.default_choice, on_ui_thread); !e.empty()) {
          error = std::move(e);
        }
      }
    }
  }
  RunOnUiThread(on_ui_thread);
  return error;
}

}  // namespace nbajam
