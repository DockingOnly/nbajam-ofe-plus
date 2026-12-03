// Achievements: see nbajam_achievements.h.
//
// The game writes achievements in sub_822C59D0(task): a task object holding a list of
// XUSER_ACHIEVEMENT (user index, achievement ID; 8 bytes each) from task+4 to task+8, which it
// passes to XUserWriteAchievements (sub_8254B810, XGI message 0xB0008) and waits for. The
// runtime then unlocks each ID it knows.

#include "nbajam_achievements.h"

#include <cstdint>
#include <string>
#include <utility>

#include <fmt/format.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>

extern "C" REX_FUNC(__imp__sub_822C59D0);  // writes a task's achievements

namespace nbajam {
namespace {

std::function<void()> g_open_achievements;

inline uint32_t Load32(uint8_t* base, uint32_t address) {
  return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + address));
}

}  // namespace

void SetAchievementsOpener(std::function<void()> opener) {
  g_open_achievements = std::move(opener);
}

void OpenAchievements() {
  if (g_open_achievements) {
    g_open_achievements();
  }
}

void StartAchievements() {
  auto* kernel = rex::system::kernel_state();
  if (!kernel) {
    REXLOG_WARN("[achievements] no kernel; achievements are off");
    return;
  }
  auto& manager = kernel->achievements();
  const auto list = manager.ListAchievements();
  uint32_t total = 0, earned = 0;
  for (const auto& a : list) {
    total += a.gamerscore;
    if (manager.IsUnlocked(a.id)) {
      earned += a.gamerscore;
    }
  }
  REXLOG_INFO("[achievements] {} loaded, {}G of {}G earned", list.size(), earned, total);
  for (const auto& a : list) {
    REXLOG_INFO("[achievements]   {:2} {:3}G {} '{}': {}", a.id, a.gamerscore,
                manager.IsUnlocked(a.id) ? "earned" : "      ", a.label, a.description);
  }
  manager.RegisterUnlockCallback([](const rex::system::AchievementEvent& event) {
    REXLOG_INFO("[achievements] unlocked {} '{}' ({}G), saved", event.achievement.id,
                event.achievement.label, event.achievement.gamerscore);
  });
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_822C59D0) {
  const uint32_t task = ctx.r3.u32;
  const uint32_t begin = nbajam::Load32(base, task + 4);
  const uint32_t end = nbajam::Load32(base, task + 8);
  if (end >= begin && end - begin <= 8 * 64) {
    std::string ids;
    for (uint32_t p = begin; p < end; p += 8) {
      ids += fmt::format("{}{} (user {})", ids.empty() ? "" : ", ", nbajam::Load32(base, p + 4),
                         nbajam::Load32(base, p));
    }
    REXLOG_INFO("[achievements] the game writes {}", ids);
  }
  __imp__sub_822C59D0(ctx, base);
}
