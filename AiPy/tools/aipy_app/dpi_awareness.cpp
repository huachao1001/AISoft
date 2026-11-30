// DPI 感知的实现。为什么用运行时探测而不是 manifest / 编译开关：
//
// 1. manifest 要随每个产物嵌进资源区，而这里连资源编译器都没有（只有
//    link.exe）。`pcc` 能在链接后追加字节，但往 PE 里塞 RT_MANIFEST 需要
//    重写资源目录，那是另一个量级的代码。
// 2. `windows.h` 里的 `DPI_AWARENESS_CONTEXT` 与相关函数要求 Win10 SDK。
//    用 `GetProcAddress` 探测，同一份二进制才能在 Win7/8 上照样启动。
//
// 感知等级本身只有一次机会：**第一个窗口创建之后**再调这里不会再改变任何
// 东西，系统已经按旧等级记住这个进程了。
#include "dpi_awareness.h"

#if defined(_WIN32)

#include <windows.h>

namespace aipy {
namespace app {

namespace {

using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
using SetProcessDpiAwarenessFn = HRESULT(WINAPI*)(int);

}  // namespace

bool enableDpiAwareness() {
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (user32 == nullptr) return false;

  // ── 顺序：新 API 优先，旧的兜底 ──
  //
  // V2 与 V1 的差别不是「更高一档」而是一整组行为：V2 允许子窗口跨显示器
  // 各自缩放、`WM_DPICHANGED` 的时机更准、非客户区会跟着系统一起缩放。
  // 我们全自绘，V2 才不会出现「边框与内容两种缩放」。
  const auto setContext = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
      GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
  if (setContext != nullptr) {
    // -4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    if (setContext(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) {
      return true;
    }
    // -3 = PER_MONITOR_AWARE（Win8.1+）
    if (setContext(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-3)))) {
      return true;
    }
  }

  // Win8.1 的 `shcore!SetProcessDpiAwareness`：0 = unaware，1 = system，
  // 2 = per-monitor。取 2。
  HMODULE shcore = LoadLibraryW(L"shcore.dll");
  if (shcore != nullptr) {
    const auto setAwareness = reinterpret_cast<SetProcessDpiAwarenessFn>(
        GetProcAddress(shcore, "SetProcessDpiAwareness"));
    if (setAwareness != nullptr && SUCCEEDED(setAwareness(2))) {
      return true;
    }
  }

  // Win7 只有这个：系统级感知（不能随显示器变化，但至少不位图拉伸）。
  return SetProcessDPIAware() != FALSE;
}

}  // namespace app
}  // namespace aipy

#else

namespace aipy {
namespace app {

bool enableDpiAwareness() { return false; }

}  // namespace app
}  // namespace aipy

#endif
