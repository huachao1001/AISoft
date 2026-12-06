// `.pylib` 的实现。归档格式见头文件。
#include "pcc/backend/pylib.h"

#include "pcc/backend/fsutil.h"
#include "pcc/backend/json.h"

namespace pcc {
namespace {

// 支持的 manifest 格式版本。将来改结构时递增，好让旧打包器明确报错而不是
// 按旧字段拼出一条错的链接命令。
constexpr int kManifestFormatVersion = 1;

// 模块名 → 符号前缀：点换成下划线（`os.path` → `os_path`）。
//
// 与 toolchain.cpp 里那份是同一条规则。这里再写一遍是因为 manifest 解析
// 要在没有 toolchain 的情况下也能回答「这个模块的符号前缀是什么」——
// 单模块包没有 symbolPrefix 字段。
std::string symbolPrefixFor(const std::string& module) {
  std::string prefix = module;
  for (char& ch : prefix) {
    if (ch == '.') ch = '_';
  }
  return prefix;
}

}  // namespace

bool parseManifest(const std::string& text, PylibManifest* manifest,
                   std::string* error) {
  JsonValue root;
  if (!parseJson(text, &root) || !root.isObject()) {
    *error = "manifest.json is not a JSON object";
    return false;
  }

  manifest->module = root.getString("module");
  if (manifest->module.empty()) {
    *error = "manifest.json has no 'module' field";
    return false;
  }

  manifest->formatVersion = root.getInt("formatVersion", 0);
  if (manifest->formatVersion != kManifestFormatVersion) {
    // 版本不认识时停下：宁可报错，也不要拿半懂的字段继续。
    *error = "manifest format version " +
             std::to_string(manifest->formatVersion) +
             " is not supported (expected " +
             std::to_string(kManifestFormatVersion) + ")";
    return false;
  }

  manifest->nativeLibrary = root.getString("nativeLibrary");
  manifest->bytecode = root.getString("bytecode");
  manifest->subsystem = root.getString("subsystem");
  // 整库链接是 bool 字段。分两步取而不是加一个 getBool：这一处判据很直白，
  // 而为它扩展 JSON 接口会让「它能返回哪些类型」多一种（见 json.h 的 Type）。
  if (const JsonValue* whole = root.get("wholeArchive")) {
    manifest->wholeArchive = (whole->type == JsonValue::Type::Bool &&
                              whole->text == "true");
  }
  manifest->functions = jsonStringArray(root, "functions");
  manifest->bareNames = jsonStringArray(root, "bare_names");

  // platforms 是一个对象（平台键 → 归档内路径）。不用 map<string,string>
  // 取字段：我们的 JsonValue 的字段是 JsonValue，逐个取才拿得到值。
  if (const JsonValue* table = root.get("platforms")) {
    if (table->isObject()) {
      for (const auto& entry : table->fields) {
        if (entry.second.isString()) {
          manifest->platforms.emplace_back(entry.first, entry.second.text);
        }
      }
    }
  }

  // platform_files：平台 → {角色 → 归档内路径}。core.pylib 这种「一个平台
  // 带好几个库」的包用它，读取端按角色取（runtime / base / launcher），
  // 不按文件名猜。
  if (const JsonValue* table = root.get("platform_files")) {
    if (table->isObject()) {
      for (const auto& platform : table->fields) {
        if (!platform.second.isObject()) continue;
        std::vector<std::pair<std::string, std::string>> files;
        for (const auto& role : platform.second.fields) {
          if (role.second.isString()) {
            files.emplace_back(role.first, role.second.text);
          }
        }
        manifest->platformFiles.emplace_back(platform.first, std::move(files));
      }
    }
  }

  // payload：载荷文件表（模块 → [{role, path, triggerFunctions?}]）。
  //
  // 与 platform_files 分开：那张表是链接器输入，这张是「跟着产物走」的
  // 文件（右键菜单组件这类必须由外部进程加载的 DLL）。
  //
  // `triggerFunctions` 可选：给了就表示「脚本真的调了其中某个函数才带这个
  // 文件」。`os.shellmenu` 正是靠它把静态动词与动态组件分开的。
  if (const JsonValue* table = root.get("payload")) {
    if (table->isArray()) {
      for (const JsonValue& item : table->items) {
        if (!item.isObject()) continue;
        PylibPayload payload;
        payload.module = item.getString("module");
        payload.role = item.getString("role");
        payload.path = item.getString("path");
        if (payload.module.empty() || payload.role.empty() ||
            payload.path.empty()) {
          continue;
        }
        if (const JsonValue* triggers = item.get("triggerFunctions")) {
          if (triggers->isArray()) {
            for (const JsonValue& name : triggers->items) {
              if (name.isString() && !name.text.empty()) {
                payload.triggerFunctions.push_back(name.text);
              }
            }
          }
        }
        manifest->payloadFiles.push_back(std::move(payload));
      }
    }
  }

  // modules：合并归档的模块表。
  //
  // 每个模块带自己的函数清单、裸名与子系统。缺字段就取归档级的值——
  // 这样「只想改一个模块的 subsystem」不必把其余字段抄一遍。
  if (const JsonValue* table = root.get("modules")) {
    if (table->isArray()) {
      for (const JsonValue& item : table->items) {
        if (!item.isObject()) continue;
        PylibModule entry;
        entry.module = item.getString("module");
        if (entry.module.empty()) {
          *error = "manifest 'modules' entry has no module name";
          return false;
        }
        entry.symbolPrefix = item.getString("symbolPrefix");
        if (entry.symbolPrefix.empty()) {
          entry.symbolPrefix = entry.module;
          for (char& ch : entry.symbolPrefix) {
            if (ch == '.') ch = '_';
          }
        }
        entry.functions = jsonStringArray(item, "functions");
        entry.bareNames = jsonStringArray(item, "bare_names");
        entry.subsystem = item.getString("subsystem");
        manifest->modules.push_back(std::move(entry));
      }
    }
  }
  return true;
}

bool PylibManifest::moduleInfo(const std::string& name, PylibModule* out) const {
  for (const PylibModule& entry : modules) {
    if (entry.module != name) continue;
    *out = entry;
    return true;
  }
  // 单模块包：`module` 字段就是全部答案。不把它塞进 modules 数组是因为
  // 「有没有模块表」本身就是一条信息（打包器与测试都靠它区分两种形态）。
  if (modules.empty() && module == name) {
    out->module = module;
    out->symbolPrefix = symbolPrefixFor(module);
    out->functions = functions;
    out->bareNames = bareNames;
    out->subsystem = subsystem;
    return true;
  }
  return false;
}

std::string hostPlatformKey() {
#if defined(_WIN32)
  // 目前只认真实支持的这一种：x64 的 Windows。ARM64 / x86 还没有构建目标，
  // 宁可返回一个不会匹配任何包的名字，也不要猜一个能匹配上但链接会失败的。
#if defined(_M_X64)
  return "win-x64";
#else
  return "win-unknown";
#endif
#elif defined(__linux__)
  return "linux-x64";
#else
  return "unknown";
#endif
}

bool Pylib::open(const std::string& path, std::string* error) {
  path_ = path;
  if (!openZipFile(path, &archive_, error)) return false;

  std::vector<std::uint8_t> text;
  if (!archive_.readFile("manifest.json", &text, error)) return false;
  if (!parseManifest(std::string(text.begin(), text.end()), &manifest_,
                     error)) {
    *error = path + ": " + *error;
    return false;
  }

  // ── 文件名即身份 ──
  //
  // 归档文件名必须与 manifest 的 module 字段完全一致。不校验的后果实测过：
  // 一个名叫 `fs.pylib`、里面写着 `module: "os"` 的包会被当作 fs 链进去，
  // 而它注册的是 os。症状是「链接信息显示一切正常，运行时却报扩展函数
  // 没有链接进来」——那条错误会把排查引向按需链接，而真正的问题是包名
  // 与内容对不上。
  //
  // 为什么用文件名当唯一身份：脚本里 `import fs` 找的就是 `fs.pylib`，
  // 那是用户能看见的唯一名字。让 manifest 再声明一个不同的名字，等于允许
  // 「包叫什么」有两个答案。
  //
  // 合并包是唯一的例外，且例外本身是有身份的：`system.pylib` 的 module
  // 字段就必须是 `system`，它提供的模块列在 `modules` 里。所以校验没有
  // 放宽，只是「一个包可以声明多个模块」而已。
  const std::string stem = stripExtension(baseName(path));
  if (stem != manifest_.module) {
    *error = path + ": this archive is named '" + stem +
             "' but its manifest declares module '" + manifest_.module +
             "'; the file name must match the module name";
    return false;
  }
  return true;
}

std::string Pylib::libraryForHost() const {
  if (!manifest_.platforms.empty()) {
    const std::string wanted = hostPlatformKey();
    for (const auto& entry : manifest_.platforms) {
      if (entry.first == wanted) return entry.second;
    }
    // 有平台表但本机不在其中：返回空串，让 extractLibrary 报「不支持本平台」。
    return std::string();
  }
  return manifest_.nativeLibrary;
}

bool Pylib::extractLibrary(const std::string& outputPath, std::uint64_t* size,
                           std::string* error) const {
  const std::string library = libraryForHost();
  if (library.empty()) {
    if (!manifest_.platforms.empty()) {
      std::string available;
      for (const auto& entry : manifest_.platforms) {
        if (!available.empty()) available += ", ";
        available += entry.first;
      }
      *error = path_ + ": this module has no native library for " +
               hostPlatformKey() + " (available: " + available + ")";
    } else {
      *error = path_ + ": manifest has no 'nativeLibrary'";
    }
    return false;
  }
  std::vector<std::uint8_t> data;
  if (!archive_.readFile(library, &data, error)) {
    *error = path_ + ": " + *error;
    return false;
  }
  if (!writeFileBytes(outputPath, data)) {
    *error = "cannot write " + outputPath;
    return false;
  }
  if (size != nullptr) *size = data.size();
  return true;
}

std::vector<std::pair<std::string, std::string>> Pylib::filesForHost() const {
  const std::string wanted = hostPlatformKey();
  std::vector<std::pair<std::string, std::string>> files;

  // 多文件包优先：它才表达得了「一个平台好几个库」。
  for (const auto& platform : manifest_.platformFiles) {
    if (platform.first != wanted) continue;
    return platform.second;
  }
  // 单文件包：角色就用模块名。调用方只取那一个。
  for (const auto& entry : manifest_.platforms) {
    if (entry.first != wanted) continue;
    files.emplace_back(manifest_.module, entry.second);
    return files;
  }
  if (!manifest_.nativeLibrary.empty()) {
    files.emplace_back(manifest_.module, manifest_.nativeLibrary);
  }
  return files;
}

bool Pylib::extractFile(const std::string& role, const std::string& outputPath,
                        std::uint64_t* size, std::string* error) const {
  const std::vector<std::pair<std::string, std::string>> files = filesForHost();
  if (files.empty()) {
    *error = path_ + ": this module has no files for " + hostPlatformKey();
    return false;
  }
  std::string stored;
  std::string available;
  for (const auto& entry : files) {
    if (!available.empty()) available += ", ";
    available += entry.first;
    if (entry.first == role) stored = entry.second;
  }
  if (stored.empty()) {
    *error = path_ + ": this archive has no '" + role + "' for " +
             hostPlatformKey() + " (available: " + available + ")";
    return false;
  }
  std::vector<std::uint8_t> data;
  if (!archive_.readFile(stored, &data, error)) {
    *error = path_ + ": " + *error;
    return false;
  }
  if (!writeFileBytes(outputPath, data)) {
    *error = "cannot write " + outputPath;
    return false;
  }
  if (size != nullptr) *size = data.size();
  return true;
}

std::vector<PylibPayload> Pylib::payloadForModule(
    const std::string& module) const {
  std::vector<PylibPayload> out;
  for (const PylibPayload& payload : manifest_.payloadFiles) {
    if (payload.module == module) out.push_back(payload);
  }
  return out;
}

bool Pylib::readPayload(const std::string& storedPath,
                        std::vector<std::uint8_t>* out,
                        std::string* error) const {
  if (!archive_.readFile(storedPath, out, error)) {
    *error = path_ + ": " + *error;
    return false;
  }
  return true;
}

bool Pylib::readBytecode(std::vector<std::uint8_t>* out,
                         std::string* error) const {
  if (manifest_.bytecode.empty()) {
    *error = path_ + ": this module has no Python layer (no 'bytecode')";
    return false;
  }
  if (!archive_.readFile(manifest_.bytecode, out, error)) {
    *error = path_ + ": " + *error;
    return false;
  }
  return true;
}

std::string findPylibArchive(const std::string& directory,
                             const std::string& module) {
  const std::string name = module + ".pylib";
  const std::string direct = joinPath(directory, name);
  if (fileExists(direct)) return direct;
  const std::string nested = joinPath(joinPath(directory, "lib"), name);
  if (fileExists(nested)) return nested;
  return std::string();
}

std::string mergedArchiveName() { return "system.pylib"; }

std::string findPylibForModule(const std::string& directory,
                               const std::string& module,
                               std::string* error) {
  // ── 先具体、后合并 ──
  //
  // 目录里有 `fs.pylib` 就用它，哪怕是用户自己换进去的一份；只有没有时才
  // 问 `system.pylib`。这条顺序同时做到两件事：第三方库的路径与合并前
  // 一字不差（`<module>.pylib` 永远优先），而系统库不必各占一个文件。
  const std::string specific = findPylibArchive(directory, module);
  if (!specific.empty()) return specific;

  const std::string merged = findPylibArchive(directory, "system");
  if (merged.empty()) return std::string();

  Pylib pylib;
  std::string local;
  if (!pylib.open(merged, &local)) {
    if (error != nullptr) *error = local;
    return std::string();
  }
  PylibModule info;
  if (!pylib.manifest().moduleInfo(module, &info)) return std::string();
  // 调用方只关心「哪个文件装了这个模块」；模块名本身由它自己传进来。
  return merged;
}

}  // namespace pcc
