// `os.dll.load(name)` —— 加载一个共享库，返回可用句柄。
//
// 失败返回 0，可读原因从 `os.dll.error()` 取。不在同一处返回
// (句柄, 错误) 两个值：本语言没有元组式的多返回值习惯，而「句柄为 0 时
// 再问一句原因」是调用方唯一需要知道的协议。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

#include <cstdint>

namespace {

aipy::Value loadImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("load: missing library name");
    return aipy::Value(0LL);
  }
  const std::string name = args[0].toString();
  void* handle = aipy::os_dll::LoadLibraryFile(name);
  if (handle == nullptr) return aipy::Value(0LL);
  // 句柄是进程内地址，交给脚本只作为不透明标识：它不会被解引用。
  return aipy::Value(static_cast<long long>(reinterpret_cast<std::intptr_t>(handle)));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", load, loadImpl);
