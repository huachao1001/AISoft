// `os.relaunch_elevated(extra_args)` —— 以管理员身份重启自己，带上原参数。
//
// 成功返回 True，调用方应当**立刻退出**（新进程已经接手）；失败返回 False。
//
// ── 原命令行原样带过去 ──
//
// 「只重启自己」不够：用户可能已经带了 `--dir=D:\x`，重启后要接着装。所以
// 用 `CommandLineToArgvW` 取回本次的全部参数，逐个拼回去。只给含空格的参数
// 加引号——无脑全加会把 `--dir="C:\x"` 变成 `--dir=""C:\x""`。
//
// ── 为什么 `extra_args` 单独一个参数 ──
//
// 提权重来那一次要标记「这是提权后的第二次」，比如 `--elevated-retry`。
// 那个标记不该由本函数猜，也不该写进原始命令行（用户没写过它）。
//
// ── 用 `ShellExecuteExW` 的 `runas` ──
//
// `CreateProcessW` 不会触发 UAC 提权——它只会继承当前令牌，非提权进程拉
// 起来的还是非提权进程。`runas` 是唯一能让系统弹 UAC 的入口。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"
#include "aipy/vm.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>

#include <shellapi.h>
#endif

namespace {

#if defined(_WIN32)

// 本进程的 exe 完整路径。`vm::commandLine()` 的第一项由宿主记录，可能是
// 相对路径，所以再绝对化一次。
std::wstring selfExecutable() {
  const std::vector<std::string>& args = aipy::vm::commandLine();
  if (args.empty()) return std::wstring();
  return aipy::fsutil::toNativePath(aipy::fsutil::absolutePath(args.front()));
}

#endif

aipy::Value relaunchElevatedImpl(const aipy::Value* args, int count) {
  const std::string extraArgs = count >= 1 ? args[0].toString() : std::string();

#if defined(_WIN32)
  const std::wstring exe = selfExecutable();
  if (exe.empty()) return aipy::Value(false);

  // 原命令行：跳过 argv[0]，逐个拼回去，只在需要时加引号。
  std::wstring arguments;
  int argumentCount = 0;
  if (LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argumentCount)) {
    for (int i = 1; i < argumentCount; ++i) {
      const std::wstring arg = argv[i];
      if (!arguments.empty()) arguments += L' ';
      // 已经自带引号的不再包一层（`--dir="C:\x"` 是常见写法）。
      if (arg.find(L' ') != std::wstring::npos &&
          arg.find(L'"') == std::wstring::npos) {
        arguments += L'"' + arg + L'"';
      } else {
        arguments += arg;
      }
    }
    ::LocalFree(argv);
  }
  if (!extraArgs.empty()) {
    if (!arguments.empty()) arguments += L' ';
    arguments += aipy::fsutil::toNativePath(extraArgs);
  }

  SHELLEXECUTEINFOW info{};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  info.lpVerb = L"runas";
  info.lpFile = exe.c_str();
  info.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
  info.nShow = SW_SHOWNORMAL;
  if (::ShellExecuteExW(&info) == 0) {
    // 用户点了 UAC 的「否」也走这里：`GetLastError` 是
    // `ERROR_CANCELLED`(1223)。区分它没有意义——两种情况下都不该继续装，
    // 而调用方对两者的处理是同一句「需要管理员权限」。
    aipy::diagnose("os.relaunch_elevated: 提权被拒绝或失败");
    return aipy::Value(false);
  }
  if (info.hProcess != nullptr) ::CloseHandle(info.hProcess);
  return aipy::Value(true);
#else
  (void)extraArgs;
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, relaunch_elevated, relaunchElevatedImpl);
