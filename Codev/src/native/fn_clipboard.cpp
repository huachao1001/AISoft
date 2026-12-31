// 剪贴板图片保存：把 CF_DIB 包装成 BMP 文件，供聊天输入框粘贴图片使用。
#include "aipy/pylib.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace {

struct BitmapFileHeader {
  uint16_t type;
  uint32_t size;
  uint16_t reserved1;
  uint16_t reserved2;
  uint32_t offBits;
};

// 计算 DIB 像素数据在 CF_DIB 内存中的偏移（含调色板/颜色掩码）。
std::size_t pixelOffset(const uint8_t* data, std::size_t available) {
  if (available < 40) return 0;
  uint32_t headerSize = *reinterpret_cast<const uint32_t*>(data);
  if (headerSize > available) return 0;
  uint16_t bitCount = *reinterpret_cast<const uint16_t*>(data + 14);
  uint32_t compression = *reinterpret_cast<const uint32_t*>(data + 16);
  uint32_t colorsUsed = *reinterpret_cast<const uint32_t*>(data + 32);
  std::size_t offset = headerSize;
  if (headerSize == 40 && compression == BI_BITFIELDS) offset += 12;
  if (bitCount <= 8) {
    std::size_t palette = static_cast<std::size_t>(colorsUsed > 0 ? colorsUsed : (1u << bitCount));
    offset += palette * 4;
  } else if (colorsUsed > 0) {
    offset += static_cast<std::size_t>(colorsUsed) * 4;
  }
  return std::min(offset, available);
}

aipy::Value saveClipboardImageImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value(std::string());
  if (!IsClipboardFormatAvailable(CF_DIB)) return aipy::Value(std::string());

  bool opened = false;
  for (int attempt = 0; attempt < 2 && !opened; ++attempt) {
    opened = OpenClipboard(nullptr) != FALSE;
    if (!opened) Sleep(1);
  }
  if (!opened) return aipy::Value(std::string());

  std::string saved;
  HANDLE handle = GetClipboardData(CF_DIB);
  if (handle != nullptr) {
    const std::size_t size = static_cast<std::size_t>(GlobalSize(handle));
    const auto* data = static_cast<const uint8_t*>(GlobalLock(handle));
    if (data != nullptr && size > 40) {
      const std::size_t off = pixelOffset(data, size);
      if (off > 0 && off < size) {
        BitmapFileHeader header{};
        header.type = 0x4D42;  // "BM"
        header.size = static_cast<uint32_t>(sizeof(BitmapFileHeader) + size);
        header.offBits = static_cast<uint32_t>(sizeof(BitmapFileHeader) + off);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
          out.write(reinterpret_cast<const char*>(&header),
                    static_cast<std::streamsize>(sizeof(header)));
          out.write(reinterpret_cast<const char*>(data),
                    static_cast<std::streamsize>(size));
          if (out.good()) saved = path;
        }
      }
      GlobalUnlock(handle);
    }
  }
  CloseClipboard();
  return aipy::Value(saved);
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, save_clipboard_image, saveClipboardImageImpl);
