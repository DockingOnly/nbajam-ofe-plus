// Logs the game's out-of-memory report.
//
// When none of a category's heaps has room, the allocator (sub_82244DB8, sub_82245040) calls
// sub_82244288 with what it was asked for. The release build's handler prints "Out of memory,
// allocating %u bytes under name '%s' from category '%s'" to a debug output we don't see,
// tries to dump the heaps to d:\MemoryExhausted.xml (read-only here), and traps; the
// allocation then returns 0 and the game usually crashes soon after. This puts that line in
// our log, so a problem report says which category ran out and how much was asked for.

#include <cstdint>
#include <cstring>
#include <string>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

extern "C" REX_FUNC(__imp__sub_82244288);  // out of memory (report r3)

namespace {

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

bool Readable(uint32_t address) {
  if (address < 0x10000) {
    return false;
  }
  auto* memory = REX_KERNEL_MEMORY();
  auto* heap = memory ? memory->LookupHeap(address) : nullptr;
  uint32_t protect = 0;
  return heap && heap->QueryProtect(address, &protect) &&
         (protect & rex::memory::kMemoryProtectRead);
}

std::string Text(const uint8_t* base, uint32_t address) {
  std::string out;
  if (!Readable(address)) {
    return "?";
  }
  for (uint32_t a = address; out.size() < 120; ++a) {
    if ((a & 0xFFF) == 0 && a != address && !Readable(a)) {
      break;
    }
    const uint8_t c = base[a];
    if (!c) {
      break;
    }
    out += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
  }
  return out;
}

}  // namespace

// The report: category name (r3 +0, the category's own name buffer), allocation name (+4),
// size in bytes (+8).
extern "C" REX_FUNC(sub_82244288) {
  const uint32_t report = ctx.r3.u32;
  if (Readable(report)) {
    REXLOG_ERROR("[memory] the game is out of memory: allocating {} bytes under name '{}' from "
                 "category '{}'",
                 Load32(base, report + 8), Text(base, Load32(base, report + 4)),
                 Text(base, Load32(base, report)));
  }
  __imp__sub_82244288(ctx, base);
}
