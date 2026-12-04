// `os.filedialog.open_with(path)` —— 用系统默认程序打开一个文件。
//
// 返回 True / False（与 `reveal` 同一套约定）：它是一个动作，只有
// 「打开了」与「没打开」两种答案。
//
// ── 为什么需要它，而 `reveal` 不够 ──
//
// `reveal` 是「让用户看见文件在哪」（打开父目录并选中），适合「刚导出了一个
// 包，你去拿」这种场景。而「双击包里的文件看看内容」要的是另一种事：把文件
// 本身交给它的关联程序。两者差一个 API，也差一个用户意图。
//
// ── 为什么用 ShellExecuteW 而不是 CreateProcess ──
//
// 关联程序是什么由系统决定（.txt 可能是记事本、VS Code、Notepad++），而
// 那份映射只有 shell 知道。`ShellExecuteW(..., "open", ...)` 就是「按默认
// 打开方式启动它」，也是双击文件时资源管理器做的事。
#include "filedialog.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace {

aipy::Value openWithImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
#if defined(_WIN32)
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value(false);

  const std::wstring wide = aipy::filedialog::toWide(path);
  if (wide.empty()) return aipy::Value(false);

  // 返回值 > 32 才算成功。SE_ERR_* 是旧 16 位时代的错误码，这里只需要
  // 「成没成」，所以按官方那条分界线判。
  const HINSTANCE result =
      ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return aipy::Value(reinterpret_cast<INT_PTR>(result) > 32);
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", open_with, openWithImpl);
