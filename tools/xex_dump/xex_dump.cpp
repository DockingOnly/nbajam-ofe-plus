// xex_dump: write the decrypted, decompressed memory image of an XEX2 (the PE "basefile"
// laid out as it is mapped at its load address), for Ghidra and our own scripts.
//
//   xex_dump default.xex default.pe
//
// Uses the ReXGlue runtime's AES and LZX code (rexruntime.dll), so it decodes exactly as
// the recompiler does. Retail key only (this project targets one retail XBLA package).

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

void aes_decrypt_buffer(const uint8_t* session_key, const uint8_t* input_buffer,
                        const size_t input_size, uint8_t* output_buffer, const size_t output_size);
int lzx_decompress(const void* lzx_data, size_t lzx_len, void* dest, size_t dest_len,
                   uint32_t window_size, void* window_data, size_t window_data_len);

static const uint8_t kRetailKey[16] = {0x20, 0xB1, 0x85, 0xA5, 0x9D, 0x28, 0xFD, 0xC3,
                                       0x40, 0x58, 0x3F, 0xBB, 0x08, 0x96, 0xBF, 0x91};

static uint32_t be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
static uint16_t be16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: xex_dump <default.xex> <out.pe>\n");
    return 2;
  }
  std::ifstream in(argv[1], std::ios::binary);
  std::vector<uint8_t> x((std::istreambuf_iterator<char>(in)), {});
  if (x.size() < 0x18 || std::memcmp(x.data(), "XEX2", 4) != 0) {
    std::fprintf(stderr, "not an XEX2 file\n");
    return 1;
  }
  const uint32_t header_size = be32(&x[8]);
  const uint32_t sec = be32(&x[0x10]);
  const uint32_t count = be32(&x[0x14]);
  const uint32_t image_size = be32(&x[sec + 4]);
  const uint32_t load_address = be32(&x[sec + 0x110]);

  const uint8_t* ffi = nullptr;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t* h = &x[0x18 + i * 8];
    if (be32(h) == 0x000003FF) ffi = &x[be32(h + 4)];
  }
  if (!ffi) {
    std::fprintf(stderr, "no file format header\n");
    return 1;
  }
  const uint32_t ffi_size = be32(ffi);
  const uint16_t encryption = be16(ffi + 4), compression = be16(ffi + 6);

  // Payload after the headers, decrypted (AES-128-CBC, IV 0) with the session key.
  std::vector<uint8_t> data(x.begin() + header_size, x.end());
  if (encryption == 1) {
    uint8_t session_key[16];
    aes_decrypt_buffer(kRetailKey, &x[sec + 0x150], 16, session_key, 16);
    std::vector<uint8_t> out(data.size());
    aes_decrypt_buffer(session_key, data.data(), data.size(), out.data(), out.size());
    data.swap(out);
  }

  std::vector<uint8_t> image(image_size, 0);
  if (compression == 0) {
    std::memcpy(image.data(), data.data(), std::min<size_t>(data.size(), image_size));
  } else if (compression == 1) {
    // Basic: (data size, zero size) pairs.
    size_t src = 0, dst = 0;
    for (uint32_t o = 8; o + 8 <= ffi_size; o += 8) {
      const uint32_t n = be32(ffi + o), z = be32(ffi + o + 4);
      std::memcpy(&image[dst], &data[src], n);
      src += n;
      dst += n + z;
    }
  } else if (compression == 2) {
    // Normal: a chain of blocks {next block size, next block SHA-1, chunks of [u16 size][LZX]},
    // whose chunks concatenate into one LZX stream.
    const uint32_t window_size = be32(ffi + 8);
    uint32_t block_size = be32(ffi + 12);
    std::vector<uint8_t> lzx;
    const uint8_t* p = data.data();
    while (block_size) {
      const uint8_t* next = p + block_size;
      const uint32_t next_size = be32(p);
      p += 4 + 20;
      for (;;) {
        const uint16_t chunk = be16(p);
        p += 2;
        if (!chunk) break;
        lzx.insert(lzx.end(), p, p + chunk);
        p += chunk;
      }
      p = next;
      block_size = next_size;
    }
    int rc = lzx_decompress(lzx.data(), lzx.size(), image.data(), image.size(), window_size,
                            nullptr, 0);
    if (rc) {
      std::fprintf(stderr, "lzx_decompress failed (%d): wrong key or damaged file\n", rc);
      return 1;
    }
  } else {
    std::fprintf(stderr, "unsupported compression %u\n", compression);
    return 1;
  }

  if (image[0] != 'M' || image[1] != 'Z') {
    std::fprintf(stderr, "result has no MZ header: wrong key?\n");
    return 1;
  }
  std::ofstream(argv[2], std::ios::binary)
      .write(reinterpret_cast<const char*>(image.data()), image.size());
  std::printf("%s: %u bytes, load address %08X\n", argv[2], image_size, load_address);
  return 0;
}
