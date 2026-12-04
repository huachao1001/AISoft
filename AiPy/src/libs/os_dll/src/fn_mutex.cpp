// `os.dll.mutex(name)` —— 尝试取得一个命名互斥体。
//
// 返回 1 表示「我是第一个」（拿到保护），0 表示「已经有一个进程持有」，
// -1 表示出错（原因见 os.dll.error()）。
//
// ── 为什么成功/已被持有是 1/0 而不是一个句柄 ──
//
// 脚本拿不到内存地址，也不该能关掉这把锁——关早了单实例保护会在用户看不见
// 的地方失效。所以句柄留在库内，脚本只看到「拿到没拿到」这个结论。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value mutexImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("mutex: missing name");
    return aipy::Value(static_cast<long long>(-1));
  }
  return aipy::Value(
      static_cast<long long>(aipy::os_dll::AcquireMutex(args[0].toString())));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", mutex, mutexImpl);
