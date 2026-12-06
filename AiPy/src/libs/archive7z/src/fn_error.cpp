// `archive7z.error()` —— 上一次失败的可读原因（没有失败时是空串）。
//
// ── 为什么错误要单独一个函数而不是从 open 返回 ──
//
// 脚本要的是「打开失败了，为什么」。返回 `(None, "原因")` 这种元组会让
// 成功路径也要解一层；而失败在界面里只是**一句状态栏文字**，写成两处
// 取值更直接：
//
//     pack = archive7z.open(path)
//     if pack == None:
//         status.text = archive7z.error()
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "support.h"

namespace {

aipy::Value errorImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::archive7z::lastError());
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, error, errorImpl);
