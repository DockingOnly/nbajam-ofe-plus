// Mods: see nbajam_mods.h and docs/MODS.md.

#include "nbajam_mods.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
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
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_STRING(mod, "", "NBAJam/Mods",
                      "Mod to play: a folder name under mods/ (empty = the base game)");

namespace nbajam {
namespace {

std::optional<ModInfo> g_active;
std::vector<std::string> g_errors;
std::vector<std::string> g_notes;

// A folder name only: nothing that could reach outside mods/.
bool IsValidId(std::string_view id) {
  if (id.empty() || id == "." || id == "..") {
    return false;
  }
  for (char c : id) {
    if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) {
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

void ReadModToml(ModInfo& mod) {
  const auto path = mod.root / "mod.toml";
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    g_notes.push_back(fmt::format("mods: '{}' has no mod.toml; using its folder name", mod.id));
    return;
  }
  try {
    auto table = toml::parse_file(path.string());
    mod.name = table["name"].value_or(mod.name);
    mod.version = table["version"].value_or(std::string());
    mod.author = table["author"].value_or(std::string());
  } catch (const toml::parse_error& err) {
    g_errors.push_back(fmt::format("mods: can't read {}: {}", path.string(), err.what()));
  }
}

// The game's drive with the mod laid over it: one tree of the game's folders and files, where a
// file the mod also has points at the mod's copy. Needed because the game only checks UPDATE:
// for some folders (bigs, genbigs, config, fe, scrape, data\common); the database, strings and
// boot screens are read from the game drive alone.
//
// It has to be one tree: the game opens folders, then files relative to the folder's entry, so
// a lookup that only answered whole paths would never be asked. Folders keep the game's host
// path (the VFS checks a file exists next to its folder when opened by full path), so a file
// only the mod has is reachable on UPDATE: only, as before.
class OverlayDirEntry : public rex::filesystem::HostPathEntry {
 public:
  OverlayDirEntry(rex::filesystem::Device* device, rex::filesystem::Entry* parent,
                  std::string_view path, const std::filesystem::path& host_path,
                  const rex::filesystem::FileInfo* info)
      : HostPathEntry(device, parent, path, host_path) {
    attributes_ = rex::filesystem::kFileAttributeDirectory;
    if (info) {
      create_timestamp_ = info->create_timestamp;
      access_timestamp_ = info->access_timestamp;
      write_timestamp_ = info->write_timestamp;
    }
  }
  void AddChild(rex::filesystem::Entry* entry) { children_.emplace_back(entry); }
};

// A drive made of folders laid over each other (the game's or the mod's first, then what goes
// over it): one tree where each file comes from the last layer that has it. With replace_only,
// later layers only replace the first layer's files and add no names of their own.
//
// The VFS checks that a file it opens is still on disk as its folder's host path plus its name,
// and a folder's host path is that of the first layer that has it. So a later layer can't add
// files in a folder the first layer has, only replace them; the game drive's later layers only
// replace game files, and UPDATE: (the mod, whose folders lack most of the game's) is
// replace_only.
class LayeredDevice : public rex::filesystem::HostPathDevice {
 public:
  LayeredDevice(std::string_view mount_path, std::vector<std::filesystem::path> roots,
                bool replace_only = false)
      : HostPathDevice(mount_path, roots.front(), true),
        roots_(std::move(roots)),
        replace_only_(replace_only) {}

  bool Initialize() override {
    std::error_code ec;
    if (!std::filesystem::is_directory(roots_.front(), ec)) {
      return false;
    }
    auto* root = new OverlayDirEntry(this, nullptr, "", roots_.front(), nullptr);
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
        if (replace_only_ && layer > 0 && !children.contains(Lower(info.name))) {
          continue;
        }
        auto& src = children[Lower(info.name)];
        if (src.paths.empty()) {
          src.paths.resize(dirs.size());
          src.info = info;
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
        // Folders keep the first layer's host path that has them.
        std::filesystem::path host;
        for (const auto& path : src.paths) {
          if (!path.empty()) {
            host = path;
            break;
          }
        }
        auto path = rex::string::utf8_join_guest_paths(dir->path(), rex::path_to_utf8(src.info.name));
        auto* child = new OverlayDirEntry(this, dir, path, host, &src.info);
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
  bool replace_only_;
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

}  // namespace

void OverlayGameDrive(rex::Runtime* runtime, const std::filesystem::path& generated) {
  if ((!g_active && generated.empty()) || !runtime || !runtime->file_system()) {
    return;
  }
  auto* vfs = runtime->file_system();
  const auto game_root = std::filesystem::absolute(runtime->game_data_root());
  std::vector<std::filesystem::path> layers{game_root};
  if (g_active) {
    layers.push_back(g_active->root);
  }
  if (!generated.empty()) {
    layers.push_back(generated);
  }
  auto device = std::make_unique<LayeredDevice>(kGameDevice, layers);
  if (!device->Initialize()) {
    REXLOG_ERROR("mods: can't lay {} over the game drive", layers.back().string());
    return;
  }
  const size_t replaced = device->replaced();
  ReplaceDevice(vfs, kGameDevice, std::move(device));
  if (g_active) {
    REXLOG_INFO("mods: '{}' laid over the game drive ({} of the game's files replaced)",
                g_active->id, replaced);
  }
  // With a mod, the game looks for front-end files on UPDATE: first, so generated files replace
  // the mod's own copies there too. Ones the mod lacks stay off UPDATE: and come from the game
  // drive.
  if (g_active && !generated.empty()) {
    auto update = std::make_unique<LayeredDevice>(
        kUpdateDevice, std::vector<std::filesystem::path>{g_active->root, generated}, true);
    if (!update->Initialize() || !ReplaceDevice(vfs, kUpdateDevice, std::move(update))) {
      REXLOG_ERROR("mods: can't lay {} over UPDATE:", generated.string());
    }
  }
}

void ConfigureModPaths(rex::PathConfig& paths) {
  const std::string id = ChosenModId(paths.config_path);
  if (id.empty()) {
    return;
  }
  if (!IsValidId(id)) {
    g_errors.push_back(fmt::format("mods: '{}' is not a mod folder name; playing the base game", id));
    return;
  }
  const auto mods = FindModsFolder();
  if (!mods) {
    g_errors.push_back(fmt::format(
        "mods: no mods folder next to the game; can't play '{}', playing the base game", id));
    return;
  }
  ModInfo mod;
  mod.id = id;
  mod.name = id;
  mod.root = *mods / rex::to_path(id);
  std::error_code ec;
  if (!std::filesystem::is_directory(mod.root, ec)) {
    g_errors.push_back(fmt::format("mods: {} not found; playing the base game", mod.root.string()));
    return;
  }
  if (!std::filesystem::is_directory(mod.root / "data", ec)) {
    g_notes.push_back(fmt::format(
        "mods: '{}' has no data folder, so it changes nothing; its files belong under data/", id));
  }
  ReadModToml(mod);

  paths.update_data_root = mod.root;
  // Saves apart from the base game's; the shader cache (cache_root, already
  // resolved from the base folder) stays shared.
  paths.user_data_root = paths.user_data_root / "mods" / rex::to_path(id);
  g_active = std::move(mod);
}

void LogModStatus() {
  for (const auto& message : g_errors) {
    REXLOG_ERROR("{}", message);
  }
  for (const auto& message : g_notes) {
    REXLOG_WARN("{}", message);
  }
  if (g_active) {
    REXLOG_INFO("mods: playing '{}'{}{} from {}", g_active->name,
                g_active->version.empty() ? "" : " v" + g_active->version,
                g_active->author.empty() ? "" : " by " + g_active->author,
                g_active->root.string());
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
    ModInfo mod{id, id, {}, {}, entry.path()};
    if (std::filesystem::exists(mod.root / "mod.toml", ec)) {
      try {
        auto table = toml::parse_file((mod.root / "mod.toml").string());
        mod.name = table["name"].value_or(mod.name);
        mod.version = table["version"].value_or(std::string());
        mod.author = table["author"].value_or(std::string());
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
  return g_active ? &*g_active : nullptr;
}

std::string ModCredit(const ModInfo& mod) {
  return mod.author.empty() ? mod.name : mod.name + " by " + mod.author;
}

std::string WindowTitle() {
  if (!g_active) {
    return "NBA Jam OFE+";
  }
  std::string title = g_active->name;
  if (!g_active->version.empty()) {
    title += " v" + g_active->version;
  }
  return g_active->author.empty() ? title + " (mod)" : title + " - a mod by " + g_active->author;
}

}  // namespace nbajam
