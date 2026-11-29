// 打包/解包 exe 的实现。
//
// ── 为什么先写临时文件再改名 ──
//
// 中途失败不会留下「看起来像 exe、实际截断」的产物。Windows 上还会挡住
// 直接覆盖正在运行的同名 exe，改名顺带绕开这一点。
//
// ── 为什么要检查 launcher 本身没被打包过 ──
//
// 对一个已经打包过的 exe 再打包会产出双层嵌套，而它仍然能跑（读最内层），
// 症状是「改了脚本但输出没变」——这类静默错误最难查，所以在入口就拦住。
#include "pcc/backend/bundle.h"

#include "pcc/backend/fsutil.h"
#include "pcc/backend/pack.h"
#include "pcc/diagnostics.h"

#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace pcc {
namespace {

// 所有文件操作都走宽字符版本：路径可能带中文，ANSI 的 `fopen` 会把它按
// 当前代码页重新解释，于是产物落到「名字看起来像、但不是同一个」的文件
// 上。实测症状：写 `probe065_比较.bc`，磁盘上出现 `probe065_姣旇緝.bc`，
// 调用方按原路径检查时只看到「没有产物」。
std::FILE* openFile(const std::string& path, bool writing) {
#ifdef _WIN32
  return _wfopen(utf8ToWide(path).c_str(), writing ? L"wb" : L"rb");
#else
  return std::fopen(path.c_str(), writing ? "wb" : "rb");
#endif
}

void removeFile(const std::string& path) {
#ifdef _WIN32
  _wremove(utf8ToWide(path).c_str());
#else
  std::remove(path.c_str());
#endif
}

bool renameFile(const std::string& from, const std::string& to) {
#ifdef _WIN32
  return _wrename(utf8ToWide(from).c_str(), utf8ToWide(to).c_str()) == 0;
#else
  return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

bool readWholeFile(const std::string& path, std::vector<std::uint8_t>* out) {
  std::FILE* handle = openFile(path, false);
  if (handle == nullptr) return false;
  std::fseek(handle, 0, SEEK_END);
  const long size = std::ftell(handle);
  if (size < 0) {
    std::fclose(handle);
    return false;
  }
  std::fseek(handle, 0, SEEK_SET);
  out->resize(static_cast<std::size_t>(size));
  const std::size_t got =
      size == 0 ? 0 : std::fread(out->data(), 1, out->size(), handle);
  std::fclose(handle);
  return got == out->size();
}

bool fileExistsLocal(const std::string& path) {
  std::FILE* handle = openFile(path, false);
  if (handle == nullptr) return false;
  std::fclose(handle);
  return true;
}

void writeU64(std::vector<std::uint8_t>* out, std::uint64_t value) {
  for (int shift = 0; shift < 64; shift += 8) {
    out->push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
  }
}

void writeU32(std::vector<std::uint8_t>* out, std::uint32_t value) {
  for (int shift = 0; shift < 32; shift += 8) {
    out->push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
  }
}

// u32 长度 + 原始字节。与字节码格式里的 `text` 同一个形状，于是两侧
// 用的是同一种「读到长度就切一片」的读法。
void writeBlob(std::vector<std::uint8_t>* out, const void* data,
               std::size_t size) {
  writeU32(out, static_cast<std::uint32_t>(size));
  const std::uint8_t* bytes = static_cast<const std::uint8_t*>(data);
  out->insert(out->end(), bytes, bytes + size);
}

std::uint64_t readU64(const std::uint8_t* bytes) {
  std::uint64_t value = 0;
  for (int index = 0; index < 8; ++index) {
    value |= static_cast<std::uint64_t>(bytes[index]) << (index * 8);
  }
  return value;
}

}  // namespace

bool readTrailer(const std::string& path, std::uint64_t* length) {
  std::FILE* handle = openFile(path, false);
  if (handle == nullptr) return false;

  std::fseek(handle, 0, SEEK_END);
  const long size = std::ftell(handle);
  if (size < static_cast<long>(kTrailerSize)) {
    std::fclose(handle);
    return false;
  }

  std::fseek(handle, size - static_cast<long>(kTrailerSize), SEEK_SET);
  std::uint8_t trailer[kTrailerSize] = {0};
  const std::size_t got = std::fread(trailer, 1, kTrailerSize, handle);
  std::fclose(handle);
  if (got != kTrailerSize) return false;
  if (std::memcmp(trailer, kBundleMagic, 8) != 0) return false;

  const std::uint64_t payload = readU64(trailer + 8);
  // 长度越界说明文件被截断过。当作没有索引，让调用方报清晰的错误，
  // 而不是按一个错误的偏移去读。
  if (payload == 0 || payload > static_cast<std::uint64_t>(size) - kTrailerSize) {
    return false;
  }
  *length = payload;
  return true;
}

bool bundleExecutable(
    const std::string& launcher, const std::string& bytecode,
    const std::string& output, std::uint64_t* size, std::string* error,
    const std::vector<std::pair<std::string, std::string>>& resources) {
  if (!fileExistsLocal(launcher)) {
    *error = diag::fileNotFound(launcher);
    return false;
  }
  if (!fileExistsLocal(bytecode)) {
    *error = diag::fileNotFound(bytecode);
    return false;
  }

  std::uint64_t existing = 0;
  if (readTrailer(launcher, &existing)) {
    *error = diag::alreadyBundled(launcher);
    return false;
  }

  std::vector<std::uint8_t> payload;
  if (!readWholeFile(bytecode, &payload)) {
    *error = diag::fileNotFound(bytecode);
    return false;
  }
  if (payload.empty()) {
    *error = diag::emptyBytecode(bytecode);
    return false;
  }
  if (payload.size() < sizeof(kBytecodeMagic) ||
      std::memcmp(payload.data(), kBytecodeMagic, sizeof(kBytecodeMagic)) != 0) {
    *error = diag::notBytecode(bytecode);
    return false;
  }

  // 资源区：u32 条目数 + (名字, 内容) * n。
  //
  // 名字撞车在这里就报错，而不是让后写的覆盖先写的：两个 XML 都叫 `main`
  // 时，产出必须失败——否则「改了 titlebar.xml 但界面没变」这种症状会
  // 引向错误的方向（人会去查资源加载，而问题在打包清单）。
  //
  // 报错只说名字不够：`main.xml` 与 `main.json` 撞车时，作者看着目录里
  // 两个不同的文件名，得想一会儿才明白「名字是去掉扩展名的」。
  std::vector<std::uint8_t> region;
  if (!resources.empty()) {
    writeU32(&region, static_cast<std::uint32_t>(resources.size()));
    for (std::size_t i = 0; i < resources.size(); ++i) {
      const std::string& name = resources[i].first;
      if (name.empty()) {
        *error = "resource name is empty (a file under assets/ with no name)";
        return false;
      }
      for (std::size_t j = 0; j < i; ++j) {
        if (resources[j].first == name) {
          *error = "duplicate resource name '" + name +
                   "': a resource name is the file name without its "
                   "extension, so assets/" + name + ".xml and assets/" + name +
                   ".json (or any two files with the same stem) collide; "
                   "rename one of them";
          return false;
        }
      }
      writeBlob(&region, name.data(), name.size());
      writeBlob(&region, resources[i].second.data(), resources[i].second.size());
    }
  }

  std::vector<std::uint8_t> image;
  if (!readWholeFile(launcher, &image)) {
    *error = diag::fileNotFound(launcher);
    return false;
  }

  // 顺序必须是 [launcher][资源区][资源头][字节码][尾部索引]。
  //
  // 资源区一旦落到字节码和尾部之间，尾部那 8 字节长度算出来的起点就指向
  // 资源中间了——`loadAttached` 会读到垃圾并静默退化成「这不是打包产物」，
  // 症状是双击后弹「读不到自己的映像文件」。这条顺序是格式的一部分。
  if (!region.empty()) {
    image.insert(image.end(), region.begin(), region.end());
    image.insert(image.end(), kResourceMagic,
                 kResourceMagic + sizeof(kResourceMagic));
    writeU32(&image, static_cast<std::uint32_t>(region.size()));
  }

  image.insert(image.end(), payload.begin(), payload.end());
  image.insert(image.end(), kBundleMagic,
               kBundleMagic + sizeof(kBundleMagic));
  writeU64(&image, static_cast<std::uint64_t>(payload.size()));

  // 临时文件 + 改名。
  const std::string temp = output + ".tmp";
  {
    std::FILE* handle = openFile(temp, true);
    if (handle == nullptr) {
      *error = "cannot open " + temp + " for writing";
      return false;
    }
    const std::size_t written =
        std::fwrite(image.data(), 1, image.size(), handle);
    std::fclose(handle);
    if (written != image.size()) {
      *error = "short write to " + temp;
      return false;
    }
  }
  // MSVC 的 rename 不覆盖已存在的目标，先删掉再改名（与 os.replace 等价）。
  removeFile(output);
  if (!renameFile(temp, output)) {
    *error = "cannot rename " + temp + " to " + output;
    return false;
  }

  *size = static_cast<std::uint64_t>(image.size());
  return true;
}

bool extractBytecode(const std::string& path, const std::string& output,
                     std::uint64_t* size, std::string* error) {
  std::uint64_t length = 0;
  if (!readTrailer(path, &length)) {
    *error = diag::noEmbeddedScript(path);
    return false;
  }

  std::FILE* handle = openFile(path, false);
  if (handle == nullptr) {
    *error = diag::fileNotFound(path);
    return false;
  }
  std::fseek(handle, 0, SEEK_END);
  const long total = std::ftell(handle);
  const long offset =
      total - static_cast<long>(kTrailerSize) - static_cast<long>(length);
  std::fseek(handle, offset, SEEK_SET);
  std::vector<std::uint8_t> payload(static_cast<std::size_t>(length));
  const std::size_t got =
      std::fread(payload.data(), 1, payload.size(), handle);
  std::fclose(handle);
  if (got != payload.size()) {
    *error = "short read from " + path;
    return false;
  }

  std::FILE* out = openFile(output, true);
  if (out == nullptr) {
    *error = "cannot open " + output + " for writing";
    return false;
  }
  const std::size_t written = std::fwrite(payload.data(), 1, payload.size(), out);
  std::fclose(out);
  if (written != payload.size()) {
    *error = "short write to " + output;
    return false;
  }
  *size = static_cast<std::uint64_t>(payload.size());
  return true;
}

bool readResources(const std::string& path,
                   std::vector<std::pair<std::string, std::uint32_t>>* out) {
  if (out == nullptr) return false;
  out->clear();

  std::vector<std::uint8_t> image;
  if (!readWholeFile(path, &image)) return false;

  std::uint64_t codeLength = 0;
  if (!readTrailer(path, &codeLength)) return true;  // 裸 launcher：没有资源
  if (codeLength == 0 ||
      codeLength > static_cast<std::uint64_t>(image.size()) - kTrailerSize) {
    return false;
  }
  const std::size_t codeStart =
      image.size() - static_cast<std::size_t>(kTrailerSize) -
      static_cast<std::size_t>(codeLength);
  if (codeStart < kResourceHeaderSize) return true;

  const std::size_t headerStart = codeStart - kResourceHeaderSize;
  const std::uint8_t* header = image.data() + headerStart;
  if (std::memcmp(header, kResourceMagic, 8) != 0) return true;

  std::uint32_t region = 0;
  for (int i = 0; i < 4; ++i) {
    region |= static_cast<std::uint32_t>(header[8 + i]) << (i * 8);
  }
  if (region == 0 || region > headerStart) return false;

  const std::size_t regionStart = headerStart - region;
  std::size_t offset = regionStart;
  auto readU32At = [&](std::uint32_t* value) -> bool {
    if (offset + 4 > image.size()) return false;
    *value = 0;
    for (int i = 0; i < 4; ++i) {
      *value |= static_cast<std::uint32_t>(image[offset + i]) << (i * 8);
    }
    offset += 4;
    return true;
  };
  auto readBlobAt = [&](const std::uint8_t** data, std::uint32_t* size) -> bool {
    if (!readU32At(size)) return false;
    if (offset + *size > image.size()) return false;
    *data = image.data() + offset;
    offset += *size;
    return true;
  };

  std::uint32_t count = 0;
  if (!readU32At(&count) || count > 4096) return false;
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::uint8_t* name = nullptr;
    std::uint32_t nameSize = 0;
    if (!readBlobAt(&name, &nameSize)) return false;
    const std::uint8_t* body = nullptr;
    std::uint32_t bodySize = 0;
    if (!readBlobAt(&body, &bodySize)) return false;
    out->emplace_back(
        std::string(reinterpret_cast<const char*>(name), nameSize), bodySize);
  }
  return true;
}

bool readResourceContent(const std::string& path, const std::string& name,
                         std::vector<std::uint8_t>* out) {
  if (out == nullptr) return false;
  out->clear();

  std::vector<std::uint8_t> image;
  if (!readWholeFile(path, &image)) return false;

  std::uint64_t codeLength = 0;
  if (!readTrailer(path, &codeLength)) return false;
  if (codeLength == 0 ||
      codeLength > static_cast<std::uint64_t>(image.size()) - kTrailerSize) {
    return false;
  }
  const std::size_t codeStart =
      image.size() - static_cast<std::size_t>(kTrailerSize) -
      static_cast<std::size_t>(codeLength);
  if (codeStart < kResourceHeaderSize) return false;

  const std::size_t headerStart = codeStart - kResourceHeaderSize;
  const std::uint8_t* header = image.data() + headerStart;
  if (std::memcmp(header, kResourceMagic, 8) != 0) return false;

  std::uint32_t region = 0;
  for (int i = 0; i < 4; ++i) {
    region |= static_cast<std::uint32_t>(header[8 + i]) << (i * 8);
  }
  if (region == 0 || region > headerStart) return false;

  std::size_t offset = headerStart - region;
  auto readU32At = [&](std::uint32_t* value) -> bool {
    if (offset + 4 > image.size()) return false;
    *value = 0;
    for (int i = 0; i < 4; ++i) {
      *value |= static_cast<std::uint32_t>(image[offset + i]) << (i * 8);
    }
    offset += 4;
    return true;
  };
  auto readBlobAt = [&](const std::uint8_t** data, std::uint32_t* size) -> bool {
    if (!readU32At(size)) return false;
    if (offset + *size > image.size()) return false;
    *data = image.data() + offset;
    offset += *size;
    return true;
  };

  std::uint32_t count = 0;
  if (!readU32At(&count) || count > 4096) return false;
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::uint8_t* entryName = nullptr;
    std::uint32_t nameSize = 0;
    if (!readBlobAt(&entryName, &nameSize)) return false;
    const std::uint8_t* body = nullptr;
    std::uint32_t bodySize = 0;
    if (!readBlobAt(&body, &bodySize)) return false;
    const std::string entry(reinterpret_cast<const char*>(entryName), nameSize);
    if (entry != name) continue;
    out->assign(body, body + bodySize);
    return true;
  }
  return false;
}

}  // namespace pcc
