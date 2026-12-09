// Mods: see nbajam_mods.h and docs/MODS.md.

#include "nbajam_mods.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

#include <fmt/format.h>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/devices/host_path_entry.h>
#include <rex/filesystem/devices/null_device.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/runtime.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")  // CommandLineToArgvW
#endif

REXCVAR_DEFINE_STRING(mod, "", "NBAJam/Mods",
                      "Mod to play: a folder name under mods/ (empty = the base game)");

namespace nbajam {
namespace {

std::vector<ModInfo> g_stack;  // the running mods, lowest first; empty for the base game
std::filesystem::path g_saves;  // where their saves go
std::vector<std::string> g_errors;
std::vector<std::string> g_notes;
std::string g_restart_note;  // set by WaitForPreviousRun, logged by LogModStatus

// A mod that goes on a mod that goes on ... at most this deep.
constexpr size_t kMaxStack = 4;

// A folder name only: nothing that could reach outside mods/, nor a name Windows refuses.
bool IsValidId(std::string_view id) {
  if (id.empty() || id == "." || id == ".." || id.back() == '.' || id.back() == ' ') {
    return false;
  }
  for (char c : id) {
    if (std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos ||
        static_cast<unsigned char>(c) < 0x20) {
      return false;
    }
  }
  return true;
}

// The `mods` folder next to the exe, or in the first folder above it that has one.
std::optional<std::filesystem::path> FindModsFolder() {
  std::error_code ec;
  for (auto dir = rex::filesystem::GetExecutableFolder(); !dir.empty();
       dir = dir.parent_path()) {
    if (std::filesystem::is_directory(dir / "mods", ec)) {
      return dir / "mods";
    }
    if (dir == dir.parent_path()) {
      break;
    }
  }
  return std::nullopt;
}

// The setting has to be known before the SDK reads nbajam.toml, which happens
// after the paths are fixed. The command line has already been read; if it
// didn't name a mod, look in the settings file.
std::string ChosenModId(const std::filesystem::path& config_path) {
  std::string id = REXCVAR_GET(mod);
  if (!id.empty() || config_path.empty()) {
    return id;
  }
  std::error_code ec;
  if (!std::filesystem::exists(config_path, ec)) {
    return id;
  }
  try {
    auto config = toml::parse_file(config_path.string());
    if (auto value = config["mod"].value<std::string>()) {
      id = *value;
    }
  } catch (const toml::parse_error& err) {
    // The SDK reports parse errors when it loads the file itself.
    (void)err;
  }
  return id;
}

// name, version, author, base and saves from a mod.toml.
void ReadModFields(const toml::table& table, ModInfo& mod) {
  mod.name = table["name"].value_or(mod.name);
  mod.version = table["version"].value_or(std::string());
  mod.author = table["author"].value_or(std::string());
  mod.base = table["base"].value_or(std::string());
  mod.saves = table["saves"].value_or(std::string());
}

void ReadModToml(ModInfo& mod) {
  const auto path = mod.root / "mod.toml";
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    g_notes.push_back(fmt::format("mods: '{}' has no mod.toml; using its folder name", mod.id));
    return;
  }
  try {
    ReadModFields(toml::parse_file(path.string()), mod);
  } catch (const toml::parse_error& err) {
    g_errors.push_back(fmt::format("mods: can't read {}: {}", path.string(), err.what()));
  }
}

using rex::X_STATUS;  // the X_STATUS_* macros name it bare

// A folder of the layered drive (below). It isn't a host path entry, so the VFS doesn't check
// that a file opened in it sits on disk next to the folder: in a layered folder each file can
// come from a different layer.
class OverlayDirFile : public rex::filesystem::File {
 public:
  using File::File;
  void Destroy() override { delete this; }
  rex::X_STATUS ReadSync(std::span<uint8_t>, size_t, size_t* out_bytes_read) override {
    if (out_bytes_read) {
      *out_bytes_read = 0;
    }
    return X_STATUS_FILE_IS_A_DIRECTORY;
  }
  rex::X_STATUS WriteSync(std::span<const uint8_t>, size_t, size_t* out_bytes_written) override {
    if (out_bytes_written) {
      *out_bytes_written = 0;
    }
    return X_STATUS_ACCESS_DENIED;
  }
};

class OverlayDirEntry : public rex::filesystem::Entry {
 public:
  OverlayDirEntry(rex::filesystem::Device* device, rex::filesystem::Entry* parent,
                  std::string_view path, const rex::filesystem::FileInfo* info)
      : Entry(device, parent, path) {
    attributes_ = rex::filesystem::kFileAttributeDirectory;
    if (info) {
      create_timestamp_ = info->create_timestamp;
      access_timestamp_ = info->access_timestamp;
      write_timestamp_ = info->write_timestamp;
    }
  }
  rex::X_STATUS Open(uint32_t desired_access, rex::filesystem::File** out_file) override {
    *out_file = new OverlayDirFile(desired_access, this);
    return X_STATUS_SUCCESS;
  }
  void AddChild(rex::filesystem::Entry* entry) { children_.emplace_back(entry); }
};

// A drive made of folders laid over each other (the game's, then the mods, then files made at
// startup): one tree of every layer's folders and files, where a file comes from the last layer
// that has it. Needed because the game only checks UPDATE: for some folders (bigs, genbigs,
// config, fe, scrape, data\common); the database, strings and boot screens are read from the
// game drive alone. UPDATE: is layered the same way, from the lowest mod up.
//
// It has to be one tree: the game opens folders, then files relative to the folder's entry, so
// a lookup that only answered whole paths would never be asked.
class LayeredDevice : public rex::filesystem::HostPathDevice {
 public:
  LayeredDevice(std::string_view mount_path, std::vector<std::filesystem::path> roots)
      : HostPathDevice(mount_path, roots.front(), true), roots_(std::move(roots)) {}

  bool Initialize() override {
    std::error_code ec;
    if (!std::filesystem::is_directory(roots_.front(), ec)) {
      return false;
    }
    auto* root = new OverlayDirEntry(this, nullptr, "", nullptr);
    root_.reset(root);
    Populate(root, roots_);
    return true;
  }

  void Dump(rex::string::StringBuffer* string_buffer) override {
    auto global_lock = global_critical_region_.Acquire();
    root_->Dump(string_buffer, 0);
  }

  rex::filesystem::Entry* ResolvePath(const std::string_view path) override {
    return root_->ResolvePath(path);
  }

  // Files of the first layer that a later one replaces.
  size_t replaced() const { return replaced_; }

 private:
  struct Source {
    rex::filesystem::FileInfo info;
    std::vector<std::filesystem::path> paths;  // per layer; empty where it lacks this name
  };

  static std::string Lower(const std::filesystem::path& name) {
    std::string s = rex::path_to_utf8(name);
    for (auto& c : s) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
  }

  // dirs: this folder in each layer, empty where a layer doesn't have it.
  void Populate(OverlayDirEntry* dir, const std::vector<std::filesystem::path>& dirs) {
    std::map<std::string, Source> children;
    for (size_t layer = 0; layer < dirs.size(); ++layer) {
      if (dirs[layer].empty()) {
        continue;
      }
      for (auto& info : rex::filesystem::ListFiles(dirs[layer])) {
        auto& src = children[Lower(info.name)];
        if (src.paths.empty()) {
          src.paths.resize(dirs.size());
          src.info = info;
        } else if (info.type != src.info.type) {
          continue;  // a file in one layer, a folder in another: the lower one stays
        } else if (info.type == rex::filesystem::FileInfo::Type::kFile) {
          src.info.total_size = info.total_size;
          src.info.write_timestamp = info.write_timestamp;
          if (!src.paths[0].empty() && layer > 0) {
            ++replaced_;
          }
        }
        src.paths[layer] = dirs[layer] / info.name;
      }
    }
    for (auto& [key, src] : children) {
      if (src.info.type == rex::filesystem::FileInfo::Type::kDirectory) {
        auto path = rex::string::utf8_join_guest_paths(dir->path(), rex::path_to_utf8(src.info.name));
        auto* child = new OverlayDirEntry(this, dir, path, &src.info);
        dir->AddChild(child);
        Populate(child, src.paths);
      } else {
        std::filesystem::path host;
        for (const auto& path : src.paths) {
          if (!path.empty()) {
            host = path;
          }
        }
        dir->AddChild(rex::filesystem::HostPathEntry::Create(this, dir, host, src.info));
      }
    }
  }

  std::vector<std::filesystem::path> roots_;
  std::unique_ptr<rex::filesystem::Entry> root_;
  size_t replaced_ = 0;
};

constexpr std::string_view kGameDevice = "\\Device\\Harddisk0\\Partition1";
constexpr std::string_view kNullDevice = "\\Device\\Harddisk0";
constexpr std::string_view kUpdateDevice = "\\Device\\Harddisk0\\PartitionUpdate";

// Puts device in place of whatever is mounted at its path. The VFS takes the first device whose
// mount path starts the path, so a drive on \Device\Harddisk0 has to come before the
// runtime's catch-all null device there: that is re-added after.
bool ReplaceDevice(rex::filesystem::VirtualFileSystem* vfs, std::string_view mount,
                   std::unique_ptr<rex::filesystem::Device> device) {
  vfs->UnregisterDevice(mount);
  const bool had_null = vfs->UnregisterDevice(kNullDevice);
  const bool ok = vfs->RegisterDevice(std::move(device));
  if (had_null) {
    auto null_device = std::make_unique<rex::filesystem::NullDevice>(
        std::string(kNullDevice), std::initializer_list<std::string>{"\\Partition0", "\\Cache0", "\\Cache1"});
    if (null_device->Initialize()) {
      vfs->RegisterDevice(std::move(null_device));
    }
  }
  return ok;
}

bool ContainsNoCase(std::string_view text, std::string_view word) {
  if (word.empty()) {
    return false;
  }
  return std::search(text.begin(), text.end(), word.begin(), word.end(), [](char a, char b) {
           return std::tolower(static_cast<unsigned char>(a)) ==
                  std::tolower(static_cast<unsigned char>(b));
         }) != text.end();
}

// The game's Credits page (data/common/config/credits.txt, '%' starting a heading) with a
// section on top for each running mod its credits don't already name: the mod's name and
// "Created by <author>". The PS3 mods credit themselves there. Written to the cache, laid out like
// the game, and that folder returned; empty when no mod needs it.
std::filesystem::path WriteCredits(rex::Runtime* runtime, const std::filesystem::path& game_root) {
  if (g_stack.empty() || runtime->cache_root().empty()) {
    return {};
  }
  const auto relative = std::filesystem::path("data") / "common" / "config" / "credits.txt";
  // The credits the game would show: the highest mod's that has them, else the game's.
  auto source = game_root / relative;
  std::error_code ec;
  for (const auto& mod : g_stack) {
    if (std::filesystem::is_regular_file(mod.root / relative, ec)) {
      source = mod.root / relative;
    }
  }
  std::ifstream in(source, std::ios::binary);
  if (!in) {
    REXLOG_WARN("mods: can't read {}, so the Credits page doesn't credit the mod", source.string());
    return {};
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  std::string credits;
  std::vector<std::string> credited;
  for (auto it = g_stack.rbegin(); it != g_stack.rend(); ++it) {
    if (ContainsNoCase(text, it->author.empty() ? it->name : it->author)) {
      continue;
    }
    credits += it->author.empty()
                   ? "%Mod" + eol + eol + it->name + eol + eol + eol
                   : "%" + it->name + eol + eol + "Created by " + it->author + eol + eol + eol;
    credited.push_back(ModCredit(*it));
  }
  const auto out = runtime->cache_root() / "mods" / rex::to_path(g_stack.back().id);
  const auto file = out / relative;
  if (credits.empty()) {
    std::filesystem::remove(file, ec);
    return {};
  }
  credits += text;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  if (!f.write(credits.data(), static_cast<std::streamsize>(credits.size()))) {
    REXLOG_ERROR("mods: can't write {}", file.string());
    return {};
  }
  for (const auto& name : credited) {
    REXLOG_INFO("mods: the Credits page credits {}", name);
  }
  return out;
}

}  // namespace

void OverlayGameDrive(rex::Runtime* runtime, const std::filesystem::path& generated) {
  if ((g_stack.empty() && generated.empty()) || !runtime || !runtime->file_system()) {
    return;
  }
  auto* vfs = runtime->file_system();
  const auto game_root = std::filesystem::absolute(runtime->game_data_root());
  // Files made at startup, over the game's and the mods' own.
  std::vector<std::filesystem::path> made;
  if (!generated.empty()) {
    made.push_back(generated);
  }
  if (auto credits = WriteCredits(runtime, game_root); !credits.empty()) {
    made.push_back(std::move(credits));
  }
  std::vector<std::filesystem::path> layers{game_root};
  for (const auto& mod : g_stack) {
    layers.push_back(mod.root);
  }
  layers.insert(layers.end(), made.begin(), made.end());
  auto device = std::make_unique<LayeredDevice>(kGameDevice, layers);
  if (!device->Initialize()) {
    REXLOG_ERROR("mods: can't lay {} over the game drive", layers.back().string());
    return;
  }
  const size_t replaced = device->replaced();
  ReplaceDevice(vfs, kGameDevice, std::move(device));
  if (g_stack.empty()) {
    return;
  }
  REXLOG_INFO("mods: '{}' laid over the game drive ({} of the game's files replaced)",
              g_stack.back().id, replaced);
  // The game looks for some files on UPDATE: first, so that is the mods (the lowest is already
  // there, from update_data_root) with the others and the files made at startup over it.
  std::vector<std::filesystem::path> update_layers;
  for (const auto& mod : g_stack) {
    update_layers.push_back(mod.root);
  }
  update_layers.insert(update_layers.end(), made.begin(), made.end());
  if (update_layers.size() > 1) {
    auto update = std::make_unique<LayeredDevice>(kUpdateDevice, update_layers);
    if (!update->Initialize() || !ReplaceDevice(vfs, kUpdateDevice, std::move(update))) {
      REXLOG_ERROR("mods: can't lay {} over UPDATE:", update_layers.back().string());
    }
  }
}

namespace {

// mods/<id> and its mod.toml; false (with the reason kept for the log) if it can't be played.
bool LoadMod(const std::filesystem::path& mods, const std::string& id, ModInfo& mod) {
  if (!IsValidId(id)) {
    g_errors.push_back(fmt::format("mods: '{}' is not a mod folder name; playing the base game", id));
    return false;
  }
  mod.id = id;
  mod.name = id;
  mod.root = mods / rex::to_path(id);
  std::error_code ec;
  if (!std::filesystem::is_directory(mod.root, ec)) {
    g_errors.push_back(fmt::format("mods: {} not found; playing the base game", mod.root.string()));
    return false;
  }
  if (!std::filesystem::is_directory(mod.root / "data", ec) &&
      !std::filesystem::is_directory(mod.root / "textures", ec)) {
    g_notes.push_back(fmt::format(
        "mods: '{}' has no data or textures folder, so it changes nothing; its files belong "
        "under data/ (and textures under textures/)", id));
  }
  ReadModToml(mod);
  return true;
}

}  // namespace

void ConfigureModPaths(rex::PathConfig& paths) {
  const std::string id = ChosenModId(paths.config_path);
  if (id.empty()) {
    return;
  }
  const auto mods = FindModsFolder();
  if (!mods) {
    g_errors.push_back(fmt::format(
        "mods: no mods folder next to the game; can't play '{}', playing the base game", id));
    return;
  }
  // The chosen mod and the ones it goes on, lowest first.
  std::vector<ModInfo> stack;
  for (std::string next = id; !next.empty();) {
    if (std::any_of(stack.begin(), stack.end(), [&](const ModInfo& m) { return m.id == next; })) {
      g_errors.push_back(fmt::format(
          "mods: '{}' goes on itself (through '{}'); playing the base game", next, stack.front().id));
      return;
    }
    if (stack.size() == kMaxStack) {
      g_errors.push_back(fmt::format(
          "mods: '{}' goes on more than {} mods; playing the base game", id, kMaxStack));
      return;
    }
    ModInfo mod;
    if (!LoadMod(*mods, next, mod)) {
      if (!stack.empty()) {
        g_errors.push_back(fmt::format("mods: '{}' goes on '{}', which can't be played",
                                       stack.front().id, next));
      }
      return;
    }
    next = mod.base;
    stack.insert(stack.begin(), std::move(mod));
  }

  // Saves go where the highest mod that says so puts them, else under the lowest mod's name.
  std::string saves = stack.front().id;
  for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
    if (!it->saves.empty()) {
      if (IsValidId(it->saves)) {
        saves = it->saves;
      } else {
        g_errors.push_back(fmt::format("mods: saves = \"{}\" in '{}' is not a folder name; saves go in '{}'",
                                       it->saves, it->id, saves));
      }
      break;
    }
  }

  paths.update_data_root = stack.front().root;
  // Saves apart from the base game's; the shader cache (cache_root, already
  // resolved from the base folder) stays shared.
  paths.user_data_root = paths.user_data_root / "mods" / rex::to_path(saves);
  g_saves = paths.user_data_root;
  g_stack = std::move(stack);
}

void LogModStatus() {
  if (!g_restart_note.empty()) {
    REXLOG_INFO("{}", g_restart_note);
  }
  for (const auto& message : g_errors) {
    REXLOG_ERROR("{}", message);
  }
  for (const auto& message : g_notes) {
    REXLOG_WARN("{}", message);
  }
  for (auto it = g_stack.rbegin(); it != g_stack.rend(); ++it) {
    REXLOG_INFO("mods: {} '{}'{}{} from {}", it == g_stack.rbegin() ? "playing" : "on top of",
                it->name, it->version.empty() ? "" : " v" + it->version,
                it->author.empty() ? "" : " by " + it->author, it->root.string());
  }
  if (!g_stack.empty()) {
    REXLOG_INFO("mods: saves in {}", g_saves.string());
  }
}

std::vector<ModInfo> InstalledMods() {
  std::vector<ModInfo> mods;
  const auto folder = FindModsFolder();
  if (!folder) {
    return mods;
  }
  std::error_code ec;
  for (const auto& entry : std::filesystem::directory_iterator(*folder, ec)) {
    const std::string id = entry.path().filename().string();
    if (!entry.is_directory(ec) || !IsValidId(id)) {
      continue;
    }
    // A mod being added (mod_import.py's .unpacking-<pid> and <id>.importing) isn't one yet.
    if (id.front() == '.' || id.ends_with(".importing")) {
      continue;
    }
    ModInfo mod;
    mod.id = id;
    mod.name = id;
    mod.root = entry.path();
    if (std::filesystem::exists(mod.root / "mod.toml", ec)) {
      try {
        ReadModFields(toml::parse_file((mod.root / "mod.toml").string()), mod);
      } catch (const toml::parse_error&) {
        // Reported when the mod is chosen and started.
      }
    }
    mods.push_back(std::move(mod));
  }
  std::sort(mods.begin(), mods.end(),
            [](const ModInfo& a, const ModInfo& b) { return a.name < b.name; });
  return mods;
}

const ModInfo* ActiveMod() {
  return g_stack.empty() ? nullptr : &g_stack.back();
}

const std::vector<ModInfo>& ActiveMods() {
  return g_stack;
}

std::string ModCredit(const ModInfo& mod) {
  return mod.author.empty() ? mod.name : mod.name + " by " + mod.author;
}

std::string WindowTitle() {
  if (g_stack.empty()) {
    return "NBA Jam OFE+";
  }
  const auto& mod = g_stack.back();
  return mod.version.empty() ? mod.name : mod.name + " v" + mod.version;
}

// --- Restarting into another edition --------------------------------------------------------

namespace {

std::mutex g_restart_mutex;
std::function<void()> g_closer;
bool g_restarting = false;

#ifdef _WIN32
// The process id of the run that started this one, in the environment it passes on.
constexpr const wchar_t* kRestartAfterVar = L"NBAJAM_RESTART_AFTER";
// How long a restarted game waits for the old one to end before giving up.
constexpr DWORD kRestartWaitMs = 30000;

// One argument as CommandLineToArgvW reads it back.
std::wstring QuoteArg(const std::wstring& arg) {
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    return arg;
  }
  std::wstring out = L"\"";
  for (auto it = arg.begin();; ++it) {
    size_t backslashes = 0;
    while (it != arg.end() && *it == L'\\') {
      ++it;
      ++backslashes;
    }
    if (it == arg.end()) {
      out.append(backslashes * 2, L'\\');  // doubled before the closing quote
      break;
    }
    out.append(*it == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
    out.push_back(*it);
  }
  out.push_back(L'"');
  return out;
}

// This run's command line for the next: the exe's full path, then its arguments less any
// --mod (as --mod=<id> or --mod <id>), which would beat the choice saved in nbajam.toml.
std::wstring RestartCommandLine() {
  std::wstring exe(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (n == 0) {
      return {};
    }
    if (n < exe.size()) {
      exe.resize(n);
      break;
    }
    exe.resize(exe.size() * 2);
  }
  std::wstring line = QuoteArg(exe);
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) {
    return line;
  }
  for (int i = 1; i < argc; ++i) {
    const std::wstring_view arg(argv[i]);
    if (arg.starts_with(L"--mod=")) {
      continue;
    }
    if (arg == L"--mod") {
      i += (i + 1 < argc && !std::wstring_view(argv[i + 1]).starts_with(L"--")) ? 1 : 0;
      continue;
    }
    line += L' ';
    line += QuoteArg(std::wstring(arg));
  }
  LocalFree(argv);
  return line;
}
#endif

}  // namespace

void WaitForPreviousRun() {
#ifdef _WIN32
  wchar_t value[32];
  const DWORD n = GetEnvironmentVariableW(kRestartAfterVar, value, 32);
  if (n == 0 || n >= 32) {
    return;
  }
  SetEnvironmentVariableW(kRestartAfterVar, nullptr);  // not passed on any further
  const DWORD pid = std::wcstoul(value, nullptr, 10);
  HANDLE previous = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
  if (!previous) {
    g_restart_note = "restart: started by the last run, which had already ended";
    return;
  }
  const ULONGLONG start = GetTickCount64();
  const DWORD result = WaitForSingleObject(previous, kRestartWaitMs);
  CloseHandle(previous);
  if (result != WAIT_OBJECT_0) {
    // Two copies would share the saves; the old one is stuck, so this one goes.
    MessageBoxW(nullptr,
                L"The game couldn't restart into the edition you picked: the last run didn't "
                L"close. Close it and start the game again.",
                L"NBA Jam OFE+", MB_OK | MB_ICONWARNING);
    std::_Exit(1);
  }
  g_restart_note = fmt::format("restart: started by the last run, which took {} ms to end",
                               GetTickCount64() - start);
#endif
}

void SetGameCloser(std::function<void()> close) {
  std::lock_guard lock(g_restart_mutex);
  g_closer = std::move(close);
}

bool RestartGame() {
  std::function<void()> close;
  {
    std::lock_guard lock(g_restart_mutex);
    if (g_restarting) {
      return true;
    }
    if (!g_closer) {
      REXLOG_WARN("restart: the game can't close itself yet; restart it by hand");
      return false;
    }
    close = g_closer;
#ifdef _WIN32
    const std::wstring line = RestartCommandLine();
    if (line.empty()) {
      REXLOG_ERROR("restart: can't find the game's own path; restart it by hand");
      return false;
    }
    SetEnvironmentVariableW(kRestartAfterVar, std::to_wstring(GetCurrentProcessId()).c_str());
    std::wstring mutable_line = line;  // CreateProcessW may write to it
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    const BOOL started = CreateProcessW(nullptr, mutable_line.data(), nullptr, nullptr, FALSE, 0,
                                        nullptr, nullptr, &startup, &info);
    SetEnvironmentVariableW(kRestartAfterVar, nullptr);
    if (!started) {
      REXLOG_ERROR("restart: can't start the game again (error {}); restart it by hand",
                   GetLastError());
      return false;
    }
    REXLOG_INFO("restart: started process {}, which waits for this one to close",
                info.dwProcessId);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    g_restarting = true;
#else
    REXLOG_WARN("restart: not done on this platform; restart the game by hand");
    return false;
#endif
  }
  close();
  return true;
}

}  // namespace nbajam
