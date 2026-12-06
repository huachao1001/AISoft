// `archive7z.open(path, password="")` —— 打开一个压缩包，返回句柄对象。
//
// ── 为什么返回对象而不是整数句柄 ──
//
// 句柄是 `void*`。当整数交给脚本有两个问题：脚本会对它做算术（`h + 1`
// 不报错，随后崩在别处），而且没人负责释放。包成对象之后，`close()` 是
// 显式动作，对象被回收时又有一层兜底——两条路都不泄漏文件句柄。Windows
// 的共享模式下一份没关的句柄会让「删掉这个包」「再打开一次」都失败，
// 而那两条都发生在用户已经离开这个页面之后。
//
// ── 为什么失败返回 None ──
//
// 与 fs / os 的返回值约定一致（本项目的库层不抛异常）。原因走诊断输出。
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "methods.h"
#include "support.h"

namespace {

// 句柄对象被回收时的兜底。
void destroyArchive(void* handle) {
  if (handle != nullptr) aizip_close(handle);
}

aipy::Value openImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("archive7z.open: 需要 (path, password)");
    return aipy::Value();
  }
  const std::string path = args[0].toString();
  if (path.empty()) {
    aipy::diagnose("archive7z.open: 路径为空");
    return aipy::Value();
  }
  // password 允许省略：本语言没有默认参数，所以省略时按空串处理。
  const std::string password =
      count >= 2 ? args[1].toString() : std::string();

  const std::wstring widePath = aipy::archive7z::widen(path);
  const std::wstring widePassword = aipy::archive7z::widen(password);
  if (widePath.empty()) {
    aipy::diagnose("archive7z.open: 路径无法转成宽字符（含非法 UTF-8？）");
    return aipy::Value();
  }

  void* archive = nullptr;
  const int ok = aizip_open(widePath.c_str(), widePassword.c_str(), &archive);
  if (ok != 1 || archive == nullptr) {
    aipy::diagnose("archive7z.open: " + aipy::archive7z::lastError());
    return aipy::Value();
  }
  return aipy::archive7z::wrapHandle(archive, aipy::archive7z::archiveMethods(),
                                     destroyArchive);
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, open, openImpl);
