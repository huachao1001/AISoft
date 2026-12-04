// `os.dll.new_box()` —— 分配一块 8 字节存储，供被调库写入出参。
//
// 返回编号（从 1 起）；0 表示分配失败。编号而不是指针：脚本不可能
// 对它做地址运算，越界写法当场变成「查不到这个 box」。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value newBoxImpl(const aipy::Value*, int) {
  return aipy::Value(static_cast<long long>(aipy::os_dll::NewBox()));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", new_box, newBoxImpl);
