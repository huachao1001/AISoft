// XPRESS_HUFF 的块级压缩 / 解压。
//
// ── Compress 查上界那次调用故意返回 FALSE ──
//
// 第一次 `Compress(..., nullptr, 0, &bound)` 一定失败（ERROR_INSUFFICIENT_
// BUFFER），但需要的字节数已经写进 `bound`。把返回值当判据会得到「每个
// 文件都压缩失败」——而那正是这个库最早的 bug。判据只能看 `bound` 是否为 0。
//
// ── 空输入 ──
//
// `Compress` 对零字节输入连上界都不给（ERROR_INVALID_PARAMETER）。安装包
// 里允许有零字节文件，所以这里自己产出一个 1 字节的块；解码时 rawSize == 0
// 直接返回空，不碰解压器。
#include "aipy/archive/codec.h"

#include <cstring>

#if defined(_WIN32)
#include <windows.h>

// CreateCompressor / Decompress 由 cabinet.lib 提供，compressapi.h 没有
// 自动链接它。漏了这句的症状是链接期报「无法解析的外部符号 Decompress」。
#pragma comment(lib, "cabinet.lib")

#include <compressapi.h>
#endif

namespace aipy {
namespace archive {
namespace {

#if defined(_WIN32)

// 句柄用 RAII 收：多条 return 路径上手写 Close 迟早漏一条。
struct CompressorHandle {
  COMPRESSOR_HANDLE value = nullptr;
  ~CompressorHandle() {
    if (value != nullptr) ::CloseCompressor(value);
  }
};

struct DecompressorHandle {
  DECOMPRESSOR_HANDLE value = nullptr;
  ~DecompressorHandle() {
    if (value != nullptr) ::CloseDecompressor(value);
  }
};

#endif

}  // namespace

bool available() {
#if defined(_WIN32)
  COMPRESSOR_HANDLE handle = nullptr;
  COMPRESSOR_HANDLE* out = &handle;
  if (::CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, out)) {
    ::CloseCompressor(handle);
    return true;
  }
  return false;
#else
  return false;
#endif
}

bool compressBuffer(const std::uint8_t* data, std::size_t size,
                    std::vector<std::uint8_t>* out) {
  out->clear();
#if defined(_WIN32)
  if (size > 0 && data == nullptr) return false;

  CompressorHandle handle;
  if (!::CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr,
                          &handle.value)) {
    return false;
  }

  // 上界这次调用**故意失败**，但 bound 已写好。判据只能看 bound。
  SIZE_T bound = 0;
  ::Compress(handle.value, data, size, nullptr, 0, &bound);
  if (bound == 0) {
    // 零字节输入不给上界（ERROR_INVALID_PARAMETER）。产出一个合法空块。
    if (size == 0) {
      out->push_back(0);
      return true;
    }
    return false;
  }

  out->resize(bound);
  SIZE_T written = 0;
  if (!::Compress(handle.value, data, size, out->data(), out->size(),
                  &written)) {
    out->clear();
    return false;
  }
  out->resize(written);
  return true;
#else
  (void)data;
  (void)size;
  return false;
#endif
}

bool decompressBuffer(const std::uint8_t* packed, std::size_t packedSize,
                      std::size_t rawSize, std::vector<std::uint8_t>* out) {
  out->clear();
  if (rawSize == 0) return true;  // 空文件：不需要解压器
#if defined(_WIN32)
  if (packed == nullptr || packedSize == 0) return false;

  DecompressorHandle handle;
  if (!::CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr,
                            &handle.value)) {
    return false;
  }
  out->resize(rawSize);
  SIZE_T written = 0;
  if (!::Decompress(handle.value, packed, packedSize, out->data(), out->size(),
                    &written)) {
    out->clear();
    return false;
  }
  // 长度不符说明块被截断或读错了偏移：宁可报错，也不返回一段半截数据。
  if (written != rawSize) {
    out->clear();
    return false;
  }
  return true;
#else
  (void)packed;
  (void)packedSize;
  return false;
#endif
}

}  // namespace archive
}  // namespace aipy

