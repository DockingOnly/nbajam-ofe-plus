// Front-end movies edited at startup; see nbajam_prompts.h. The PlayStation prompt edits are
// those of tools/button_prompts.py, which explains them and can write them out as a mod for
// testing; the text field edit (kFields) is only here.

#include "nbajam_prompts.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <string_view>
#include <system_error>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>

#include <dock/dock_pad.h>

#include "nbajam_mods.h"

#ifdef _WIN32
#include <windows.h>
#endif

REXCVAR_DEFINE_STRING(button_prompts, "auto", "nbajam/Game",
                      "Button prompts in the menus: xbox, playstation, or auto (PlayStation when a "
                      "PlayStation controller is connected as the game starts)");

namespace nbajam {
namespace {

using Bytes = std::vector<uint8_t>;

constexpr std::string_view kFrontEnd = "data/xenon/fe/bounce/";

// Movies whose frames labelled Xenon/PS3 (FrXenon/FrPS3) are button or controller art.
constexpr std::string_view kLabelled[] = {
    "parts/helpbarcallout.ast",
    "parts/popups/popupbutton.ast",
    "popups/commonpopup.ast",
    "components/keyboardkey.ast",
    "components/jamnet/roadtripfeed.ast",
    "screens/playnow/profileselect.ast",
    "parts/controller/controllerindicator.ast",
    "parts/controller/controllerlabel.ast",
    "parts/controller/controllerstar.ast",
    "components/extras/howtoplay.ast",
    "screens/ingame/tutorial/tutorial_blockchallenge.ast",
    "screens/ingame/tutorial/tutorial_blockflickup.ast",
    "screens/ingame/tutorial/tutorial_dunkflickup.ast",
    "screens/ingame/tutorial/tutorial_playermovement.ast",
    "screens/ingame/tutorial/tutorial_shootflickup.ast",
    "screens/ingame/tutorial/tutorial_shove.ast",
    "screens/ingame/tutorial/tutorial_steal.ast",
};

// Platform tests on button art: the equals2 comparing the platform with PS3 becomes greater,
// which is true on the 360 ("EA_PLATFORM_XENON" > "EA_PLATFORM_PS3", "Xenon" > "PS3"). The
// seven bytes ending with it are checked first, so a mod's own copy is left alone.
struct Test {
  std::string_view movie;
  uint32_t at;
  std::array<uint8_t, 7> expect;
};
constexpr uint8_t kEquals2 = 0x49, kGreater = 0x67;
constexpr Test kTests[] = {
    {"components/carousel.ast", 0x135C, {0xAF, 0x4F, 0xAF, 0x50, 0xAF, 0x51, kEquals2}},  // LT/RT
    {"components/jamnet/jamfeed.ast", 0x24E7, {0xAF, 0x49, 0xAF, 0x4B, 0xAF, 0x4C, kEquals2}},
    {"screens/extras/controls.ast", 0x8085, {0xAF, 0x2A, 0xAF, 0x2B, 0xAF, 0x2C, kEquals2}},
    {"screens/jamprofile/jamprofile.ast", 0x62C7, {0x18, 0x4E, 0xA3, 0x01, 0x19, 0x4E, kEquals2}},
};

// Text fields made bigger, whatever the prompts: the JAMnet panel's status message, which holds
// the port's patch notes (nbajam_patch_notes.cpp), from 5 centred lines to the whole panel. A
// text character's bounds are 4 floats at +16, its alignment at +36 (0 left, 2 centre) and its
// font size at +44; a placement's x and y are at +32 and +36. Each is checked first, so a mod's
// own copy is left alone.
struct Field {
  std::string_view movie;
  uint32_t text;        // the text character
  uint32_t placement;   // where it is placed
  float bounds[4];      // expected, then wanted
  float x, y;
  float new_bounds[4];
  uint32_t alignment;
  float size;
  float new_x, new_y;
};
constexpr Field kFields[] = {
    {"components/jamnet/jamfeed.ast", 0xCC0, 0x1FA0, {-2, -2, 332, 112}, 69, 150.1f,
     {-2, -2, 440, 420}, 0, 14, 14, 40},
};

// ---------------------------------------------------------------------------------------------
// Inflate (RFC 1951) inside a zlib wrapper, after Mark Adler's puff.

class Inflater {
 public:
  Inflater(const uint8_t* in, size_t size) : in_(in), size_(size) {}

  std::optional<Bytes> Run(size_t expected) {
    if (size_ < 2 || (in_[0] & 0x0F) != 8 || ((in_[0] << 8) | in_[1]) % 31 || (in_[1] & 0x20)) {
      return std::nullopt;
    }
    pos_ = 2;
    out_.reserve(expected);
    int last;
    do {
      last = Bits(1);
      const int type = Bits(2);
      bool ok = false;
      if (type == 0) {
        ok = Stored();
      } else if (type == 1) {
        ok = Fixed();
      } else if (type == 2) {
        ok = Dynamic();
      }
      if (!ok || error_) {
        return std::nullopt;
      }
    } while (!last);
    if (out_.size() != expected) {
      return std::nullopt;
    }
    return std::move(out_);
  }

 private:
  struct Huffman {
    std::array<int16_t, 16> count{};
    std::array<int16_t, 288> symbol{};
  };

  int Bits(int need) {
    uint32_t value = bit_buffer_;
    while (bit_count_ < need) {
      if (pos_ >= size_) {
        error_ = true;
        return 0;
      }
      value |= uint32_t(in_[pos_++]) << bit_count_;
      bit_count_ += 8;
    }
    bit_buffer_ = value >> need;
    bit_count_ -= need;
    return int(value & ((1u << need) - 1));
  }

  bool Stored() {
    bit_buffer_ = 0;
    bit_count_ = 0;
    if (pos_ + 4 > size_) {
      return false;
    }
    const size_t length = in_[pos_] | (in_[pos_ + 1] << 8);
    const size_t inverse = in_[pos_ + 2] | (in_[pos_ + 3] << 8);
    pos_ += 4;
    if (length != (~inverse & 0xFFFF) || pos_ + length > size_) {
      return false;
    }
    out_.insert(out_.end(), in_ + pos_, in_ + pos_ + length);
    pos_ += length;
    return true;
  }

  static void Build(Huffman& h, const int16_t* lengths, int n) {
    h.count.fill(0);
    for (int s = 0; s < n; ++s) {
      ++h.count[lengths[s]];
    }
    std::array<int16_t, 16> offsets{};
    for (int len = 1; len < 15; ++len) {
      offsets[len + 1] = int16_t(offsets[len] + h.count[len]);
    }
    for (int s = 0; s < n; ++s) {
      if (lengths[s]) {
        h.symbol[offsets[lengths[s]]++] = int16_t(s);
      }
    }
  }

  int Decode(const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
      code |= Bits(1);
      const int count = h.count[len];
      if (code - count < first) {
        return h.symbol[index + (code - first)];
      }
      index += count;
      first = (first + count) << 1;
      code <<= 1;
      if (error_) {
        break;
      }
    }
    return -1;
  }

  bool Codes(const Huffman& lengths, const Huffman& distances) {
    static constexpr int16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10,  11,  13,
                                                15, 17, 19, 23, 27, 31, 35, 43,  51,  59,
                                                67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr int16_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr int16_t kDistanceBase[30] = {
        1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr int16_t kDistanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                                   6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
      int symbol = Decode(lengths);
      if (symbol < 0 || error_) {
        return false;
      }
      if (symbol < 256) {
        out_.push_back(uint8_t(symbol));
        continue;
      }
      if (symbol == 256) {
        return true;
      }
      symbol -= 257;
      if (symbol >= 29) {
        return false;
      }
      const size_t length = size_t(kLengthBase[symbol] + Bits(kLengthExtra[symbol]));
      const int d = Decode(distances);
      if (d < 0 || d >= 30) {
        return false;
      }
      const size_t distance = size_t(kDistanceBase[d] + Bits(kDistanceExtra[d]));
      if (error_ || distance > out_.size()) {
        return false;
      }
      const size_t from = out_.size() - distance;
      for (size_t i = 0; i < length; ++i) {
        out_.push_back(out_[from + i]);
      }
    }
  }

  bool Fixed() {
    std::array<int16_t, 288> lengths{};
    for (int s = 0; s < 288; ++s) {
      lengths[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : 8;
    }
    Huffman literal, distance;
    Build(literal, lengths.data(), 288);
    std::array<int16_t, 30> distance_lengths;
    distance_lengths.fill(5);
    Build(distance, distance_lengths.data(), 30);
    return Codes(literal, distance);
  }

  bool Dynamic() {
    static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                           11, 4,  12, 3, 13, 2, 14, 1, 15};
    const int literals = Bits(5) + 257, distances = Bits(5) + 1, codes = Bits(4) + 4;
    if (literals > 286 || distances > 30) {
      return false;
    }
    std::array<int16_t, 320> lengths{};
    for (int i = 0; i < codes; ++i) {
      lengths[kOrder[i]] = int16_t(Bits(3));
    }
    Huffman code_lengths;
    Build(code_lengths, lengths.data(), 19);
    int index = 0;
    while (index < literals + distances) {
      int symbol = Decode(code_lengths);
      if (symbol < 0 || error_) {
        return false;
      }
      if (symbol < 16) {
        lengths[index++] = int16_t(symbol);
        continue;
      }
      int16_t value = 0;
      int repeat;
      if (symbol == 16) {
        if (index == 0) {
          return false;
        }
        value = lengths[index - 1];
        repeat = 3 + Bits(2);
      } else if (symbol == 17) {
        repeat = 3 + Bits(3);
      } else {
        repeat = 11 + Bits(7);
      }
      if (index + repeat > literals + distances) {
        return false;
      }
      while (repeat--) {
        lengths[index++] = value;
      }
    }
    if (lengths[256] == 0) {
      return false;
    }
    Huffman literal, distance;
    Build(literal, lengths.data(), literals);
    Build(distance, lengths.data() + literals, distances);
    return Codes(literal, distance);
  }

  const uint8_t* in_;
  size_t size_;
  size_t pos_ = 0;
  uint32_t bit_buffer_ = 0;
  int bit_count_ = 0;
  bool error_ = false;
  Bytes out_;
};

// ---------------------------------------------------------------------------------------------
// BGFA1.05 archives (tools/bgfa.py has the layout; integers little-endian).

uint64_t LoadLE(const Bytes& d, size_t at, int width) {
  uint64_t v = 0;
  for (int i = width - 1; i >= 0; --i) {
    v = (v << 8) | d[at + i];
  }
  return v;
}

void StoreLE(Bytes& d, size_t at, int width, uint64_t v) {
  for (int i = 0; i < width; ++i) {
    d[at + i] = uint8_t(v >> (8 * i));
  }
}

uint32_t LoadBE32(const Bytes& d, size_t at) {
  if (at + 4 > d.size()) {
    throw std::out_of_range("movie offset");
  }
  return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16) | (uint32_t(d[at + 2]) << 8) | d[at + 3];
}

void StoreBE32(Bytes& d, size_t at, uint32_t v) {
  if (at + 4 > d.size()) {
    throw std::out_of_range("movie offset");
  }
  for (int i = 0; i < 4; ++i) {
    d[at + i] = uint8_t(v >> (24 - 8 * i));
  }
}

uint32_t FloatBits(float f) {
  uint32_t v;
  std::memcpy(&v, &f, sizeof(v));
  return v;
}

// Makes a text field bigger (kFields); false if the movie isn't as expected.
bool ResizeField(Bytes& apt, const Field& f) {
  try {
    for (int i = 0; i < 4; ++i) {
      if (LoadBE32(apt, f.text + 16 + 4 * i) != FloatBits(f.bounds[i])) {
        return false;
      }
    }
    if (LoadBE32(apt, f.placement + 32) != FloatBits(f.x) ||
        LoadBE32(apt, f.placement + 36) != FloatBits(f.y)) {
      return false;
    }
    for (int i = 0; i < 4; ++i) {
      StoreBE32(apt, f.text + 16 + 4 * i, FloatBits(f.new_bounds[i]));
    }
    StoreBE32(apt, f.text + 36, f.alignment);
    StoreBE32(apt, f.text + 44, FloatBits(f.size));
    StoreBE32(apt, f.placement + 32, FloatBits(f.new_x));
    StoreBE32(apt, f.placement + 36, FloatBits(f.new_y));
    return true;
  } catch (const std::out_of_range&) {
    return false;
  }
}

struct Entry {
  size_t row;  // where its row starts in the table
  uint32_t tag;
  uint64_t offset, stored, size;
  bool compressed;
};

struct Archive {
  std::array<uint8_t, 8> widths;
  std::vector<Entry> entries;
};

constexpr uint32_t kAptTag = 0xD6234926, kAptConstTag = 0xD5234926;

std::optional<Archive> ParseArchive(const Bytes& d) {
  if (d.size() < 0x40 || std::memcmp(d.data(), "BGFA1.05", 8) != 0) {
    return std::nullopt;
  }
  Archive a;
  const auto count = LoadLE(d, 0x0C, 4), header = LoadLE(d, 0x10, 4);
  std::memcpy(a.widths.data(), d.data() + 0x20, 8);
  const auto types = LoadLE(d, 0x28, 4), name_length = LoadLE(d, 0x2C, 4);
  const auto& w = a.widths;
  size_t row_size = 1 + name_length;
  for (int k = 1; k <= 5; ++k) {
    if (w[k] > 8) {
      return std::nullopt;
    }
    row_size += w[k];
  }
  const size_t table = header + 4 * types;
  if (types > 64 || table + row_size * count > d.size()) {
    return std::nullopt;
  }
  for (uint64_t i = 0; i < count; ++i) {
    Entry e;
    e.row = table + row_size * i;
    size_t o = e.row + 1;
    const auto type = LoadLE(d, o, w[1]);
    o += w[1] + w[2];
    e.offset = LoadLE(d, o, w[3]) << w[6];
    o += w[3];
    e.stored = LoadLE(d, o, w[4]);
    o += w[4];
    e.size = e.stored + LoadLE(d, o, w[5]);
    e.compressed = d[e.row] & 1;
    if (type >= types || e.offset + e.stored > d.size()) {
      return std::nullopt;
    }
    e.tag = uint32_t(LoadLE(d, header + 4 * type, 4));
    e.tag = (e.tag >> 24) | ((e.tag >> 8) & 0xFF00) | ((e.tag << 8) & 0xFF0000) | (e.tag << 24);
    a.entries.push_back(e);
  }
  return a;
}

std::optional<Bytes> EntryData(const Bytes& d, const Entry& e) {
  if (!e.compressed) {
    return Bytes(d.begin() + e.offset, d.begin() + e.offset + e.stored);
  }
  return Inflater(d.data() + e.offset, e.stored).Run(e.size);
}

// ---------------------------------------------------------------------------------------------
// The movie edits.

constexpr uint32_t kSignature = 0x09876543;

std::string CString(const Bytes& d, size_t at) {
  std::string s;
  while (at < d.size() && d[at]) {
    s.push_back(char(d[at++]));
  }
  return s;
}

// Exchanges the Xenon and PS3 label pointers in every sprite that has both. Returns the number
// of pairs, or -1 if the movie doesn't read as expected.
int SwapLabels(Bytes& apt, const Bytes& constants) {
  try {
    const uint32_t movie = LoadBE32(constants, 20);
    const uint32_t count = LoadBE32(apt, movie + 28), characters = LoadBE32(apt, movie + 32);
    int swapped = 0;
    for (uint32_t n = 0; n <= count; ++n) {
      const uint32_t ch = n ? LoadBE32(apt, characters + 4 * (n - 1)) : movie;
      if (!ch || (n && ch == movie) || LoadBE32(apt, ch + 4) != kSignature) {
        continue;
      }
      const uint32_t kind = LoadBE32(apt, ch);
      if (kind != 5 && kind != 9) {  // sprites and the movie have frames
        continue;
      }
      std::vector<std::pair<std::string, uint32_t>> labels;
      const uint32_t frames = LoadBE32(apt, ch + 16), frame_table = LoadBE32(apt, ch + 20);
      for (uint32_t f = 0; f < frames; ++f) {
        const uint32_t items = LoadBE32(apt, frame_table + 8 * f);
        const uint32_t item_table = LoadBE32(apt, frame_table + 8 * f + 4);
        for (uint32_t k = 0; k < items; ++k) {
          const uint32_t item = LoadBE32(apt, item_table + 4 * k);
          if (LoadBE32(apt, item) == 2) {  // frame label
            labels.emplace_back(CString(apt, LoadBE32(apt, item + 4)), item + 4);
          }
        }
      }
      auto find = [&](std::string_view name) -> std::optional<uint32_t> {
        for (const auto& [label, at] : labels) {
          if (label == name) {
            return at;
          }
        }
        return std::nullopt;
      };
      for (auto [xenon, ps3] : {std::pair{"Xenon", "PS3"}, std::pair{"FrXenon", "FrPS3"}}) {
        auto a = find(xenon), b = find(ps3);
        if (a && b) {
          for (int i = 0; i < 4; ++i) {
            std::swap(apt[*a + i], apt[*b + i]);
          }
          ++swapped;
        }
      }
    }
    return swapped;
  } catch (const std::out_of_range&) {
    return -1;
  }
}

// The archive with its movie's edits, appended uncompressed with its entry pointed at it, or
// nullopt (and why) if nothing could be done.
std::optional<Bytes> PatchArchive(std::string_view movie, Bytes d, bool playstation,
                                  std::string& why) {
  auto archive = ParseArchive(d);
  if (!archive) {
    why = "not an archive this version reads";
    return std::nullopt;
  }
  const Entry* apt_entry = nullptr;
  std::optional<Bytes> apt, constants;
  for (const auto& e : archive->entries) {
    if (e.tag != kAptTag && e.tag != kAptConstTag) {
      continue;
    }
    auto data = EntryData(d, e);
    if (!data) {
      why = "can't unpack its movie";
      return std::nullopt;
    }
    // The two entries' ids can be swapped: tell them by content.
    if (data->size() > 8 && std::memcmp(data->data(), "Apt Data", 8) == 0) {
      apt = std::move(data);
      apt_entry = &e;
    } else if (data->size() > 17 && std::memcmp(data->data(), "Apt constant file", 17) == 0) {
      constants = std::move(data);
    }
  }
  if (!apt || !constants) {
    why = "has no movie";
    return std::nullopt;
  }
  bool changed = false;
  for (const auto& field : kFields) {
    if (field.movie != movie) {
      continue;
    }
    if (ResizeField(*apt, field)) {
      changed = true;
    } else {
      REXLOG_WARN("front end: {} isn't the game's own; its text field is left alone", movie);
    }
  }
  for (auto labelled : kLabelled) {
    if (playstation && labelled == movie) {
      const int swapped = SwapLabels(*apt, *constants);
      if (swapped < 0) {
        why = "its movie doesn't read as expected";
        return std::nullopt;
      }
      changed |= swapped > 0;
    }
  }
  for (const auto& test : kTests) {
    if (!playstation || test.movie != movie) {
      continue;
    }
    const size_t start = test.at + 1 - test.expect.size();
    if (test.at < apt->size() &&
        std::memcmp(apt->data() + start, test.expect.data(), test.expect.size()) == 0) {
      (*apt)[test.at] = kGreater;
      changed = true;
    } else {
      REXLOG_WARN("button prompts: {} isn't the game's own; its platform test is left alone",
                  movie);
    }
  }
  if (!changed) {
    why = "nothing to change";
    return std::nullopt;
  }
  const auto& w = archive->widths;
  const size_t align = size_t(1) << w[6];
  d.resize((d.size() + align - 1) / align * align, 0);
  const uint64_t offset = d.size();
  d.insert(d.end(), apt->begin(), apt->end());
  size_t field = apt_entry->row + 1 + w[1] + w[2];
  for (auto [width, value] : {std::pair<int, uint64_t>{w[3], offset >> w[6]},
                              std::pair<int, uint64_t>{w[4], apt->size()},
                              std::pair<int, uint64_t>{w[5], 0}}) {
    if (width < 8 && value >> (8 * width)) {
      why = "too big for its archive's table";
      return std::nullopt;
    }
    StoreLE(d, field, width, value);
    field += width;
  }
  d[apt_entry->row] &= 0xFE;  // stored, not compressed
  return d;
}

// ---------------------------------------------------------------------------------------------

std::optional<Bytes> ReadFile(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    return std::nullopt;
  }
  Bytes data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return f.bad() ? std::nullopt : std::optional<Bytes>(std::move(data));
}

// Writes only when the file differs, so a cache that's already right is left as it is.
bool WriteIfChanged(const std::filesystem::path& path, const Bytes& data) {
  if (auto old = ReadFile(path); old && *old == data) {
    return true;
  }
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
  return bool(f);
}

// Whether a PlayStation controller (Sony's USB vendor id) is connected, by USB or Bluetooth.
// Raw Input lists HID devices without a window.
bool PlayStationPadConnected() {
#ifdef _WIN32
  UINT count = 0;
  if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || !count) {
    return false;
  }
  std::vector<RAWINPUTDEVICELIST> devices(count);
  count = GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
  if (count == UINT(-1)) {
    return false;
  }
  for (UINT i = 0; i < count; ++i) {
    if (devices[i].dwType != RIM_TYPEHID) {
      continue;
    }
    RID_DEVICE_INFO info{};
    info.cbSize = sizeof(info);
    UINT size = sizeof(info);
    if (GetRawInputDeviceInfoW(devices[i].hDevice, RIDI_DEVICEINFO, &info, &size) == UINT(-1)) {
      continue;
    }
    // Generic Desktop page: joystick (4) or gamepad (5).
    if (info.hid.dwVendorId == 0x054C && info.hid.usUsagePage == 1 &&
        (info.hid.usUsage == 4 || info.hid.usUsage == 5)) {
      return true;
    }
  }
#endif
  return false;
}

bool UsePlayStationPrompts() {
  const std::string choice = REXCVAR_GET(button_prompts);
  if (choice == "playstation") {
    REXLOG_INFO("button prompts: PlayStation");
    return true;
  }
  if (choice == "xbox") {
    REXLOG_INFO("button prompts: Xbox");
    return false;
  }
  if (choice != "auto") {
    REXLOG_WARN("button_prompts = \"{}\" is not xbox, playstation or auto; using auto", choice);
  }
  const bool connected = PlayStationPadConnected();
  // RecompLauncher says which controller the player has (RECOMPLAUNCHER_PAD: xbox or
  // playstation); it can see one behind Steam Input that the HID list shows as something else.
  const char* pad = std::getenv("RECOMPLAUNCHER_PAD");
  const bool launcher_says = pad && std::string_view(pad) == "playstation";
  REXLOG_INFO("button prompts: {} (auto: {} PlayStation controller connected{})",
              connected || launcher_says ? "PlayStation" : "Xbox", connected ? "a" : "no",
              launcher_says ? "; RecompLauncher reports one" : "");
  return connected || launcher_says;
}

}  // namespace

std::filesystem::path BuildFrontEndMovies(rex::Runtime* runtime) {
  // Dock UI's prompts (the settings menu, the achievements panel, toasts) take the same choice;
  // with "auto" they follow the controllers connected, as the movies do at startup.
  const std::string choice = REXCVAR_GET(button_prompts);
  dock::SetPadStyle(choice == "playstation" ? dock::PadStyle::kPlayStation
                    : choice == "xbox"      ? dock::PadStyle::kXbox
                                            : dock::PadStyle::kAuto);
  if (!runtime) {
    return {};
  }
  const bool playstation = UsePlayStationPrompts();
  if (runtime->cache_root().empty()) {
    REXLOG_ERROR("front end: no cache folder to put the edited movies in");
    return {};
  }
  // (The folder's name is from when it only held the PlayStation movies.)
  const auto out = runtime->cache_root() / "button_prompts";
  const auto game = std::filesystem::absolute(runtime->game_data_root());

  std::vector<std::string_view> movies(std::begin(kLabelled), std::end(kLabelled));
  for (const auto& test : kTests) {
    movies.push_back(test.movie);
  }
  for (const auto& field : kFields) {
    if (std::find(movies.begin(), movies.end(), field.movie) == movies.end()) {
      movies.push_back(field.movie);
    }
  }
  int written = 0;
  for (auto movie : movies) {
    const auto relative = std::filesystem::path(std::string(kFrontEnd) + std::string(movie));
    std::error_code ec;
    const bool resized = std::any_of(std::begin(kFields), std::end(kFields),
                                     [&](const Field& f) { return f.movie == movie; });
    if (!playstation && !resized) {
      std::filesystem::remove(out / relative, ec);  // from a start with PlayStation prompts
      continue;
    }
    auto source = game / relative;
    for (const auto& layer : ActiveMods()) {  // the highest mod's copy, else the game's
      if (std::filesystem::is_regular_file(layer.root / relative, ec)) {
        source = layer.root / relative;
      }
    }
    auto data = ReadFile(source);
    if (!data) {
      REXLOG_WARN("front end: can't read {}", source.string());
      std::filesystem::remove(out / relative, ec);
      continue;
    }
    std::string why;
    auto patched = PatchArchive(movie, std::move(*data), playstation, why);
    if (!patched) {
      REXLOG_WARN("front end: {} left as it is: {}", source.string(), why);
      std::filesystem::remove(out / relative, ec);
      continue;
    }
    if (!WriteIfChanged(out / relative, *patched)) {
      REXLOG_ERROR("front end: can't write {}", (out / relative).string());
      return {};
    }
    ++written;
  }
  REXLOG_INFO("front end: {} edited movies ({} prompts) in {}", written,
              playstation ? "PlayStation" : "Xbox", out.string());
  return written ? out : std::filesystem::path();
}

}  // namespace nbajam
