// `os.dll.close(handle)` —— 卸载一个共享库。
//
// 返回 True / False。失败不做特殊处理：卸载失败通常意味着还有对象活在
// 那个库里，而脚本层对此无能为力——把它当成「进程退出时一起回收」即可。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

#include <cstdint>

namespace {

aipy::Value closeImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("close: missing handle");
    return aipy::Value(false);
  }
  auto* handle = reinterpret_cast<void*>(static_cast<std::intptr_t>(args[0].toInt()));
  return aipy::Value(aipy::os_dll::CloseLibrary(handle));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", close, closeImpl);
