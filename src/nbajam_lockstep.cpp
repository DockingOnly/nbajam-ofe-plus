// Online matches in lockstep: see nbajam_lockstep.h.
//
// The game has two net input managers, both fed by NetGameDist:
//   - Two PCs (Online Arena): sub_825B5350 takes the frame that both PCs' input has reached
//     (NetGameDistInputQuery, sub_8282FB38, on the dist at *(manager+9768)+8), pushes each
//     side's 40-byte input into its queue (+9796, 496 bytes each) as many times as the input's
//     first byte says (one network frame can cover several ticks), then hands the simulation
//     one tick of input (sub_825B4C58). It returns 1 when it handed one out.
//   - More PCs: sub_825B4E00 pumps NetGameDistInputQueryMulti (sub_8282EF60, dist at
//     manager+9744) into a queue per player (+9824, 2016 bytes each) and sub_825B51B0 hands out
//     one tick (1 when it did).
// The ticks handed out, counted from the match's first, are the lockstep frames, numbered the
// same on every PC; the game state when frame N is handed out is the result of frames 0..N-1
// and must match on every PC.

#include "nbajam_lockstep.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#define _getpid getpid
#endif

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/hash.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>

#include <imgui.h>

REXCVAR_DECLARE(bool, online);  // nbajam_net.cpp

REXCVAR_DEFINE_STRING(lockstep_state_dump, "", "nbajam/Online",
                      "Debug: lockstep frames (comma-separated) at which to write the guest's "
                      "committed memory to lockstep_<frame>_<pid>.bin next to the exe, for "
                      "finding the game state that lockstep keeps equal on every PC");

REXCVAR_DEFINE_BOOL(lockstep_free_logic, false, "nbajam/Online",
                    "Debug: don't hold the logic at 60 fps online, so a copy at another frame "
                    "rate desyncs (for testing the desync hashes)");

REXCVAR_DEFINE_INT32(lockstep_test_desync, 0, "nbajam/Online",
                     "Debug: at this lockstep frame (a multiple of 60), change a word of the "
                     "hashed game state on this copy, so the server reports a desync (0 = off)");

REXCVAR_DEFINE_STRING(lockstep_hash_ranges, "", "nbajam/Online",
                      "Debug: guest ranges hashed for desync checks instead of the built-in "
                      "ones, as hex address:length pairs separated by commas");

extern "C" REX_FUNC(__imp__sub_825B5350);  // two PCs: the simulation takes a tick of input
extern "C" REX_FUNC(__imp__sub_825B51B0);  // more PCs: the same

namespace nbajam {
namespace {

// Where each manager keeps its NetGameDist object.
constexpr uint32_t kMultiManagerDist = 9744;   // sub_825B51B0's manager: the dist
constexpr uint32_t kPairManagerLink = 9768;    // sub_825B5350's manager: an object with the dist
constexpr uint32_t kPairLinkDist = 8;          //   at +8

inline uint32_t Load32(const uint8_t* base, uint32_t address) {
  return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + address));
}

struct Range {
  uint32_t address;
  uint32_t length;
};

// The game state hashed for desync checks, found by comparing lockstep_state_dump dumps of two
// copies in one match (taken at the same lockstep frames): words equal on both copies at every
// frame but changing between frames are state lockstep keeps equal.
//   - The first 512 KB of the 16 MB arena at 0xBB5E0000: a pool of 0x23AC-byte animation
//     blend objects (vtable 0x820283E8, tag 'VBR2' at +0x18; the first at +0x850), one per
//     animation playing on every player. Every word in it is shared and nearly all move, so any
//     difference in what a player does shows up within a frame or two. The arena sits at the
//     same address whatever the copy did before the match (checked with a copy that went into
//     JAM NOW and out again first), though other allocations move.
//   - 24 bytes of static data at 0x82B618A8 that change together, like a random generator.
constexpr Range kStateRanges[] = {{0xBB5E0000, 0x80000}, {0x82B618A8, 0x18}};
constexpr uint32_t kPoolFirst = 0xBB5E0850, kPoolVtable = 0x820283E8, kPoolTag = 0x56425232;

std::vector<Range> ParseRanges(const std::string& text) {
  std::vector<Range> out;
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find(',', at);
    if (end == std::string::npos) end = text.size();
    const std::string item = text.substr(at, end - at);
    const size_t colon = item.find(':');
    if (colon != std::string::npos) {
      out.push_back({uint32_t(std::stoul(item.substr(0, colon), nullptr, 16)),
                     uint32_t(std::stoul(item.substr(colon + 1), nullptr, 16))});
    }
    at = end + 1;
  }
  return out;
}

const std::vector<Range>& StateRanges() {
  static const std::vector<Range> ranges = [] {
    const std::string custom = REXCVAR_GET(lockstep_hash_ranges);
    std::vector<Range> r = custom.empty() ? std::vector<Range>{} : ParseRanges(custom);
    if (custom.empty()) {
      for (const Range& range : kStateRanges) {
        if (range.length) r.push_back(range);
      }
    }
    return r;
  }();
  return ranges;
}

// Whether the ranges can be hashed now: committed, and for the built-in ones the animation pool
// where it is expected (the dist already runs on Choose Teams, before the pool is set up). If
// not, no hash is sent: a mismatch would be a false alarm. The server only compares frames that
// both PCs sent.
bool RangesUsable(const uint8_t* base) {
  auto* memory = REX_KERNEL_MEMORY();
  for (const Range& range : StateRanges()) {
    for (uint32_t at = range.address; at - range.address < range.length;) {
      auto* heap = memory->LookupHeap(at);
      rex::memory::HeapAllocationInfo info{};
      if (!heap || !heap->QueryRegionInfo(at, &info) ||
          !(info.state & rex::memory::kMemoryAllocationCommit) || !info.region_size) {
        return false;
      }
      at = info.base_address + info.region_size;
    }
  }
  if (REXCVAR_GET(lockstep_hash_ranges).empty() &&
      (Load32(base, kPoolFirst) != kPoolVtable || Load32(base, kPoolFirst + 0x18) != kPoolTag)) {
    return false;
  }
  return true;
}

uint64_t StateHash(const uint8_t* base, uint32_t frame) {
  XXH3_state_t state;
  XXH3_64bits_reset(&state);
  XXH3_64bits_update(&state, &frame, sizeof(frame));
  for (const Range& range : StateRanges()) {
    XXH3_64bits_update(&state, base + range.address, range.length);
  }
  return XXH3_64bits_digest(&state);
}

std::vector<uint32_t> DumpFrames() {
  std::vector<uint32_t> frames;
  const std::string text = REXCVAR_GET(lockstep_state_dump);
  for (size_t at = 0; at < text.size();) {
    size_t end = text.find(',', at);
    if (end == std::string::npos) end = text.size();
    if (end > at) frames.push_back(uint32_t(std::stoul(text.substr(at, end - at))));
    at = end + 1;
  }
  return frames;
}

// Copies every committed guest page (0x40000000 up) and writes them on another thread:
// "NBST", then records of u32 address, u32 length and the bytes (little-endian header).
void DumpState(const uint8_t* base, uint32_t frame) {
  const auto start = std::chrono::steady_clock::now();
  auto* memory = REX_KERNEL_MEMORY();
  auto regions = std::make_shared<std::vector<std::pair<uint32_t, std::vector<uint8_t>>>>();
  size_t total = 0;
  uint64_t address = 0x40000000;
  while (address < 0xFFFF0000ull) {
    auto* heap = memory->LookupHeap(uint32_t(address));
    rex::memory::HeapAllocationInfo info{};
    if (!heap || !heap->QueryRegionInfo(uint32_t(address), &info) || !info.region_size) {
      address += 0x10000;
      continue;
    }
    const uint64_t next = uint64_t(info.base_address) + info.region_size;
    if ((info.state & rex::memory::kMemoryAllocationCommit) && info.protect) {
      const uint32_t from = info.base_address;
      regions->emplace_back(from, std::vector<uint8_t>(base + from, base + from + info.region_size));
      total += info.region_size;
    }
    address = std::max(next, address + heap->page_size());
  }
  const auto copied = std::chrono::steady_clock::now();
  const auto path = std::filesystem::path(rex::filesystem::GetExecutableFolder()) /
                    fmt::format("lockstep_{}_{}.bin", frame, _getpid());
  REXLOG_INFO("[lockstep] frame {}: copied {} regions, {} MB in {} ms; writing {}", frame,
              regions->size(), total >> 20,
              std::chrono::duration_cast<std::chrono::milliseconds>(copied - start).count(),
              path.string());
  std::thread([regions, path] {
    std::ofstream out(path, std::ios::binary);
    out.write("NBST", 4);
    for (const auto& [from, bytes] : *regions) {
      const uint32_t header[2] = {from, uint32_t(bytes.size())};
      out.write(reinterpret_cast<const char*>(header), sizeof(header));
      out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    }
  }).detach();
}

// The match being played: its dist object, a local count of matches, its frames so far.
struct Match {
  uint32_t dist = 0;
  uint32_t id = 0;
  uint32_t frames = 0;
  uint32_t hashed = 0;  // hashes sent
  bool desync_logged = false;
};
std::mutex g_match_mutex;
Match g_match;
std::atomic<uint32_t> g_match_id{0};
std::atomic<int64_t> g_last_frame_ms{0};

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void OnLockstepFrame(uint8_t* base, uint32_t dist) {
  g_last_frame_ms.store(NowMs(), std::memory_order_relaxed);
  uint32_t frame, match;
  {
    std::lock_guard lock(g_match_mutex);
    if (g_match.dist != dist || !g_match.id) {
      if (g_match.id) {
        REXLOG_INFO("[lockstep] match {} ended after {} frames, {} desync hashes", g_match.id,
                    g_match.frames, g_match.hashed);
      }
      g_match = {dist, g_match_id.fetch_add(1) + 1};
      REXLOG_INFO("[lockstep] match {} started (dist {:08X})", g_match.id, dist);
    }
    frame = g_match.frames++;
    match = g_match.id;
  }
  static const std::vector<uint32_t> dumps = DumpFrames();
  if (std::find(dumps.begin(), dumps.end(), frame) != dumps.end()) {
    DumpState(base, frame);
  }
  if (frame % kHashInterval == 0 && RangesUsable(base)) {
    {
      std::lock_guard lock(g_match_mutex);
      if (g_match.id == match && !g_match.hashed++) {
        REXLOG_INFO("[lockstep] match {}: desync hashes from frame {}, every {} frames", match,
                    frame, kHashInterval);
      }
    }
    if (const int32_t test = REXCVAR_GET(lockstep_test_desync); test > 0 && frame == uint32_t(test)) {
      const Range& first = StateRanges().front();
      auto* word = reinterpret_cast<uint32_t*>(base + first.address + first.length / 2);
      *word ^= 0x01000000;  // a big-endian word's lowest bit
      REXLOG_WARN("[lockstep] test: changed the word at {:08X} at frame {}",
                  first.address + first.length / 2, frame);
    }
    const uint64_t hash = StateHash(base, frame);
    if (frame % (kHashInterval * 10) == 0) {
      REXLOG_INFO("[lockstep] match {} frame {} hash {:016X}", match, frame, hash);
    }
    SendLockstepHash(match, frame, hash);
  }
}

}  // namespace

bool OnlineLogicLocked() {
  if (!REXCVAR_GET(online) || REXCVAR_GET(lockstep_free_logic)) {
    return false;
  }
  if (OnlineSessionActive()) {
    return true;
  }
  const int64_t last = g_last_frame_ms.load(std::memory_order_relaxed);
  return last && NowMs() - last < 2000;
}

namespace {

std::function<void(uint32_t)> g_desync_shower;

// The desync notice: a banner across the top of the game window for a few seconds, taking no
// input. It exists only while shown, since the runtime's ImGui drawer hooks the window's input
// for as long as it has any dialog.
class DesyncNotice final : public rex::ui::ImGuiDialog {
 public:
  DesyncNotice(rex::ui::ImGuiDrawer* drawer, uint32_t seconds)
      : ImGuiDialog(drawer),
        text_(fmt::format("Out of sync with the other player since {}:{:02}. The two PCs are no "
                          "longer playing the same match.",
                          seconds / 60, seconds % 60)),
        until_(std::chrono::steady_clock::now() + std::chrono::seconds(12)) {}

  // From OnShutdown: before the drawer goes.
  static void CloseOpen() { delete open_.exchange(nullptr); }

  static void Show(rex::ui::ImGuiDrawer* drawer, uint32_t seconds) {
    delete open_.exchange(new DesyncNotice(drawer, seconds));
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (std::chrono::steady_clock::now() >= until_) {
      DesyncNotice* self = this;
      open_.compare_exchange_strong(self, nullptr);
      Close();
      return;
    }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.06f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.8f);
    if (ImGui::Begin("##desync", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings)) {
      // The default font is sized for a 720-line window; keep it as large on bigger ones.
      ImGui::SetWindowFontScale(std::max(1.0f, io.DisplaySize.y / 720.0f));
      ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s", text_.c_str());
    }
    ImGui::End();
  }

 private:
  static inline std::atomic<DesyncNotice*> open_{nullptr};
  std::string text_;
  std::chrono::steady_clock::time_point until_;
};

}  // namespace

void SetDesyncShower(std::function<void(uint32_t seconds)> shower) {
  g_desync_shower = std::move(shower);
}

void ShowDesyncNotice(rex::ui::ImGuiDrawer* drawer, uint32_t seconds) {
  DesyncNotice::Show(drawer, seconds);
}

void CloseDesyncNotice() {
  DesyncNotice::CloseOpen();
}

void NoteDesync(uint32_t match, uint32_t frame) {
  {
    std::lock_guard lock(g_match_mutex);
    if (g_match.id != match || g_match.desync_logged) {
      return;
    }
    g_match.desync_logged = true;
  }
  REXLOG_ERROR("[lockstep] DESYNC: match {} differs from the other PC's at frame {} (about {} s "
               "in); the PCs are no longer playing the same game",
               match, frame, frame / 60);
  if (g_desync_shower) {
    g_desync_shower(frame / 60);
  }
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_825B5350) {
  const uint32_t manager = ctx.r3.u32;
  __imp__sub_825B5350(ctx, base);
  if (REXCVAR_GET(online) && (ctx.r3.u32 & 0xFF)) {
    const uint32_t link = nbajam::Load32(base, manager + nbajam::kPairManagerLink);
    nbajam::OnLockstepFrame(base, nbajam::Load32(base, link + nbajam::kPairLinkDist));
  }
}

extern "C" REX_FUNC(sub_825B51B0) {
  const uint32_t manager = ctx.r3.u32;
  __imp__sub_825B51B0(ctx, base);
  if (REXCVAR_GET(online) && (ctx.r3.u32 & 0xFF)) {
    nbajam::OnLockstepFrame(base, nbajam::Load32(base, manager + nbajam::kMultiManagerDist));
  }
}

