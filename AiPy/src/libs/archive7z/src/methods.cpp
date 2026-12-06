// 三种句柄的方法表。
//
// ── 为什么用方法表而不是 33 个模块级函数 ──
//
// 模块级形态是 `archive7z.entry_size(h, i)`：每个函数都要把句柄、下标、
// 出参摆平，脚本还得自己记住「哪个函数属于哪个句柄」。方法表让脚本写
// `pack.entry(i)`——句柄与它的操作在语法上就是绑定的，而 33 个签名只在
// 这一处出现。
//
// ── 句柄的释放靠 destroy 兜底 ──
//
// `open` 拿到文件句柄，`extract_begin` 拿到会话。脚本都可能忘了 `close`。
// 所以两者都用 `kObject` 的 destroy 回调——引用计数归零时自动释放，显式
// close 只是「提前释放」，两条路都安全。
#include "methods.h"

#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "support.h"

#include <string>

namespace aipy {
namespace archive7z {
namespace {

// ── 通用：取句柄 ──
//
// VM 只会在 kObject 上转发方法，但脚本可能把另一个对象的句柄传进构造类
// 函数（比如把解压会话当压缩会话用）。所以这里仍要判空。

void* archiveOf(const Value& self) { return handleOf(self); }

// 会话与包的释放回调。放在前面：`extract` / `close` 都要引用它们。
void destroyArchive(void* handle) {
  if (handle != nullptr) aizip_close(handle);
}

void destroyExtract(void* handle) {
  if (handle != nullptr) aizip_extract_end(handle);
}

void destroyCompress(void* handle) {
  if (handle != nullptr) aizip_compress_end(handle);
}

// ── 包：条目字段 ──

Value entryCountMethod(const Value& self, const Value*, int) {
  void* archive = archiveOf(self);
  if (archive == nullptr) return Value(0);
  return Value(static_cast<long long>(aizip_entry_count(archive)));
}

// `pack.entry(i)` 返回一个字典：一次调用把界面要的字段全取回来。
//
// ── 为什么不给每个字段一个方法 ──
//
// 界面每次刷新要读 9 个字段 × 几百个条目。九个方法意味着 900 次跨语言
// 调用，而每次都要重新查一遍条目——7-Zip 的 GetProperty 不是免费的。
// 一个字典把这一轮的读取合并成一次循环。
Value entryMethod(const Value& self, const Value* args, int count) {
  void* archive = archiveOf(self);
  if (archive == nullptr) return Value();
  if (count < 1) {
    aipy::diagnose("entry(index): 缺少下标");
    return Value();
  }
  const long long index = args[0].toInt();
  const int total = aizip_entry_count(archive);
  if (index < 0 || index >= total) {
    aipy::diagnose("entry(index): 下标越界");
    return Value();
  }

  const wchar_t* path = nullptr;
  const wchar_t* method = nullptr;
  unsigned long long size = 0;
  unsigned long long packed = 0;
  long long mtime = 0;
  unsigned int crc = 0;

  aizip_entry_path(archive, static_cast<int>(index), &path);
  aizip_entry_size(archive, static_cast<int>(index), &size);
  aizip_entry_pack_size(archive, static_cast<int>(index), &packed);
  aizip_entry_mtime(archive, static_cast<int>(index), &mtime);
  const bool hasCrc = aizip_entry_has_crc(archive, static_cast<int>(index)) != 0;
  if (hasCrc) aizip_entry_crc(archive, static_cast<int>(index), &crc);
  aizip_entry_method(archive, static_cast<int>(index), &method);

  // 包内路径统一成 `/`：7-Zip 在 Windows 上给的是 `src\docs\a.txt`，而界面
  // 按 `/` 切层级、拼面包屑。在入口处统一一次，比让每个使用方各写一遍
  // `replace` 可靠——漏一处的症状是「某个目录点不进去」。
  std::string entryPath = narrow(path);
  std::string normalized;
  normalized.reserve(entryPath.size());
  for (char ch : entryPath) normalized.push_back(ch == '\\' ? '/' : ch);

  Value::List keys;
  Value::List values;
  auto put = [&keys, &values](const char* name, Value value) {
    keys.push_back(Value(std::string(name)));
    values.push_back(std::move(value));
  };
  put("path", Value(normalized));
  put("is_dir", Value(aizip_entry_is_dir(archive, static_cast<int>(index)) != 0));
  put("size", Value(static_cast<long long>(size)));
  put("pack_size", Value(static_cast<long long>(packed)));
  put("encrypted",
      Value(aizip_entry_encrypted(archive, static_cast<int>(index)) != 0));
  put("mtime", Value(mtime));
  put("crc", Value(static_cast<long long>(crc)));
  put("has_crc", Value(hasCrc));
  put("method", Value(narrow(method)));
  return Value::dict(keys, values);
}

// `pack.entries()` —— 一次读出全部条目。界面每次刷新调一次。
Value entriesMethod(const Value& self, const Value*, int) {
  void* archive = archiveOf(self);
  if (archive == nullptr) return Value::list(Value::List());
  const int total = aizip_entry_count(archive);
  Value::List out;
  out.reserve(static_cast<std::size_t>(total > 0 ? total : 0));
  const Value indexValue(0LL);
  for (int i = 0; i < total; ++i) {
    Value arg(static_cast<long long>(i));
    out.push_back(entryMethod(self, &arg, 1));
  }
  (void)indexValue;
  return Value::list(std::move(out));
}

// ── 包：只读属性 ──

Value formatNameGet(const Value& self) {
  void* archive = archiveOf(self);
  if (archive == nullptr) return Value(std::string());
  const wchar_t* name = nullptr;
  if (aizip_format_name(archive, &name) != 1) return Value(std::string());
  return Value(narrow(name));
}

Value singleTopDirGet(const Value& self) {
  void* archive = archiveOf(self);
  if (archive == nullptr) return Value(std::string());
  const wchar_t* dir = nullptr;
  if (aizip_single_top_dir(archive, &dir) != 1) return Value(std::string());
  return Value(narrow(dir));
}

// ── 包：解压 ──

// `pack.extract(target_dir, indices=None, password="")` —— 建一个解压会话。
//
// ── 为什么 indices 传 None / 空列表都表示「全部」──
//
// 内核的约定是 `indices == null && count == 0` 即全部。让脚本能写 None
// 比逼它传一个空列表自然——而「全部解压」是最常见的用法。
Value extractMethod(const Value& self, const Value* args, int count) {
  void* archive = archiveOf(self);
  if (archive == nullptr) {
    aipy::diagnose("extract: 句柄已失效");
    return Value();
  }
  if (count < 1) {
    aipy::diagnose("extract: 需要 (target_dir, indices, password)");
    return Value();
  }
  const std::wstring target = widen(args[0].toString());
  if (target.empty()) {
    aipy::diagnose("extract: 目标目录为空");
    return Value();
  }

  std::vector<int> indices;
  if (count >= 2 && args[1].isList()) {
    for (const Value& item : args[1].asList()) {
      indices.push_back(static_cast<int>(item.toInt()));
    }
  }
  const std::string password = count >= 3 ? args[2].toString() : std::string();
  const std::wstring widePassword = widen(password);

  void* session = nullptr;
  const int ok = aizip_extract_begin(
      archive, target.c_str(), indices.empty() ? nullptr : indices.data(),
      static_cast<int>(indices.size()), widePassword.c_str(), &session);
  if (ok != 1 || session == nullptr) {
    aipy::diagnose("extract: " + lastError());
    return Value();
  }
  return wrapHandle(session, extractMethods(), destroyExtract);
}

// ── 包：close ──

Value closeMethod(const Value& self, const Value*, int) {
  void* archive = archiveOf(self);
  if (archive != nullptr) {
    aizip_close(archive);
    // 置空：destroy 再被调时不能二次 close（那会 close 一个已释放的指针）。
    // kObject 的 host 是库私有的，改它在这里是合法的。
    ObjectData* data = self.asObject();
    if (data != nullptr) data->host = nullptr;
  }
  return Value();
}

// ── 解压会话 ──

void* sessionOf(const Value& self) { return handleOf(self); }

// `session.step()` —— 推进一次。
//
// 返回字典：{"done": 累计字节, "total": 总字节, "current": 当前成员名,
//           "status": "running" / "done" / "canceled" / "error"}。
//
// ── 为什么把状态与进度放在同一个返回值里 ──
//
// 脚本每轮要同时判断「结束了没」与「画多少」。分成两个方法就要调两次
// step，而 step 是真的在做事的——调两次等于做两遍。
Value extractStepMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session == nullptr) return Value(std::string("error"));

  Value done;
  Value total;
  Value current;
  const StepStatus status = stepOnce(&aizip_extract_step, session, &done,
                                     &total, &current);
  const char* name = "running";
  if (status == StepStatus::kDone) name = "done";
  else if (status == StepStatus::kCanceled) name = "canceled";
  else if (status == StepStatus::kError) name = "error";

  Value::List keys;
  Value::List values;
  keys.push_back(Value(std::string("status")));
  values.push_back(Value(std::string(name)));
  keys.push_back(Value(std::string("done")));
  values.push_back(done);
  keys.push_back(Value(std::string("total")));
  values.push_back(total);
  keys.push_back(Value(std::string("current")));
  values.push_back(current);
  return Value::dict(keys, values);
}

Value extractCancelMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session != nullptr) aizip_extract_cancel(session);
  return Value();
}

Value extractSetOverwriteMethod(const Value& self, const Value* args, int count) {
  void* session = sessionOf(self);
  if (session != nullptr && count >= 1) {
    aizip_extract_set_overwrite(session, static_cast<int>(args[0].toInt()));
  }
  return Value();
}

Value extractSkippedGet(const Value& self) {
  void* session = sessionOf(self);
  if (session == nullptr) return Value(0);
  return Value(static_cast<long long>(aizip_extract_skipped(session)));
}

Value extractWrongPasswordGet(const Value& self) {
  void* session = sessionOf(self);
  if (session == nullptr) return Value(false);
  return Value(aizip_extract_wrong_password(session) != 0);
}

Value extractEndMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session != nullptr) {
    aizip_extract_end(session);
    ObjectData* data = self.asObject();
    if (data != nullptr) data->host = nullptr;
  }
  return Value();
}

// ── 压缩会话 ──

Value compressStepMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session == nullptr) return Value(std::string("error"));

  Value done;
  Value total;
  Value current;
  const StepStatus status = stepOnce(&aizip_compress_step, session, &done,
                                     &total, &current);
  const char* name = "running";
  if (status == StepStatus::kDone) name = "done";
  else if (status == StepStatus::kCanceled) name = "canceled";
  else if (status == StepStatus::kError) name = "error";

  Value::List keys;
  Value::List values;
  keys.push_back(Value(std::string("status")));
  values.push_back(Value(std::string(name)));
  keys.push_back(Value(std::string("done")));
  values.push_back(done);
  keys.push_back(Value(std::string("total")));
  values.push_back(total);
  keys.push_back(Value(std::string("current")));
  values.push_back(current);
  return Value::dict(keys, values);
}

Value compressCancelMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session != nullptr) aizip_compress_cancel(session);
  return Value();
}

Value compressSetLevelMethod(const Value& self, const Value* args, int count) {
  void* session = sessionOf(self);
  if (session != nullptr && count >= 1) {
    aizip_compress_set_level(session, static_cast<int>(args[0].toInt()));
  }
  return Value();
}

Value compressSetSolidMethod(const Value& self, const Value* args, int count) {
  void* session = sessionOf(self);
  if (session != nullptr && count >= 1) {
    aizip_compress_set_solid(session, args[0].toBool() ? 1 : 0);
  }
  return Value();
}

Value compressSetFormatMethod(const Value& self, const Value* args, int count) {
  void* session = sessionOf(self);
  if (session == nullptr || count < 1) return Value();
  const std::wstring name = widen(args[0].toString());
  aizip_compress_set_format(session, name.c_str());
  return Value();
}

Value compressSetVolumeMethod(const Value& self, const Value* args, int count) {
  void* session = sessionOf(self);
  if (session != nullptr && count >= 1) {
    aizip_compress_set_volume(
        session, static_cast<unsigned long long>(args[0].toInt()));
  }
  return Value();
}

Value compressEndMethod(const Value& self, const Value*, int) {
  void* session = sessionOf(self);
  if (session != nullptr) {
    aizip_compress_end(session);
    ObjectData* data = self.asObject();
    if (data != nullptr) data->host = nullptr;
  }
  return Value();
}

// ── 三张表 ──

const MethodEntry kArchiveMethods[] = {
    {"count", &entryCountMethod},
    {"entry", &entryMethod},
    {"entries", &entriesMethod},
    {"extract", &extractMethod},
    {"close", &closeMethod},
    {nullptr, nullptr},
};

const PropertyEntry kArchiveProps[] = {
    {"format_name", &formatNameGet, nullptr},
    {"single_top_dir", &singleTopDirGet, nullptr},
    {nullptr, nullptr, nullptr},
};

const MethodEntry kExtractMethods[] = {
    {"step", &extractStepMethod},
    {"cancel", &extractCancelMethod},
    {"set_overwrite", &extractSetOverwriteMethod},
    {"end", &extractEndMethod},
    {nullptr, nullptr},
};

const PropertyEntry kExtractProps[] = {
    {"skipped", &extractSkippedGet, nullptr},
    {"wrong_password", &extractWrongPasswordGet, nullptr},
    {nullptr, nullptr, nullptr},
};

const MethodEntry kCompressMethods[] = {
    {"step", &compressStepMethod},
    {"cancel", &compressCancelMethod},
    {"set_level", &compressSetLevelMethod},
    {"set_solid", &compressSetSolidMethod},
    {"set_format", &compressSetFormatMethod},
    {"set_volume", &compressSetVolumeMethod},
    {"end", &compressEndMethod},
    {nullptr, nullptr},
};

const MethodTable kArchiveTable = {kArchiveMethods, kArchiveProps};
const MethodTable kExtractTable = {kExtractMethods, kExtractProps};
const MethodTable kCompressTable = {kCompressMethods};

}  // namespace

const MethodTable* archiveMethods() { return &kArchiveTable; }
const MethodTable* extractMethods() { return &kExtractTable; }
const MethodTable* compressMethods() { return &kCompressTable; }

}  // namespace archive7z
}  // namespace aipy
