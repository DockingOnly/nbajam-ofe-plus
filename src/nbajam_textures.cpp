// Loose textures: a mod's textures folder replaces the game's textures as they load, with no
// archive rebuilt.
//
// Every texture the game makes from its archives goes through sub_823FC250(blob, size, index,
// flags). The blob is the archive entry, an XPR2 resource: "XPR2", header size, data size,
// resource count, then per resource {type, header offset, header size, name offset} (offsets
// from byte 12), the names, each resource's header (7 dwords of D3D resource, then the 6-dword
// fetch constant), and the data from byte 12 + header size. The function allocates a 52-byte
// texture, copies the resource's header into it, sizes the base level and the mips from that
// header (sub_823FC0C8, D3D's texture layout), allocates GPU memory for them and copies them
// from the data at the fetch constant's base address (dword 1) and mip address (dword 5).
// Callers: sub_823FC3B8 (in-game archives) and sub_82944CF0 (the front end's, from a stream).
// The blob is only read during the call.
//
// The hook passes an XPR2 of its own instead: one linear (untiled) texture with endian 0, which
// the GPU reads in the byte order of a PC's DDS or PNG pixels (openjam's finding for the PS3
// mods' textures); rows padded to 128 texels, which meets the GPU's 256-byte row alignment for
// every format here; the base level only; and the original's sampler bits (filtering, clamping,
// gamma). Its data is as long as D3D's layout says for that header. The replacement can be
// another size than the original.
//
// Names: in-game textures carry their own, the archive entry's (kobe_bryant_home_head_dif).
// Front-end textures are all named "strName", so they go by the CRC-32 of the archive entry,
// as eight hex digits (zlib's crc32; `tools/xenos_tex.py export` names PNGs both ways). A mod
// replaces one with textures\<name>.png or .dds, in any subfolder, in any case.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>

#include "nbajam_mods.h"

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "thirdparty/stb/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

REXCVAR_DEFINE_BOOL(log_textures, false, "nbajam/Mods",
                    "Log every texture the game loads, by the name a mod's textures folder "
                    "replaces it with");

extern "C" REX_FUNC(__imp__sub_823FC250);  // make a texture from an XPR2 blob
extern "C" REX_FUNC(sub_823FC0C8);         // a texture's base and mip data sizes

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kXpr2 = 0x58505232;  // "XPR2"
constexpr uint32_t kTx2d = 0x54583244;  // "TX2D"
constexpr uint32_t kD3dHeaderBytes = 28;
constexpr uint32_t kResourceHeaderBytes = 52;  // the D3D header, then the fetch constant

uint32_t LoadBE32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

void StoreBE32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

uint32_t Align(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

std::string Lower(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return out;
}

uint32_t Crc32(const uint8_t* data, size_t size) {
  static const auto table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

// ---------------------------------------------------------------- images

struct Format {
  const char* name;
  uint32_t xenos;  // fetch constant format
  uint32_t block;  // block size in texels
  uint32_t bpb;    // bytes per block
};
constexpr Format kDxt1{"DXT1", 0x12, 4, 8};
constexpr Format kDxt3{"DXT3", 0x13, 4, 16};
constexpr Format kDxt5{"DXT5", 0x14, 4, 16};
constexpr Format kRgba8{"RGBA8", 0x06, 1, 4};
// Fetch dword 3's swizzle (bits 1-12): x, y, z, w from the texel's X, Y, Z, W. With endian 0,
// RGBA bytes and DXT blocks as a PC stores them come out as R, G, B, A in X, Y, Z, W.
constexpr uint32_t kSwizzleXyzw = 0xD10;

// The base level, rows of blocks packed tight.
struct Image {
  Format format;
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> data;
};

std::optional<Image> ReadPng(const std::vector<uint8_t>& file, std::string& error) {
  int w = 0, h = 0, channels = 0;
  stbi_uc* pixels =
      stbi_load_from_memory(file.data(), int(file.size()), &w, &h, &channels, 4);
  if (!pixels) {
    error = stbi_failure_reason() ? stbi_failure_reason() : "unreadable PNG";
    return std::nullopt;
  }
  Image img{kRgba8, uint32_t(w), uint32_t(h), {}};
  img.data.assign(pixels, pixels + size_t(w) * size_t(h) * 4);
  stbi_image_free(pixels);
  return img;
}

std::optional<Image> ReadDds(const std::vector<uint8_t>& file, std::string& error) {
  auto u32 = [&](size_t at) {
    uint32_t v = 0;
    if (at + 4 <= file.size()) std::memcpy(&v, file.data() + at, 4);
    return v;
  };
  if (file.size() < 128 || std::memcmp(file.data(), "DDS ", 4) != 0 || u32(4) != 124) {
    error = "not a DDS file";
    return std::nullopt;
  }
  Image img{kRgba8, u32(16), u32(12), {}};
  const uint32_t pf_flags = u32(80), fourcc = u32(84), bits = u32(88);
  const uint32_t rmask = u32(92), gmask = u32(96), bmask = u32(100), amask = u32(104);
  size_t pos = 128;
  bool bgra = false, opaque = false;
  auto is = [&](const char* cc) { return std::memcmp(&fourcc, cc, 4) == 0; };
  if (pf_flags & 0x4) {  // DDPF_FOURCC
    if (is("DXT1")) img.format = kDxt1;
    else if (is("DXT2") || is("DXT3")) img.format = kDxt3;
    else if (is("DXT4") || is("DXT5")) img.format = kDxt5;
    else if (is("DX10")) {
      pos += 20;
      switch (u32(128)) {  // DXGI_FORMAT
        case 71: case 72: img.format = kDxt1; break;              // BC1
        case 74: case 75: img.format = kDxt3; break;              // BC2
        case 77: case 78: img.format = kDxt5; break;              // BC3
        case 28: case 29: img.format = kRgba8; break;             // R8G8B8A8
        case 87: case 91: img.format = kRgba8; bgra = true; break;  // B8G8R8A8
        case 88: case 93: img.format = kRgba8; bgra = opaque = true; break;  // B8G8R8X8
        default:
          error = "DDS DXGI format " + std::to_string(u32(128)) +
                  " isn't supported (BC1-3 or 8-bit RGBA)";
          return std::nullopt;
      }
    } else {
      error = "DDS compression isn't supported (DXT1, DXT3 or DXT5)";
      return std::nullopt;
    }
  } else if (bits == 32 && gmask == 0x0000FF00 && rmask == 0x000000FF && bmask == 0x00FF0000) {
    opaque = amask == 0;  // R8G8B8A8 / X8B8G8R8
  } else if (bits == 32 && gmask == 0x0000FF00 && rmask == 0x00FF0000 && bmask == 0x000000FF) {
    bgra = true;  // A8R8G8B8 / X8R8G8B8
    opaque = amask == 0;
  } else {
    error = "DDS pixel format isn't supported (DXT1, DXT3, DXT5 or 32-bit RGBA)";
    return std::nullopt;
  }
  const Format& f = img.format;
  const size_t size = size_t((img.width + f.block - 1) / f.block) *
                      ((img.height + f.block - 1) / f.block) * f.bpb;
  if (!img.width || !img.height || file.size() < pos + size) {
    error = "DDS data is shorter than its size says";
    return std::nullopt;
  }
  img.data.assign(file.begin() + pos, file.begin() + pos + size);  // the base level; mips unused
  if (bgra || opaque) {
    for (size_t i = 0; i < img.data.size(); i += 4) {
      if (bgra) std::swap(img.data[i], img.data[i + 2]);
      if (opaque) img.data[i + 3] = 0xFF;
    }
  }
  return img;
}

// ---------------------------------------------------------------- the mod's textures

struct Replacement {
  fs::path path;
  std::once_flag loaded;
  std::optional<Image> image;  // empty if the file couldn't be read
};

struct Index {
  std::unordered_map<std::string, std::unique_ptr<Replacement>> by_name;  // lower case
  std::unordered_map<uint32_t, Replacement*> by_crc;
};

bool ParseCrc(std::string_view s, uint32_t& crc) {
  if (s.size() != 8) return false;
  crc = 0;
  for (char c : s) {
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (v < 0) return false;
    crc = crc << 4 | uint32_t(v);
  }
  return true;
}

// The running mods' textures folders, read once, when the first texture loads. A mod on top of
// another (mod.toml's base) replaces what its base's folder has under the same name.
const Index& ModTextures() {
  static Index index;
  static std::once_flag once;
  std::call_once(once, [] {
    for (const nbajam::ModInfo& mod : nbajam::ActiveMods()) {  // lowest first
      const fs::path dir = mod.root / "textures";
      std::error_code ec;
      if (!fs::is_directory(dir, ec)) continue;
      std::unordered_map<std::string, fs::path> mine;
      for (auto it = fs::recursive_directory_iterator(dir, ec);
           !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = Lower(it->path().extension().string());
        if (ext != ".png" && ext != ".dds") continue;
        const std::string name = Lower(it->path().stem().string());
        if (auto [first, added] = mine.try_emplace(name, it->path()); !added) {
          REXLOG_WARN("[textures] {} and {} both name {}; using the first", first->second.string(),
                      it->path().string(), name);
          continue;
        }
        auto r = std::make_unique<Replacement>();
        r->path = it->path();
        uint32_t crc;
        if (ParseCrc(name, crc)) index.by_crc[crc] = r.get();
        index.by_name[name] = std::move(r);
      }
      REXLOG_INFO("[textures] {} has {} replacement texture(s) in {}", mod.name, mine.size(),
                  dir.string());
    }
  });
  return index;
}

const Image* Load(Replacement& r) {
  std::call_once(r.loaded, [&r] {
    std::ifstream in(r.path, std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    if (file.empty()) error = "can't read the file";
    else if (Lower(r.path.extension().string()) == ".dds") r.image = ReadDds(file, error);
    else r.image = ReadPng(file, error);
    if (r.image && (r.image->width > 8192 || r.image->height > 8192)) {
      r.image.reset();
      error = "larger than 8192 texels";
    }
    if (!r.image) REXLOG_WARN("[textures] {}: {}; the game's texture stays", r.path.string(), error);
  });
  return r.image ? &*r.image : nullptr;
}

// ---------------------------------------------------------------- the hook

// What sub_823FC250 needs of a blob: a one-texture XPR2. False for anything else, which the
// hook leaves alone.
struct Resource {
  uint32_t header_offset = 0;  // from byte 12
  std::string name;
};

bool ReadResource(const uint8_t* blob, uint32_t size, Resource& res) {
  if (size < 32 || LoadBE32(blob) != kXpr2 || LoadBE32(blob + 12) != 1 ||
      LoadBE32(blob + 16) != kTx2d) {
    return false;
  }
  const uint32_t header_size = LoadBE32(blob + 4);
  res.header_offset = LoadBE32(blob + 20);
  const uint32_t name_offset = LoadBE32(blob + 28);
  if (LoadBE32(blob + 24) != kResourceHeaderBytes || header_size > size - 12 ||
      res.header_offset + kResourceHeaderBytes > header_size) {
    return false;
  }
  for (uint32_t at = 12 + name_offset; at < 12 + res.header_offset && blob[at]; ++at) {
    res.name.push_back(char(blob[at]));
  }
  return true;
}

// The D3D data sizes the game will copy for a resource header (base level, mips).
std::pair<uint32_t, uint32_t> LayoutSizes(PPCContext& ctx, uint8_t* base,
                                          const uint8_t* header) {
  auto* memory = REX_KERNEL_MEMORY();
  const uint32_t scratch = memory->SystemHeapAlloc(64 + 8);
  if (!scratch) return {0, 0};
  std::memcpy(base + scratch, header, kResourceHeaderBytes);
  // As sub_823FC250 does before asking: the addresses go, the bits under them stay.
  for (uint32_t at : {32u, 48u}) {
    StoreBE32(base + scratch + at, LoadBE32(base + scratch + at) & 0xFFF);
  }
  const PPCRegister r3 = ctx.r3, r4 = ctx.r4, r5 = ctx.r5, r6 = ctx.r6;
  const uint64_t lr = ctx.lr;
  ctx.r3.u64 = scratch;
  ctx.r4.u64 = scratch + 64;
  ctx.r5.u64 = scratch + 68;
  sub_823FC0C8(ctx, base);
  const uint32_t base_size = LoadBE32(base + scratch + 64);
  const uint32_t mip_size = LoadBE32(base + scratch + 68);
  ctx.r3 = r3, ctx.r4 = r4, ctx.r5 = r5, ctx.r6 = r6;
  ctx.lr = lr;
  memory->SystemHeapFree(scratch);
  return {base_size, mip_size};
}

// An XPR2 for `img` with the original's resource header (D3D header and sampler bits).
std::vector<uint8_t> BuildXpr2(const Image& img, const uint8_t* original_header,
                               const std::string& name, PPCContext& ctx, uint8_t* base) {
  const Format& f = img.format;
  const uint32_t pitch_texels = Align(img.width, 128);
  const uint32_t pitch_bytes = pitch_texels / f.block * f.bpb;
  const uint32_t row_bytes = (img.width + f.block - 1) / f.block * f.bpb;
  const uint32_t rows = (img.height + f.block - 1) / f.block;

  const uint32_t name_offset = 0x18;
  const uint32_t header_offset = Align(name_offset + uint32_t(name.size()) + 1, 16);
  const uint32_t header_size = header_offset + kResourceHeaderBytes;

  std::array<uint8_t, kResourceHeaderBytes> header;
  std::memcpy(header.data(), original_header, kResourceHeaderBytes);
  uint32_t fetch[6];
  for (int i = 0; i < 6; ++i) fetch[i] = LoadBE32(header.data() + kD3dHeaderBytes + 4 * i);
  fetch[0] = (fetch[0] & 0x003FFFFF) | ((pitch_texels / 32) << 22);  // linear, this pitch
  fetch[1] = (fetch[1] & 0xF00) | f.xenos;                           // endian 0, address 0
  fetch[2] = (img.width - 1) | ((img.height - 1) << 13);
  fetch[3] = (fetch[3] & ~0x1FFEu) | kSwizzleXyzw;
  fetch[4] &= ~0x3FCu;                                               // mip levels 0 to 0
  fetch[5] &= 0x7FF;                                                 // no mips
  for (int i = 0; i < 6; ++i) StoreBE32(header.data() + kD3dHeaderBytes + 4 * i, fetch[i]);

  // The data: what D3D's layout says, and never less than the rows (with 32-row tiles).
  uint32_t data_size = Align(pitch_bytes * Align(rows, 32), 4096);
  const auto [base_size, mip_size] = LayoutSizes(ctx, base, header.data());
  data_size = std::max(data_size, base_size + mip_size);

  std::vector<uint8_t> out(12 + header_size + data_size, 0);
  uint8_t* p = out.data();
  StoreBE32(p + 0, kXpr2);
  StoreBE32(p + 4, header_size);
  StoreBE32(p + 8, data_size);
  StoreBE32(p + 12, 1);
  StoreBE32(p + 16, kTx2d);
  StoreBE32(p + 20, header_offset);
  StoreBE32(p + 24, kResourceHeaderBytes);
  StoreBE32(p + 28, name_offset);
  std::memcpy(p + 12 + name_offset, name.data(), name.size());
  std::memcpy(p + 12 + header_offset, header.data(), kResourceHeaderBytes);
  uint8_t* data = p + 12 + header_size;
  for (uint32_t y = 0; y < rows; ++y) {
    std::memcpy(data + size_t(y) * pitch_bytes, img.data.data() + size_t(y) * row_bytes, row_bytes);
  }
  return out;
}

}  // namespace

extern "C" REX_FUNC(sub_823FC250) {
  const uint32_t blob_address = ctx.r3.u32, blob_size = ctx.r4.u32;
  const uint8_t* blob = base + blob_address;
  const Index& mod = ModTextures();
  const bool logging = REXCVAR_GET(log_textures);
  Resource res;
  if ((mod.by_name.empty() && !logging) || !blob_address || !ReadResource(blob, blob_size, res)) {
    __imp__sub_823FC250(ctx, base);
    return;
  }

  // The texture's name: its own, or for the front end's "strName", its CRC-32.
  const bool named = !res.name.empty() && res.name != "strName";
  std::string key;
  if (named) {
    key = Lower(res.name);
  } else if (logging || !mod.by_crc.empty()) {
    key = fmt::format("{:08x}", Crc32(blob, blob_size));
  }
  const uint8_t* original_header = blob + 12 + res.header_offset;
  if (logging) {
    const uint32_t f2 = LoadBE32(original_header + kD3dHeaderBytes + 8);
    REXLOG_INFO("[textures] {} {}x{}{}", key.empty() ? res.name : key, (f2 & 0x1FFF) + 1, ((f2 >> 13) & 0x1FFF) + 1,
                named ? "" : " (front end)");
  }

  Replacement* r = nullptr;
  if (!key.empty()) {
    if (auto it = mod.by_name.find(key); it != mod.by_name.end()) r = it->second.get();
  }
  const Image* img = r ? Load(*r) : nullptr;
  if (!img) {
    __imp__sub_823FC250(ctx, base);
    return;
  }

  const std::vector<uint8_t> xpr2 = BuildXpr2(*img, original_header, key, ctx, base);
  auto* memory = REX_KERNEL_MEMORY();
  const uint32_t copy = memory->SystemHeapAlloc(uint32_t(xpr2.size()), 4096);
  if (!copy) {
    REXLOG_WARN("[textures] no memory for {} ({} bytes); the game's texture stays", key,
                xpr2.size());
    __imp__sub_823FC250(ctx, base);
    return;
  }
  std::memcpy(base + copy, xpr2.data(), xpr2.size());
  REXLOG_INFO("[textures] {} replaced by {} ({}x{} {})", key, r->path.filename().string(),
              img->width, img->height, img->format.name);
  ctx.r3.u64 = copy;
  ctx.r4.u64 = uint32_t(xpr2.size());
  __imp__sub_823FC250(ctx, base);
  memory->SystemHeapFree(copy);
}
