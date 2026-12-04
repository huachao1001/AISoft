// 安装包格式的实现：压缩、AiPy 产物定位、资源区改写。
#include "AiInstaller/archive.h"

#include <cstring>

#if defined(_WIN32)
#include <windows.h>

#include <compressapi.h>
#endif

namespace AiInstaller {
namespace {

#if defined(_WIN32)

// compressapi 的句柄都用 RAII 收：分多条 return 的路径上手写 Close 迟早
// 漏一条，而漏掉的句柄会让同一个块再压一次时拿到陈旧的内部状态。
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

bool compressBuffer(const std::uint8_t* data, std::size_t size,
                    std::vector<std::uint8_t>& out) {
  out.clear();
#if defined(_WIN32)
  CompressorHandle handle;
  if (!::CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle.value)) {
    return false;
  }
  // 先问上界再压。这次调用**故意返回 FALSE**（ERROR_INSUFFICIENT_BUFFER），
  // 但 bound 已经写好——判据只能看 bound，不能看返回值。看返回值的话，
  // 每个文件都会「压缩失败」。
  SIZE_T bound = 0;
  ::Compress(handle.value, data, size, nullptr, 0, &bound);
  if (bound == 0) {
    // 空输入连上界都不给（ERROR_INVALID_PARAMETER）。给一个合法的空块，
    // 让「零字节文件」也能走同一条路。
    if (size == 0) {
      out.push_back(0);
      return true;
    }
    return false;
  }
  out.resize(bound);
  SIZE_T written = 0;
  if (!::Compress(handle.value, data, size, out.data(), out.size(), &written)) {
    out.clear();
    return false;
  }
  out.resize(written);
  return true;
#else
  (void)data; (void)size;
  return false;
#endif
}

bool decompressBuffer(const std::uint8_t* packed, std::size_t packedSize,
                      std::size_t rawSize, std::vector<std::uint8_t>& out) {
  out.clear();
  out.resize(rawSize);
  if (rawSize == 0) return true;
#if defined(_WIN32)
  DecompressorHandle handle;
  if (!::CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle.value)) {
    return false;
  }
  SIZE_T written = 0;
  if (!::Decompress(handle.value, packed, packedSize, out.data(), out.size(), &written)) {
    out.clear();
    return false;
  }
  if (written != rawSize) {
    out.clear();
    return false;
  }
  return true;
#else
  (void)packed; (void)packedSize;
  return false;
#endif
}

bool bundleStartFrom(const std::uint8_t* last16, std::uint64_t total,
                     const std::uint8_t* resHeader, std::uint64_t* out);

bool findBundleStart(const std::vector<std::uint8_t>& image, std::uint64_t* out) {
  const std::size_t total = image.size();
  if (total < kAiPyTrailerSize + kAiPyResourceHeaderSize) return false;
  const std::uint8_t* last16 = image.data() + total - kAiPyTrailerSize;
  if (std::memcmp(last16, kAiPyMagic, 8) != 0) return false;
  const std::uint64_t codeSize = readU64(last16 + 8);
  if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) return false;
  const std::uint64_t codeStart = total - kAiPyTrailerSize - codeSize;
  if (codeStart < kAiPyResourceHeaderSize) return false;
  return bundleStartFrom(last16, total,
                         image.data() + codeStart - kAiPyResourceHeaderSize, out);
}

bool bundleStartFrom(const std::uint8_t* last16, std::uint64_t total,
                     const std::uint8_t* resHeader, std::uint64_t* out) {
  if (last16 == nullptr || out == nullptr) return false;
  if (total < kAiPyTrailerSize + kAiPyResourceHeaderSize) return false;
  if (std::memcmp(last16, kAiPyMagic, 8) != 0) return false;

  const std::uint64_t codeSize = readU64(last16 + 8);
  // 长度越界说明文件被截断或被改过：不猜。
  if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) return false;
  const std::uint64_t codeStart = total - kAiPyTrailerSize - codeSize;
  if (codeStart < kAiPyResourceHeaderSize) return false;

  if (resHeader == nullptr ||
      std::memcmp(resHeader, kAiPyResourceMagic, 8) != 0) {
    *out = codeStart;  // 没有资源区
    return true;
  }
  const std::uint32_t region = readU32(resHeader + 8);
  if (region == 0 || region > codeStart - kAiPyResourceHeaderSize) return false;
  *out = codeStart - kAiPyResourceHeaderSize - region;
  return true;
}

namespace {

// 资源区的格式见 aipy/bytecode.h：u32 条目数 + (text 名, text 内容) * n，
// text = u32 长度 + 字节。
struct ResourceEntry {  std::string name;
  std::vector<std::uint8_t> data;
};

bool parseResourceRegion(const std::uint8_t* region, std::size_t length,
                         std::vector<ResourceEntry>& out) {
  out.clear();
  std::size_t pos = 0;
  auto readU32At = [&](std::uint32_t* value) {
    if (pos + 4 > length) return false;
    *value = readU32(region + pos);
    pos += 4;
    return true;
  };
  auto readBlob = [&](std::vector<std::uint8_t>* blob) {
    std::uint32_t size = 0;
    if (!readU32At(&size)) return false;
    if (pos + size > length) return false;
    blob->assign(region + pos, region + pos + size);
    pos += size;
    return true;
  };

  std::uint32_t count = 0;
  if (!readU32At(&count) || count > 4096) return false;
  for (std::uint32_t i = 0; i < count; ++i) {
    std::vector<std::uint8_t> nameBytes;
    if (!readBlob(&nameBytes)) return false;
    ResourceEntry entry;
    entry.name.assign(nameBytes.begin(), nameBytes.end());
    if (!readBlob(&entry.data)) return false;
    out.push_back(std::move(entry));
  }
  return true;
}

std::vector<std::uint8_t> buildResourceRegion(const std::vector<ResourceEntry>& entries) {
  std::vector<std::uint8_t> region;
  appendU32(region, static_cast<std::uint32_t>(entries.size()));
  for (const ResourceEntry& entry : entries) {
    appendU32(region, static_cast<std::uint32_t>(entry.name.size()));
    region.insert(region.end(), entry.name.begin(), entry.name.end());
    appendU32(region, static_cast<std::uint32_t>(entry.data.size()));
    region.insert(region.end(), entry.data.begin(), entry.data.end());
  }
  return region;
}

}  // namespace

bool addResource(std::vector<std::uint8_t>& image, const std::string& name,
                 const std::vector<std::uint8_t>& data, std::string& error) {
  error.clear();
  if (name.empty()) {
    error = "资源名为空";
    return false;
  }

  const std::uint64_t total = image.size();
  if (total < kAiPyTrailerSize) {
    error = "不是 AiPy 打包产物";
    return false;
  }
  const std::uint8_t* last16 = image.data() + total - kAiPyTrailerSize;
  if (std::memcmp(last16, kAiPyMagic, 8) != 0) {
    error = "不是 AiPy 打包产物";
    return false;
  }
  const std::uint64_t codeSize = readU64(last16 + 8);
  if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) {
    error = "字节码索引损坏";
    return false;
  }
  const std::uint64_t codeStart = total - kAiPyTrailerSize - codeSize;

  std::vector<ResourceEntry> entries;
  std::uint64_t insertAt = codeStart;  // 没有资源区时插在字节码之前
  if (codeStart >= kAiPyResourceHeaderSize) {
    const std::uint8_t* header = image.data() + codeStart - kAiPyResourceHeaderSize;
    if (std::memcmp(header, kAiPyResourceMagic, 8) == 0) {
      const std::uint32_t regionSize = readU32(header + 8);
      if (regionSize == 0 || regionSize > codeStart - kAiPyResourceHeaderSize) {
        error = "资源区长度损坏";
        return false;
      }
      insertAt = codeStart - kAiPyResourceHeaderSize - regionSize;
      if (!parseResourceRegion(image.data() + insertAt, regionSize, entries)) {
        error = "资源区内容损坏";
        return false;
      }
    }
  }

  // 同名资源替换而不是追加：重复条目会让「改了一份但界面没变」取决于
  // 读取端先遇到哪一条。
  bool replaced = false;
  for (ResourceEntry& entry : entries) {
    if (entry.name != name) continue;
    entry.data = data;
    replaced = true;
    break;
  }
  if (!replaced) {
    ResourceEntry entry;
    entry.name = name;
    entry.data = data;
    entries.push_back(std::move(entry));
  }

  const std::vector<std::uint8_t> region = buildResourceRegion(entries);

  // 先剪掉旧资源区（含头），再把新的插回同一个位置。
  const std::uint64_t codeBlockStart = insertAt;
  image.erase(image.begin() + static_cast<std::ptrdiff_t>(codeBlockStart),
              image.begin() + static_cast<std::ptrdiff_t>(codeStart));

  std::vector<std::uint8_t> block = region;
  block.insert(block.end(), kAiPyResourceMagic,
               kAiPyResourceMagic + sizeof(kAiPyResourceMagic));
  appendU32(block, static_cast<std::uint32_t>(region.size()));

  image.insert(image.begin() + static_cast<std::ptrdiff_t>(codeBlockStart), block.begin(),
               block.end());
  return true;
}

}  // namespace AiInstaller
