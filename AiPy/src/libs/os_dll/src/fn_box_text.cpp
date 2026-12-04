// `os.dll.box_text(id)` —— 把 box 里那 8 字节当作宽字符串指针读回文本。
//
// ── 为什么需要它 ──
//
// 扁平 C ABI 里「返回一个字符串」的标准形状是 `int f(..., const wchar_t** out)`
// ——返回值说明成败，字符串从出参出来。用 `os.dll.call(..., 'w', ...)` 去调
// 这种函数是**错的**：那会把 int 返回值（0 或 1）当成 `wchar_t*` 解引用，
// 进程当场崩在地址 1 上（0xC0000005）。
//
// 所以字符串出参必须分两步：`'i'` 拿到状态，再用本函数读回文本。
//
// ── 生命周期 ──
//
// 指针指向的内存由**被调库**持有（AiZipKernel 的条目路径来自 7-Zip 的
// UString）。这里读到之后立刻复制成 AiPy 字符串，不假设它活多久——与
// `os.dll.call` 的 'w' 返回同一约定。
//
// 指针为空时返回空串：出参没被写入（或库把「没有名字」写成 nullptr）在
// 调用方那里就是「没有文本」，不需要第二套判据。
#include "aipy/fsutil.h"
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value boxTextImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("box_text: missing id");
    return aipy::Value("");
  }
  const int id = static_cast<int>(args[0].toInt());
  const long long raw = aipy::os_dll::BoxInt(id);
  if (raw == 0) return aipy::Value("");
  return aipy::Value(aipy::fsutil::toNativeUtf8(
      reinterpret_cast<const wchar_t*>(static_cast<std::intptr_t>(raw))));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", box_text, boxTextImpl);
