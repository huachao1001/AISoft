// `os.launch(exe, args, work_dir)` —— 启动一个进程就走，不等它结束。
//
// 与 `os.run` 的分工：`run` 回答「这条命令成功了没有」，`launch` 回答
// 「有没有把它拉起来」。前者用于清单命令（系统集成必须成功才算装好），
// 后者用于「装完之后打开主程序」和「退出后收尾脚本」。
//
// ── 为什么用 `CREATE_NO_WINDOW` 而不是 `DETACHED_PROCESS` ──
//
// 收尾脚本是 `cmd.exe /c cleanup.cmd`。`DETACHED_PROCESS` 让子进程**完全
// 没有控制台**，而 `cmd.exe /c` 在这个条件下一条命令都不执行就退出——收尾
// 永远不跑，症状是「卸载完成后 uninstall.exe 还在目录里」。
//
// `CREATE_NO_WINDOW` 给它一个不可见的控制台，命令正常执行。
//
// `CREATE_NEW_PROCESS_GROUP` 让它不受本进程收到的 Ctrl+C 影响：卸载器被
// 强行中断时，收尾脚本仍应跑完。
//
// 成功返回 True（已拉起），失败 False。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

#if defined(_WIN32)

std::wstring resolveExecutable(const std::wstring& exe) {
  if (exe.find_first_of(L"\\/") != std::wstring::npos) return exe;
  wchar_t resolved[MAX_PATH] = {};
  const DWORD length =
      ::SearchPathW(nullptr, exe.c_str(), L".exe", MAX_PATH, resolved, nullptr);
  if (length == 0 || length >= MAX_PATH) return std::wstring();
  return std::wstring(resolved, length);
}

#endif

aipy::Value launchImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
  const std::string exePath = args[0].toString();
  if (exePath.empty()) return aipy::Value(false);
  const std::string arguments = count >= 2 ? args[1].toString() : std::string();
  const std::string workDir = count >= 3 ? args[2].toString() : std::string();

#if defined(_WIN32)
  const std::wstring app = resolveExecutable(aipy::fsutil::toNativePath(exePath));
  if (app.empty()) {
    aipy::diagnose(aipy::fsutil::describeError(exePath, "找不到可执行文件"));
    return aipy::Value(false);
  }

  std::wstring command = L"\"" + app + L"\"";
  if (!arguments.empty()) {
    command += L' ';
    command += aipy::fsutil::toNativePath(arguments);
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const std::wstring wideDir = aipy::fsutil::toNativePath(workDir);
  // 不继承句柄：子进程要能活过本进程退出。
  const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
  if (::CreateProcessW(app.c_str(), command.data(), nullptr, nullptr, FALSE, flags,
                       nullptr, wideDir.empty() ? nullptr : wideDir.c_str(), &si,
                       &pi) == 0) {
    aipy::diagnose(aipy::fsutil::describeError(exePath, "无法启动"));
    return aipy::Value(false);
  }
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return aipy::Value(true);
#else
  (void)arguments;
  (void)workDir;
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, launch, launchImpl);
