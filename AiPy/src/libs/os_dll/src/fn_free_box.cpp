// `os.dll.free_box(id)` —— 释放一块出参存储。
//
// 重复释放、释放不存在的编号都是无害的空操作：脚本在错误分支里常常会
// 「反正先释放一次」，而让那一步炸掉只会把原来的错误盖住。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value freeBoxImpl(const aipy::Value* args, int count) {
  if (count >= 1) {
    aipy::os_dll::FreeBox(static_cast<int>(args[0].toInt()));
  }
  return aipy::Value();
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", free_box, freeBoxImpl);
