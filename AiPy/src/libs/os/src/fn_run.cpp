// `os.run(exe, args, work_dir)` —— 等命令跑完，返回退出码。
//
// ── 为什么不给 `os.system` / `subprocess` ──
//
// 安装器要执行清单里的系统集成命令（注册右键菜单、写文件关联），必须知道
// **这条命令成功了没有**。`os.system` 的返回值在 Windows 上是被包装过的
// （低字节是退出码、高位带别的信息），拿它判断「成功」会在某些退出码上
// 得到错误结论。这里直接给 `CreateProcessW` + `GetExitCodeProcess` 的
// 原始退出码。
//
// ── 裸文件名必须自己解析 ──
//
// `CreateProcessW` 的 `lpApplicationName` **不查 PATH**：传 `reg.exe` 会
// 直接失败并报「找不到文件」，而 `reg.exe` 明明在 System32 里。调用方写
// 清单时写的是裸名（换台机器盘符可能不同，没法写死路径），所以这里先
// `SearchPathW` 解析成完整路径。
//
// 失败（启动不了）返回负数：-1 表示没找到可执行文件，-2 表示启动被拒。
// 这两个值不会与真实退出码冲突——进程退出码是 `DWORD`，但脚本关心的
// 只有「0 和非 0」，而负数让「根本没跑起来」与「跑了但失败」可区分。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

#if defined(_WIN32)

// `CreateProcessW` 的 lpApplicationName 不查 PATH，裸名字在这里补成完整路径。
std::wstring resolveExecutable(const std::wstring& exe) {
  if (exe.find_first_of(L"\\/") != std::wstring::npos) return exe;
  wchar_t resolved[MAX_PATH] = {};
  const DWORD length =
      ::SearchPathW(nullptr, exe.c_str(), L".exe", MAX_PATH, resolved, nullptr);
  if (length == 0 || length >= MAX_PATH) return std::wstring();
  return std::wstring(resolved, length);
}

#endif

aipy::Value runImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(-1LL);
  const std::string exePath = args[0].toString();
  if (exePath.empty()) return aipy::Value(-1LL);
  const std::string arguments = count >= 2 ? args[1].toString() : std::string();
  const std::string workDir = count >= 3 ? args[2].toString() : std::string();

#if defined(_WIN32)
  const std::wstring app = resolveExecutable(aipy::fsutil::toNativePath(exePath));
  if (app.empty()) {
    aipy::diagnose(aipy::fsutil::describeError(exePath, "找不到可执行文件"));
    return aipy::Value(-1LL);
  }

  // 命令行必须以程序路径开头（CreateProcessW 的约定），参数接在后面。
  std::wstring command = L"\"" + app + L"\"";
  if (!arguments.empty()) {
    command += L' ';
    command += aipy::fsutil::toNativePath(arguments);
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const std::wstring wideDir = aipy::fsutil::toNativePath(workDir);
  // `command.data()` 要可写：CreateProcessW 允许原地改这块缓冲区。
  if (::CreateProcessW(app.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                       nullptr, wideDir.empty() ? nullptr : wideDir.c_str(), &si,
                       &pi) == 0) {
    aipy::diagnose(aipy::fsutil::describeError(exePath, "无法启动"));
    return aipy::Value(-2LL);
  }
  ::WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  ::GetExitCodeProcess(pi.hProcess, &code);
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return aipy::Value(static_cast<long long>(static_cast<int>(code)));
#else
  (void)arguments;
  (void)workDir;
  return aipy::Value(-1LL);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, run, runImpl);
