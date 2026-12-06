// 安装包读取：在 AiPy 产物里定位「清单 + 逐文件压缩块」，按需解压。
//
// 布局见 AiInstaller/archive.h 文件头。
//
// ── 压缩与定位为什么就在这个文件里 ──
//
// pylib 的按需链接粒度是 `.obj`：`src/archive.cpp` 一旦单独成 obj，打包器
// 就会把它整个排除在 `setup_pylib.lib` 之外（它没有注册项），于是运行时
// 报「无法解析的外部符号」。把这两个函数放在这里，它们跟着 package.obj
// 一起进来——体积代价可忽略，而少一个「本库有第二份实现」的坑。
#include "package.h"

#include "AiInstaller/archive.h"
#include "internal.h"

#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

// compressapi 的实现不在 kernel32 里：CreateCompressor/Decompress 由
// cabinet.lib 提供，而 compressapi.h 没有 #pragma comment 自动链接它。
// 漏了这句的症状是链接期报「无法解析的外部符号 Decompress」。
#pragma comment(lib, "cabinet.lib")

#include <compressapi.h>
#endif

namespace aipy {
namespace setup {
namespace pkg {
namespace {

using AiInstaller::kAiPyResourceHeaderSize;
using AiInstaller::kAiPyTrailerSize;
using AiInstaller::kFormatVersion;
using AiInstaller::kPackageMagic;
using AiInstaller::kTrailerSize;
using AiInstaller::readU32;
using AiInstaller::readU64;

#if defined(_WIN32)

// compressapi 的句柄都用 RAII 收：多条 return 路径上手写 Close 迟早漏一条。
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

bool compressBlock(const std::uint8_t* data, std::size_t size,
                   std::vector<std::uint8_t>& out) {
  out.clear();
  CompressorHandle handle;
  if (!::CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle.value)) {
    return false;
  }
  SIZE_T bound = 0;
  // 这次调用**故意返回 FALSE**（ERROR_INSUFFICIENT_BUFFER），但 bound 已写好。
  // 判据只能看 bound——看返回值的话每个文件都会「压缩失败」。
  ::Compress(handle.value, data, size, nullptr, 0, &bound);
  if (bound == 0) {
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
}

bool decompressBlock(const std::uint8_t* packed, std::size_t packedSize,
                     std::size_t rawSize, std::vector<std::uint8_t>& out) {
  out.clear();
  out.resize(rawSize);
  if (rawSize == 0) return true;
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
}

bool bundleStartAt(const std::uint64_t codeStart, const std::uint8_t* resHeader,
                   std::uint64_t* out) {
  if (resHeader == nullptr ||
      std::memcmp(resHeader, AiInstaller::kAiPyResourceMagic, 8) != 0) {
    *out = codeStart;
    return true;
  }
  const std::uint32_t region = readU32(resHeader + 8);
  if (region == 0 || region > codeStart - kAiPyResourceHeaderSize) return false;
  *out = codeStart - kAiPyResourceHeaderSize - region;
  return true;
}

bool findBundleStartIn(const std::vector<std::uint8_t>& image, std::uint64_t* out) {
  const std::size_t total = image.size();
  if (total < kAiPyTrailerSize + kAiPyResourceHeaderSize) return false;
  const std::uint8_t* last16 = image.data() + total - kAiPyTrailerSize;
  if (std::memcmp(last16, AiInstaller::kAiPyMagic, 8) != 0) return false;
  const std::uint64_t codeSize = readU64(last16 + 8);
  if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) return false;
  const std::uint64_t codeStart = total - kAiPyTrailerSize - codeSize;
  if (codeStart < kAiPyResourceHeaderSize) return false;
  return bundleStartAt(codeStart, image.data() + codeStart - kAiPyResourceHeaderSize, out);
}

#endif

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
  while (end > begin &&
         (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) {
    --end;
  }
  return text.substr(begin, end - begin);
}

bool readRange(HANDLE handle, std::uint64_t offset, std::size_t size,
               std::vector<std::uint8_t>& out) {
  out.resize(size);
  if (size == 0) return true;
  LARGE_INTEGER seek{};
  seek.QuadPart = static_cast<LONGLONG>(offset);
  if (!::SetFilePointerEx(handle, seek, nullptr, FILE_BEGIN)) return false;
  std::size_t done = 0;
  while (done < size) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(size - done);
    if (!::ReadFile(handle, out.data() + done, want, &got, nullptr) || got == 0) {
      return false;
    }
    done += got;
  }
  return true;
}

}  // namespace

bool parseManifestFiles(const std::string& text, std::vector<File>& out,
                        std::string& error) {
  out.clear();
  // 只取 [files] 段里的 path / size；压缩块偏移由 `file.<n>.offset` 给。
  // 其余段（app / ui / commands / config）留给脚本自己解析——库不认识它们，
  // 那正是「应用侧只提供清单」这条分工的边界。
  struct Pending {
    std::string path;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint64_t packed = 0;
    bool install = true;
  };
  std::vector<Pending> pending;
  std::string section;
  std::size_t pos = 0;
  int lineNo = 0;
  while (pos <= text.size()) {
    const std::size_t eol = text.find('\n', pos);
    const std::size_t stop = eol == std::string::npos ? text.size() : eol;
    const std::string line = trim(text.substr(pos, stop - pos));
    pos = eol == std::string::npos ? text.size() + 1 : eol + 1;
    ++lineNo;
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line.front() == '[') {
      const std::size_t close = line.find(']');
      if (close == std::string::npos) {
        error = "第 " + std::to_string(lineNo) + " 行：段名缺少 ]";
        return false;
      }
      section = trim(line.substr(1, close - 1));
      for (char& ch : section) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      }
      continue;
    }
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) {
      error = "第 " + std::to_string(lineNo) + " 行：不是 key=value";
      return false;
    }
    if (section != "files") continue;

    const std::string key = trim(line.substr(0, eq));
    const std::string value = trim(line.substr(eq + 1));
    if (key.rfind("file.", 0) != 0) continue;
    const std::size_t dot = key.find('.', 5);
    if (dot == std::string::npos) continue;
    const int index = std::atoi(key.substr(5, dot - 5).c_str());
    if (index < 0) continue;
    if (static_cast<std::size_t>(index) >= pending.size()) {
      pending.resize(static_cast<std::size_t>(index) + 1);
    }
    Pending& entry = pending[static_cast<std::size_t>(index)];
    const std::string name = key.substr(dot + 1);
    if (name == "path") {
      entry.path = value;
    } else if (name == "offset") {
      entry.offset = std::strtoull(value.c_str(), nullptr, 10);
    } else if (name == "size") {
      entry.size = std::strtoull(value.c_str(), nullptr, 10);
    } else if (name == "packed") {
      entry.packed = std::strtoull(value.c_str(), nullptr, 10);
    } else if (name == "install") {
      entry.install = value != "0" && value != "false" && value != "no";
    }
  }

  for (const Pending& entry : pending) {
    if (entry.path.empty()) continue;
    File file;
    file.path = entry.path;
    file.offset = entry.offset;
    file.size = entry.size;
    file.packedSize = entry.packed;
    file.install = entry.install;
    out.push_back(file);
  }
  return true;
}

bool Package::openSelf(std::string& error) {
  error.clear();
  packaged_ = false;
  files_.clear();
  manifestText_.clear();

  selfPath_ = detail::selfExecutablePath();
  if (selfPath_.empty()) {
    error = "取不到安装器自身路径";
    return false;
  }

  HANDLE handle = ::CreateFileW(detail::toWide(selfPath_).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    error = "无法读取安装器自身";
    return false;
  }
  LARGE_INTEGER sizeInfo{};
  if (!::GetFileSizeEx(handle, &sizeInfo)) {
    ::CloseHandle(handle);
    error = "无法读取安装器自身";
    return false;
  }
  const std::uint64_t total = static_cast<std::uint64_t>(sizeInfo.QuadPart);
  if (total < kAiPyTrailerSize + kTrailerSize) {
    ::CloseHandle(handle);
    return false;  // 干净的 AiPy 应用：没有安装器数据
  }

  std::vector<std::uint8_t> trailer;
  std::vector<std::uint8_t> probe;
  if (!readRange(handle, total - kAiPyTrailerSize, kAiPyTrailerSize, trailer)) {
    ::CloseHandle(handle);
    return false;
  }
  const std::uint64_t codeSize = readU64(trailer.data() + 8);
  if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) {
    ::CloseHandle(handle);
    return false;
  }
  const std::uint64_t codeStart = total - kAiPyTrailerSize - codeSize;
  if (codeStart < kAiPyResourceHeaderSize ||
      !readRange(handle, codeStart - kAiPyResourceHeaderSize,
                 kAiPyResourceHeaderSize, probe)) {
    ::CloseHandle(handle);
    return false;
  }

  std::uint64_t bundleStart = 0;
  if (!bundleStartAt(codeStart, probe.data(), &bundleStart)) {
    ::CloseHandle(handle);
    return false;  // 不是 AiPy 产物
  }
  if (bundleStart < kTrailerSize) {
    ::CloseHandle(handle);  // 干净的 AiPy 应用
    return false;
  }

  std::vector<std::uint8_t> pkgTrailer;
  if (!readRange(handle, bundleStart - kTrailerSize, kTrailerSize, pkgTrailer)) {
    ::CloseHandle(handle);
    return false;
  }
  if (std::memcmp(pkgTrailer.data(), kPackageMagic, 8) != 0) {
    ::CloseHandle(handle);
    return false;
  }
  const std::uint32_t format = readU32(pkgTrailer.data() + 8);
  if (format != kFormatVersion) {
    ::CloseHandle(handle);
    error = "安装包格式版本不支持：" + std::to_string(format);
    return false;
  }
  const std::uint32_t manifestSize = readU32(pkgTrailer.data() + 12);
  const std::uint64_t dataOffset = readU64(pkgTrailer.data() + 16);
  const std::uint64_t dataSize = readU64(pkgTrailer.data() + 24);
  const std::uint64_t fileCount = readU64(pkgTrailer.data() + 32);

  // 数据必须正好落在 trailer 之前：这个等式同时校验偏移没被改坏。
  if (manifestSize > dataSize || dataOffset > bundleStart - kTrailerSize ||
      dataSize != bundleStart - kTrailerSize - dataOffset) {
    ::CloseHandle(handle);
    error = "安装包数据区损坏";
    return false;
  }

  std::vector<std::uint8_t> manifest;
  if (!readRange(handle, dataOffset, manifestSize, manifest)) {
    ::CloseHandle(handle);
    error = "无法读取安装包清单";
    return false;
  }
  ::CloseHandle(handle);

  manifestText_.assign(reinterpret_cast<const char*>(manifest.data()), manifest.size());

  std::vector<File> files;
  std::string parseError;
  if (!parseManifestFiles(manifestText_, files, parseError)) {
    error = "安装包清单无效：" + parseError;
    return false;
  }
  if (fileCount != files.size()) {
    error = "安装包文件数与清单不符";
    return false;
  }

  // 压缩块必须全部落在载荷区内。不校验的后果是解压时才报「数据截断」，
  // 而那时文件已经写了一半。
  //
  // 载荷为空是合法的：卸载工具就是把清单追加到安装器副本末尾、剥掉载荷得到
  // 的。它的清单仍带着原包的偏移，按载荷校验必然越界——而卸载只删文件，
  // 从不读压缩块。
  const std::uint64_t payloadSize = dataSize - manifestSize;
  if (payloadSize > 0) {
    for (const File& file : files) {
      if (file.offset > payloadSize || file.packedSize > payloadSize - file.offset) {
        error = "安装包内文件越界：" + file.path;
        return false;
      }
    }
  }

  files_ = std::move(files);
  dataOffset_ = dataOffset;
  manifestSize_ = manifestSize;
  payloadBase_ = dataOffset + manifestSize;
  payloadSize_ = payloadSize;
  packaged_ = true;
  return true;
}

const File* Package::find(const std::string& relativePath) const {
  for (const File& file : files_) {
    if (detail::samePath(file.path, relativePath)) return &file;
  }
  return nullptr;
}

std::string Package::extractFile(const File& file, const std::string& targetPath) const {
  if (!packaged_) return "安装包未打开";
  if (payloadSize_ == 0) return "安装包里没有可安装的文件：" + file.path;

  const std::string parent = detail::parentOf(targetPath);
  if (!parent.empty() && !detail::ensureDirectoryTree(parent)) {
    return "无法创建目录：" + parent;
  }

  HANDLE source = ::CreateFileW(detail::toWide(selfPath_).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (source == INVALID_HANDLE_VALUE) return "无法读取安装包";

  std::vector<std::uint8_t> packed;
  if (!readRange(source, payloadBase_ + file.offset,
                 static_cast<std::size_t>(file.packedSize), packed)) {
    ::CloseHandle(source);
    return "读取安装包失败：" + file.path;
  }
  ::CloseHandle(source);

  std::vector<std::uint8_t> raw;
  if (!decompressBlock(packed.data(), packed.size(),
                                     static_cast<std::size_t>(file.size), raw)) {
    return "解压失败：" + file.path;
  }

  HANDLE target = ::CreateFileW(detail::toWide(targetPath).c_str(), GENERIC_WRITE, 0,
                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (target == INVALID_HANDLE_VALUE) return "无法写入文件：" + targetPath;
  std::size_t done = 0;
  while (done < raw.size()) {
    DWORD put = 0;
    const DWORD want = static_cast<DWORD>(raw.size() - done);
    if (!::WriteFile(target, raw.data() + done, want, &put, nullptr) || put == 0) {
      ::CloseHandle(target);
      return "写入文件失败：" + targetPath;
    }
    done += put;
  }
  ::CloseHandle(target);
  return {};
}

bool Package::matchesTarget(const File& file,
                            const std::string& targetPath) const {
  if (!packaged_ || payloadSize_ == 0) return false;
  // 大小是最便宜的排除：不同就必然不一样，省掉一次解压。
  // 但**相同不能作为判据**——这正是原来的 bug。
  HANDLE target = ::CreateFileW(detail::toWide(targetPath).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (target == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER targetSize{};
  const bool sized = ::GetFileSizeEx(target, &targetSize) != 0;
  if (!sized || static_cast<std::uint64_t>(targetSize.QuadPart) != file.size) {
    ::CloseHandle(target);
    return false;
  }

  std::vector<std::uint8_t> packed;
  HANDLE source = ::CreateFileW(detail::toWide(selfPath_).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (source == INVALID_HANDLE_VALUE) {
    ::CloseHandle(target);
    return false;
  }
  const bool read =
      readRange(source, payloadBase_ + file.offset,
                static_cast<std::size_t>(file.packedSize), packed);
  ::CloseHandle(source);
  if (!read) {
    ::CloseHandle(target);
    return false;
  }

  std::vector<std::uint8_t> raw;
  if (!decompressBlock(packed.data(), packed.size(),
                       static_cast<std::size_t>(file.size), raw)) {
    ::CloseHandle(target);
    return false;
  }

  // 分块比较：安装包里的文件最大可以到几十 MB，一次读进内存没必要。
  std::size_t at = 0;
  bool same = true;
  std::vector<std::uint8_t> chunk(64 * 1024);
  while (at < raw.size()) {
    const std::size_t want =
        std::min<std::size_t>(chunk.size(), raw.size() - at);
    DWORD got = 0;
    if (!::ReadFile(target, chunk.data(), static_cast<DWORD>(want), &got, nullptr) ||
        got != want) {
      same = false;
      break;
    }
    for (std::size_t i = 0; i < want; ++i) {
      if (chunk[i] != raw[at + i]) {
        same = false;
        break;
      }
    }
    if (!same) break;
    at += want;
  }
  ::CloseHandle(target);
  return same;
}

std::uint64_t Package::bundleStartOfSelf() const {
  // 数据右边界 = 清单起点 + 清单 + 压缩块 + trailer。
  return dataOffset_ + manifestSize_ + payloadSize_ + kTrailerSize;
}

std::string Package::copyRange(void* sourceHandle, void* targetHandle,
                               std::uint64_t offset, std::uint64_t size) {
  HANDLE source = static_cast<HANDLE>(sourceHandle);
  HANDLE target = static_cast<HANDLE>(targetHandle);
  LARGE_INTEGER seek{};
  seek.QuadPart = static_cast<LONGLONG>(offset);
  if (!::SetFilePointerEx(source, seek, nullptr, FILE_BEGIN)) return "无法定位源文件";

  std::vector<unsigned char> buffer(1 << 20);
  std::uint64_t remaining = size;
  while (remaining > 0) {
    DWORD got = 0;
    const DWORD want =
        static_cast<DWORD>(remaining < buffer.size() ? remaining : buffer.size());
    if (!::ReadFile(source, buffer.data(), want, &got, nullptr) || got == 0) {
      return "复制中断";
    }
    DWORD put = 0;
    if (!::WriteFile(target, buffer.data(), got, &put, nullptr) || put != got) {
      return "写入中断";
    }
    remaining -= got;
  }
  return {};
}

std::string Package::copySelfTo(const std::string& targetPath) const {
  const std::string parent = detail::parentOf(targetPath);
  if (!parent.empty() && !detail::ensureDirectoryTree(parent)) {
    return "无法创建目录：" + parent;
  }

  HANDLE source = ::CreateFileW(detail::toWide(selfPath_).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (source == INVALID_HANDLE_VALUE) return "无法读取安装器自身";

  LARGE_INTEGER sizeInfo{};
  ::GetFileSizeEx(source, &sizeInfo);
  const std::uint64_t total = static_cast<std::uint64_t>(sizeInfo.QuadPart);

  HANDLE target = ::CreateFileW(detail::toWide(targetPath).c_str(), GENERIC_WRITE, 0,
                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (target == INVALID_HANDLE_VALUE) {
    ::CloseHandle(source);
    return "无法写入：" + targetPath;
  }

  // 剪掉安装器数据，保留前后的资源区、字节码与索引——副本仍是一个能独立
  // 运行的应用（图标也沿用安装包本体写入的资源）。
  std::string error;
  if (packaged_) {
    const std::uint64_t dataEnd = bundleStartOfSelf();
    error = copyRange(source, target, 0, dataOffset_);
    if (error.empty()) error = copyRange(source, target, dataEnd, total - dataEnd);
  } else {
    error = copyRange(source, target, 0, total);
  }
  ::CloseHandle(source);
  ::CloseHandle(target);
  if (!error.empty()) return "复制安装器失败：" + targetPath;
  return {};
}

// 清单里的 `file.<n>.path` 条数。读取端拿它和 trailer 里的文件数对账，
// 两边不一致就整包拒绝——所以写 trailer 时必须给出真实条数。
std::uint64_t countManifestFiles(const std::string& manifestText) {
  std::vector<File> files;
  std::string error;
  if (!parseManifestFiles(manifestText, files, error)) return 0;
  return static_cast<std::uint64_t>(files.size());
}

std::string embedManifestIn(const std::string& exePath,
                            const std::string& manifestText) {
  if (exePath.empty()) return "卸载程序路径为空";

  std::vector<std::uint8_t> image;
  if (!detail::readWholeFile(exePath, image)) return "无法打开卸载程序：" + exePath;

  std::size_t total = image.size();
  if (total < kAiPyTrailerSize + kTrailerSize) return "卸载程序过小，不是有效的安装器副本";

  // 先剪掉已有的安装器数据（可能是从安装包复制时残留的，也可能是重复调用）。
  {
    std::uint64_t bytecodeStart = 0;
    const std::uint8_t* last16 = image.data() + total - kAiPyTrailerSize;
    const std::uint64_t codeSize = readU64(last16 + 8);
    if (codeSize == 0 || codeSize > total - kAiPyTrailerSize) {
      return "卸载程序缺少字节码索引";
    }
    bytecodeStart = total - kAiPyTrailerSize - codeSize;
    if (bytecodeStart >= kAiPyResourceHeaderSize) {
      std::uint64_t bundle = 0;
      if (bundleStartAt(bytecodeStart,
                        image.data() + bytecodeStart - kAiPyResourceHeaderSize,
                        &bundle)) {
        if (bundle >= kTrailerSize) {
          const std::uint8_t* old = image.data() + bundle - kTrailerSize;
          if (std::memcmp(old, kPackageMagic, 8) == 0) {
            const std::uint64_t oldData = readU64(old + 16);
            if (oldData < bundle) {
              image.erase(image.begin() + static_cast<std::ptrdiff_t>(oldData),
                          image.begin() + static_cast<std::ptrdiff_t>(bundle));
            }
          }
        }
      }
    }
  }

  total = image.size();
  std::uint64_t insertAt = 0;
  if (!findBundleStartIn(image, &insertAt)) {
    return "卸载程序不是 AiPy 产物";
  }

  std::vector<std::uint8_t> block(manifestText.begin(), manifestText.end());
  std::uint8_t newTrailer[kTrailerSize] = {};
  std::memcpy(newTrailer, kPackageMagic, 8);
  auto putU32 = [&newTrailer](std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) newTrailer[at + i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
  };
  auto putU64 = [&newTrailer](std::size_t at, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) newTrailer[at + i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
  };
  putU32(8, kFormatVersion);
  putU32(12, static_cast<std::uint32_t>(manifestText.size()));
  putU64(16, insertAt);
  putU64(24, static_cast<std::uint64_t>(manifestText.size()));
  // 文件数必须与清单里的 `file.<n>` 条数一致：读取端用它对账，写 0 会被
  // 判成「文件数与清单不符」，卸载工具一启动就报错。
  putU64(32, countManifestFiles(manifestText));
  block.insert(block.end(), newTrailer, newTrailer + kTrailerSize);

  image.insert(image.begin() + static_cast<std::ptrdiff_t>(insertAt), block.begin(),
               block.end());
  if (!detail::writeWholeFile(exePath, image)) return "无法写入卸载程序清单";
  return {};
}

}  // namespace pkg
}  // namespace setup
}  // namespace aipy
