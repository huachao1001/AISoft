// `os.dll.symbol(handle, name)` —— 取一个函数的地址，返回可交给 call 的标识。
//
// 取不到返回 0（原因见 `os.dll.error()`）。地址作为不透明整数交给脚本，
// 它只能原样传回 `os.dll.call`。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

#include <cstdint>

namespace {

aipy::Value symbolImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::os_dll::SetLastError("symbol: expected (handle, name)");
    return aipy::Value(0LL);
  }
  auto* handle = reinterpret_cast<void*>(static_cast<std::intptr_t>(args[0].toInt()));
  const std::string name = args[1].toString();
  void* address = aipy::os_dll::FindSymbol(handle, name);
  return aipy::Value(static_cast<long long>(reinterpret_cast<std::intptr_t>(address)));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", symbol, symbolImpl);
