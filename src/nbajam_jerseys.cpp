// Names and numbers on the jerseys of teams numbered 67 and up: see nbajam_jerseys.h.

#include "nbajam_jerseys.h"

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>
#include <rex/filesystem.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/xtypes.h>

extern "C" REX_FUNC(__imp__sub_824902B8);  // formats a string object: (this, format, ...)

namespace nbajam {
namespace {

using rex::X_STATUS;  // for X_STATUS_SUCCESS

constexpr uint32_t kSets = 67;  // the jersey name and number sets: teams 0-66

// The names' formats, each taking the team's ID first. sub_82263E58, sub_82260088 and
// sub_82260108 build them for a player's name and number texture.
constexpr uint32_t kJerseyFontFormat = 0x820094B4;  // "jersey_font_%d_%d" (team, font)
constexpr uint32_t kFontFormat = 0x820094CC;        // "font_%d_%d" (team, font)
constexpr uint32_t kRemapFormat = 0x820094EC;       // "team_remap_%d_%d" (team, kit)

constexpr std::string_view kDatabase = "game:\\data\\xenon\\database\\bounce.db";

// By team ID: the team whose sets it uses, or kNone (no such team) or kBlank (no art ID under
// 67) to leave it be. Written once by LoadJerseySets, before any game thread runs, and only read
// after.
constexpr int16_t kNone = -1, kBlank = -2;
std::vector<int16_t> g_sets;

uint32_t Be32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
}

// A field's bits in a record, as tools/tdb.py's Table.raw reads them (big-endian, from the top
// bit of the record).
uint32_t Bits(const uint8_t* record, uint32_t bit, uint32_t width) {
  const uint32_t b0 = bit >> 3, b1 = (bit + width + 7) >> 3;
  uint64_t v = 0;
  for (uint32_t i = b0; i < b1; ++i) {
    v = (v << 8) | record[i];
  }
  return static_cast<uint32_t>((v >> ((b1 << 3) - bit - width)) & ((uint64_t{1} << width) - 1));
}

std::vector<uint8_t> ReadGameFile(rex::Runtime* runtime, std::string_view path) {
  auto* vfs = runtime ? runtime->file_system() : nullptr;
  auto* entry = vfs ? vfs->ResolvePath(path) : nullptr;
  rex::filesystem::File* file = nullptr;
  if (!entry || entry->Open(rex::filesystem::FileAccess::kFileReadData, &file) !=
                    X_STATUS_SUCCESS || !file) {
    return {};
  }
  std::vector<uint8_t> data(entry->size());
  size_t read = 0;
  const auto status = file->ReadSync(std::span<uint8_t>(data), 0, &read);
  file->Destroy();
  if (status != X_STATUS_SUCCESS || read != data.size()) {
    return {};
  }
  return data;
}

struct TeamArt {
  uint32_t id, asset, render;
};

// The team table's ID, AssetID and RenderAssetID (short names BSXd: PjkC, PEey, ZJpb in
// bounce-meta.xml); empty, with the reason in *error, if the file isn't a database it can read.
std::vector<TeamArt> ReadTeams(const std::vector<uint8_t>& db, std::string* error) {
  const size_t size = db.size();
  if (size < 0x1C || std::memcmp(db.data(), "DB\0\x08", 4) != 0) {
    *error = "not a TDB database";
    return {};
  }
  const uint32_t ntables = Be32(&db[0x10]);
  const size_t base = 0x1C + size_t{8} * ntables;
  if (base > size) {
    *error = "its table list runs past the end";
    return {};
  }
  for (uint32_t t = 0; t < ntables; ++t) {
    if (std::memcmp(&db[0x18 + 8 * t], "BSXd", 4) != 0) {
      continue;
    }
    const size_t pos = base + Be32(&db[0x18 + 8 * t + 4]);
    if (pos + 36 > size) {
      break;
    }
    const uint32_t record_size = Be32(&db[pos + 4]);
    const uint32_t nrecords = (uint32_t{db[pos + 16]} << 8) | db[pos + 17];
    const uint32_t nfields = db[pos + 24];
    const size_t records = pos + 36 + size_t{16} * nfields;
    if (records + size_t{record_size} * nrecords > size) {
      break;
    }
    struct Field {
      uint32_t bit = 0, width = 0;
      bool found = false;
    } id, asset, render;
    for (uint32_t f = 0; f < nfields; ++f) {
      const uint8_t* p = &db[pos + 36 + 16 * f];
      constexpr uint32_t kUint = 3;
      Field* want = std::memcmp(p + 8, "PjkC", 4) == 0   ? &id
                    : std::memcmp(p + 8, "PEey", 4) == 0 ? &asset
                    : std::memcmp(p + 8, "ZJpb", 4) == 0 ? &render
                                                         : nullptr;
      const uint32_t width = Be32(p + 12);
      if (want && Be32(p) == kUint && width >= 1 && width <= 32 &&
          Be32(p + 4) + width <= record_size * 8) {
        *want = {Be32(p + 4), width, true};
      }
    }
    if (!id.found || !asset.found || !render.found) {
      *error = "its team table has no ID, AssetID or RenderAssetID";
      return {};
    }
    std::vector<TeamArt> teams;
    for (uint32_t r = 0; r < nrecords; ++r) {
      const uint8_t* rec = &db[records + size_t{record_size} * r];
      teams.push_back({Bits(rec, id.bit, id.width), Bits(rec, asset.bit, asset.width),
                       Bits(rec, render.bit, render.width)});
    }
    return teams;
  }
  *error = "it has no team table it can read";
  return {};
}

}  // namespace

void LoadJerseySets(rex::Runtime* runtime) {
  g_sets.clear();
  const auto db = ReadGameFile(runtime, kDatabase);
  if (db.empty()) {
    REXLOG_WARN("jerseys: can't read {}; teams numbered {} and up keep blank jerseys", kDatabase,
                kSets);
    return;
  }
  std::string error;
  const auto teams = ReadTeams(db, &error);
  if (teams.empty()) {
    REXLOG_WARN("jerseys: can't read the teams in {} ({}); teams numbered {} and up keep blank "
                "jerseys",
                kDatabase, error, kSets);
    return;
  }
  std::string remapped, blank;
  for (const auto& team : teams) {
    if (team.id < kSets || team.id > 0x7FFF) {
      continue;
    }
    const uint32_t set = team.render < kSets ? team.render : team.asset < kSets ? team.asset : kSets;
    if (team.id >= g_sets.size()) {
      g_sets.resize(team.id + 1, kNone);
    }
    if (g_sets[team.id] != kNone) {
      continue;  // two records with one ID: the first one counts
    }
    if (set < kSets) {
      g_sets[team.id] = static_cast<int16_t>(set);
      remapped += fmt::format("{}{} as {}", remapped.empty() ? "" : ", ", team.id, set);
    } else {
      g_sets[team.id] = kBlank;
      blank += fmt::format("{}{}", blank.empty() ? "" : ", ", team.id);
    }
  }
  if (!remapped.empty()) {
    REXLOG_INFO("jerseys: names and numbers of teams numbered {} and up use their "
                "RenderAssetID's sets: {}",
                kSets, remapped);
  }
  if (!blank.empty()) {
    REXLOG_WARN("jerseys: teams {} have blank jerseys: their RenderAssetID and AssetID are past {}",
                blank, kSets - 1);
  }
}

}  // namespace nbajam

// The formatter, for the three set names: a team numbered 67 or more gets its RenderAssetID's
// number instead. Everything else passes through. The format is variadic, so the callee reads
// the team from r5 like any argument register.
extern "C" REX_FUNC(sub_824902B8) {
  const uint32_t format = ctx.r4.u32;
  if (format == nbajam::kJerseyFontFormat || format == nbajam::kFontFormat ||
      format == nbajam::kRemapFormat) {
    const uint32_t team = ctx.r5.u32;
    if (team >= nbajam::kSets && team < nbajam::g_sets.size() && nbajam::g_sets[team] >= 0) {
      ctx.r5.u64 = static_cast<uint64_t>(nbajam::g_sets[team]);
    }
  }
  __imp__sub_824902B8(ctx, base);
}
