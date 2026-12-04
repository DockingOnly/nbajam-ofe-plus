// The port's patch notes in the main menu's JAMnet panel.
//
// The panel is bounce.components.JamNet.JamFeed (fe/bounce/components/jamnet/jamfeed.ast), a
// friends leaderboard. Offline it only shows its status message, DEFAULT_STATUS_MESSAGE =
// "TXT_JAMNET_REQUIRED_CONNECTION" ("A connection to the EA Servers is required in order to see
// JAMnet content."), which it sets as txtStatusMessage.text = LocalizeText(key, true) from
// ClearContents (when the panel starts) and from ToggleVariation (when it is offline). The main
// menu hands the right stick to the panel; left and right call ToggleVariation, up and down
// move its (empty) list.
//
// LocalizeText(key, true) is the framework's ion.manager.LocalizationManager, which calls the
// native ION_Localization.LocalizeStringMixedCase: sub_823CEB38, registered by name in
// sub_823CF0D8. It reads its argument with sub_823CD5A0(0) (-> the key's characters), asks the
// localization object for the text and returns a new script string (sub_82340A18 makes one,
// sub_82339A08 copies characters into it).
//
// The hook answers that one key, on the main menu only, with a page of patch_notes.txt (beside
// the exe). The game's status field holds 5 centred lines; at startup nbajam_prompts.cpp makes
// it fill the panel (left-aligned, a little smaller), so a page is kPageLines lines and a footer
// with the page number. The first fetch shows page 1; a fetch with the right stick held left or
// right (ToggleVariation) turns the page. The file is read again whenever it changes, so it can
// be edited while the game runs; the panel shows a new version the next time the main menu
// opens (or a page turns).
//
// patch_notes.txt: plain ASCII text (anything else is shown as '?'). Lines starting with ';'
// are comments. A line starting with "- " is an item; any other line is a section header (a
// version or date). Pages hold kPageLines lines, long lines counted as the panel wraps them; a
// section that runs onto another page repeats its header there, and a line "---" starts a new
// page. Blank lines are kept (one at most, and none at the top or bottom of a page).

#include "nbajam_screens.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>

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
#endif

extern "C" REX_FUNC(__imp__sub_823CEB38);  // ION_Localization.LocalizeStringMixedCase
extern "C" REX_FUNC(__imp__sub_82A9C9A0);  // XInputGetState (user, flags, state)

namespace nbajam {
namespace {

constexpr std::string_view kKey = "TXT_JAMNET_REQUIRED_CONNECTION";
// The Road Trip hub's feed (roadtripfeed.ast) shows the same message; it keeps it.
constexpr std::string_view kScreen = "Menus/MainMenu";

// Guest functions and strings.
constexpr uint32_t kScriptArgString = 0x823CD5A0;  // (index) -> the argument's characters
constexpr uint32_t kNewScriptString = 0x82340A18;  // (chars) -> a new script string
constexpr uint32_t kSetScriptString = 0x82339A08;  // (string, chars), copies
constexpr uint32_t kEmptyString = 0x8201C9E0;      // ""

// The enlarged status field shows about 24 lines (it clips the rest) of about 62 characters
// before it wraps (measured in game; the font is proportional, so a little less is counted).
// A page is kPageLines lines of notes, a blank line and a line saying which page it is.
constexpr int kPageLines = 21;
constexpr int kLineChars = 58;

// Right stick X beyond this (about a third of the way) turns the page; read from the game's
// own XInputGetState, past the port's hooks on it.
constexpr int kStickThreshold = 12000;

// The game repeats a held stick's input 200 ms after the push (measured), so a push only a
// little slow would turn two pages: a page turns at most this often. Holding the stick still
// turns pages, a little slower than the game repeats.
constexpr auto kTurnInterval = std::chrono::milliseconds(400);

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

uint16_t Load16(const uint8_t* base, uint32_t address) {
  uint16_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap16(v);
}

// Calls into the game from the hook, on a copy of its context, with a stack well below the
// caller's; strings and buffers go in the space between.
class Guest {
 public:
  Guest(const PPCContext& ctx, uint8_t* base) : c_(ctx), base_(base) {
    const uint32_t caller_sp = ctx.r1.u32;
    sp_ = (caller_sp - 0x2000) & ~0xFu;
    next_ = sp_ + 0x200;  // above anything a callee writes into its caller's frame
    end_ = caller_sp - 0x100;
  }

  // Room for size bytes, zeroed; 0 if there is none.
  uint32_t Alloc(uint32_t size) {
    if (next_ + size > end_) {
      REXLOG_ERROR("patch notes: out of guest stack room");
      return 0;
    }
    const uint32_t at = next_;
    std::memset(base_ + at, 0, size);
    next_ += (size + 15) & ~15u;
    return at;
  }

  uint32_t Str(std::string_view s) {
    const uint32_t at = Alloc(static_cast<uint32_t>(s.size()) + 1);
    if (at) {
      std::memcpy(base_ + at, s.data(), s.size());
    }
    return at;
  }

  uint32_t Call(uint32_t fn, std::initializer_list<uint64_t> args) {
    PPCFunc* f = rex::runtime::ResolveIndirectFunction(fn);
    if (!f) {
      REXLOG_ERROR("patch notes: no function at {:08X}", fn);
      return 0;
    }
    return Call(f, args);
  }

  uint32_t Call(PPCFunc* f, std::initializer_list<uint64_t> args) {
    uint64_t* regs[] = {&c_.r3.u64, &c_.r4.u64, &c_.r5.u64, &c_.r6.u64};
    size_t i = 0;
    for (uint64_t a : args) {
      *regs[i++] = a;
    }
    c_.r1.u64 = sp_;
    f(c_, base_);
    return c_.r3.u32;
  }

 private:
  PPCContext c_;
  uint8_t* base_;
  uint32_t sp_, next_, end_;
};

// --- The notes ---------------------------------------------------------------------------

std::mutex g_mutex;
std::filesystem::path g_path;
std::filesystem::file_time_type g_loaded_time{};
bool g_loaded = false;
std::vector<std::string> g_pages;
int g_page = 0;
std::chrono::steady_clock::time_point g_last_turn{};

std::filesystem::path NotesPath() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    return std::filesystem::path(buf).parent_path() / "patch_notes.txt";
  }
#endif
  return "patch_notes.txt";
}

// Lines the field shows for one line of text, wrapping at spaces.
int ShownLines(std::string_view line) {
  int lines = 1;
  int col = 0;
  size_t i = 0;
  while (i < line.size()) {
    size_t j = line.find(' ', i);
    if (j == std::string_view::npos) {
      j = line.size();
    }
    const int word = static_cast<int>(j - i);
    if (col > 0 && col + 1 + word > kLineChars) {
      ++lines;
      col = word;
    } else {
      col += (col > 0 ? 1 : 0) + word;
    }
    while (col > kLineChars) {  // a word longer than a line
      ++lines;
      col -= kLineChars;
    }
    i = j + 1;
  }
  return lines;
}

// A section header: a line that isn't a "- " item.
bool IsHeader(std::string_view line) { return !line.empty() && line[0] != '-'; }

std::vector<std::string> SplitPages(std::istream& in) {
  std::vector<std::vector<std::string>> pages;
  int used = kPageLines;  // a new page for the first line
  std::string header;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == 0x0D) {  // CRLF files
      line.pop_back();
    }
    if (!line.empty() && line[0] == ';') {
      continue;
    }
    for (char& ch : line) {
      if (ch == '\t') {
        ch = ' ';
      } else if (static_cast<unsigned char>(ch) >= 0x80) {
        ch = '?';
      }
    }
    while (!line.empty() && line.back() == ' ') {
      line.pop_back();
    }
    if (line == "---") {
      used = kPageLines;
      header.clear();
      continue;
    }
    if (line.empty()) {
      if (!pages.empty() && !pages.back().empty() && !pages.back().back().empty() &&
          used < kPageLines) {
        pages.back().push_back(line);
        ++used;
      }
      continue;
    }
    const int shown = ShownLines(line);
    if (IsHeader(line)) {
      header = line;
      // A header needs an item after it on its page.
      if (used + shown >= kPageLines) {
        used = kPageLines;
      }
    }
    if (used + shown > kPageLines) {
      pages.emplace_back();
      used = 0;
      if (!IsHeader(line) && !header.empty()) {  // a section's next page repeats its header
        pages.back().push_back(header);
        used = ShownLines(header);
      }
    }
    pages.back().push_back(line);
    used += shown;
  }
  std::vector<std::string> out;
  for (auto& p : pages) {
    while (!p.empty() && p.back().empty()) {
      p.pop_back();
    }
    std::string text;
    for (const auto& l : p) {
      if (!text.empty()) {
        text += "\n";
      }
      text += l;
    }
    out.push_back(std::move(text));
  }
  return out;
}

// Reads the file again if it changed. Holds g_mutex.
void Reload() {
  if (g_path.empty()) {
    g_path = NotesPath();
  }
  std::error_code ec;
  const auto time = std::filesystem::last_write_time(g_path, ec);
  if (ec) {
    if (g_loaded || g_pages.empty()) {
      REXLOG_WARN("patch notes: no {}", g_path.string());
      g_pages = {"Patch notes: patch_notes.txt is missing from the game's folder."};
      g_loaded = false;
      g_page = 0;
    }
    return;
  }
  if (g_loaded && time == g_loaded_time) {
    return;
  }
  std::ifstream in(g_path, std::ios::binary);
  g_pages = SplitPages(in);
  if (g_pages.empty()) {
    g_pages = {"Patch notes: patch_notes.txt is empty."};
  }
  g_loaded = true;
  g_loaded_time = time;
  g_page = std::min(g_page, static_cast<int>(g_pages.size()) - 1);
  REXLOG_INFO("patch notes: {} page(s) from {}", g_pages.size(), g_path.string());
}

// The right stick's X, the one pushed furthest of the four controllers: -1, 0 or 1.
int StickDirection(const PPCContext& ctx, uint8_t* base) {
  int best = 0;
  for (uint32_t user = 0; user < 4; ++user) {
    Guest g(ctx, base);
    const uint32_t state = g.Alloc(0x10);
    if (!state || g.Call(__imp__sub_82A9C9A0, {user, 1, state}) != 0) {
      continue;
    }
    // XINPUT_STATE: packet, buttons (2), triggers (2), LX, LY, RX, RY.
    const int rx = static_cast<int16_t>(Load16(base, state + 12));
    if (std::abs(rx) > std::abs(best)) {
      best = rx;
    }
  }
  return best > kStickThreshold ? 1 : best < -kStickThreshold ? -1 : 0;
}

std::string PageText(int direction) {
  std::lock_guard lock(g_mutex);
  Reload();
  const int count = static_cast<int>(g_pages.size());
  const auto now = std::chrono::steady_clock::now();
  if (direction == 0) {
    g_page = 0;
  } else if (now - g_last_turn >= kTurnInterval) {
    g_page = (g_page + direction + count) % count;
    g_last_turn = now;
  }
  if (count == 1) {
    return g_pages[0];
  }
  return fmt::format("{}\n\n[ {} / {} ]   right stick < >", g_pages[g_page], g_page + 1, count);
}

}  // namespace
}  // namespace nbajam

extern "C" REX_FUNC(sub_823CEB38) {
  nbajam::Guest g(ctx, base);
  const uint32_t key = g.Call(nbajam::kScriptArgString, {0});
  bool ours = false;
  if (key && nbajam::CurrentScreen() == nbajam::kScreen) {
    const auto* chars = reinterpret_cast<const char*>(base + key);
    ours = strnlen(chars, nbajam::kKey.size() + 1) == nbajam::kKey.size() &&
           std::memcmp(chars, nbajam::kKey.data(), nbajam::kKey.size()) == 0;
  }
  if (!ours) {
    __imp__sub_823CEB38(ctx, base);
    return;
  }
  const std::string text = nbajam::PageText(nbajam::StickDirection(ctx, base));
  const uint32_t str = g.Call(nbajam::kNewScriptString, {nbajam::kEmptyString});
  const uint32_t chars = g.Str(text);
  if (!str || !chars) {
    __imp__sub_823CEB38(ctx, base);
    return;
  }
  g.Call(nbajam::kSetScriptString, {str, chars});
  ctx.r3.u64 = str;
}
