// `os.dll.error()` —— 最近一次失败的可读原因。
//
// 与 load / symbol / call 三个失败点共用同一份库级状态：那条状态比返回值
// 活得久，所以「先看返回值、再问一句原因」是最省心的用法。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value errorImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::os_dll::LastError());
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", error, errorImpl);
