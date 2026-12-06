// `os.cleanup_script(install_dir, victim, dirs)` —— 退出后删掉自己、再收回空目录。
//
// 用法是**先调它、再退出**：它写一个 `.cmd` 并用 `os.launch` 拉起，那个脚本
// 先等本进程退出，再删 `victim`（通常是 `uninstall.exe` 自己），最后按
// `dirs` 由内到外收空目录。
//
// 返回 True 表示已拉起收尾进程。本库不抛异常。
//
// ── 为什么删不掉自己 ──
//
// 正在运行的 exe 被映像占用，`DeleteFileW` 必然失败。收尾只能交给另一个
// 进程，而它必须活过本进程退出——所以 `os.launch` 用的是
// `CREATE_NEW_PROCESS_GROUP`、不继承句柄。
//
// ── 为什么先 ping 再删 ──
//
// `ping 127.0.0.1 -n 4` 是等约三秒（Windows 没有 `sleep` 命令）。不等的话
// 脚本跑起来时本进程还没退，删除照样失败。重试十次覆盖「杀毒软件短暂锁」
// 这类延迟。
//
// ── `dirs` 只删空的 ──
//
// 用 `rd`（不带 `/s`）而不是 `rd /s`：目录里用户自己放的东西必须留着。
// 这条语义与 `os.rmdir` 一致，只是换成一个在本进程退出后仍能执行的载体。
//
// ── 脚本按 UTF-8 写、开头 chcp 65001 ──
//
// `%USERPROFILE%` 可能带中文用户名，而 cmd 按控制台代码页解析 `.cmd`。
// 不切码页的话，中文路径在删除那一行会变成乱码、`rd` 删错东西或报错。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <cstdio>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

#if defined(_WIN32)

// 拼路径：目录带不带尾部分隔符都要对。
std::string joinPath(const std::string& dir, const std::string& child) {
  if (dir.empty()) return child;
  const char last = dir.back();
  // 子段里的 `/` 要换成 `\`：`rd "dir/sub"` 会把那个斜杠当成开关的开始。
  std::string tail = child;
  for (char& ch : tail) {
    if (ch == '/') ch = '\\';
  }
  if (last == '\\' || last == '/') return dir + tail;
  return dir + "\\" + tail;
}

#endif

aipy::Value cleanupScriptImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("os.cleanup_script: 需要 (install_dir, victim, dirs)");
    return aipy::Value(false);
  }
  const std::string installDir = args[0].toString();
  const std::string victim = args[1].toString();
  // `dirs` 是「由内到外」的子目录列表（相对 install_dir）。按调用方给的顺序
  // 收，不在这里排序：它知道哪些是自己建的、哪个最深。
  std::vector<std::string> dirs;
  if (count >= 3 && args[2].isList()) {
    const aipy::Value::List& items = args[2].asList();
    for (const aipy::Value& item : items) dirs.push_back(item.toString());
  }

#if defined(_WIN32)
  if (installDir.empty() || victim.empty()) return aipy::Value(false);

  wchar_t tempPath[MAX_PATH] = {};
  if (::GetTempPathW(MAX_PATH, tempPath) == 0) return aipy::Value(false);
  const std::string tempDir = aipy::fsutil::toNativeUtf8(std::wstring(tempPath));
  if (tempDir.empty()) return aipy::Value(false);

  const std::string scriptPath =
      joinPath(tempDir, "aisetup_cleanup_" +
                            std::to_string(::GetCurrentProcessId()) + ".cmd");

  const aipy::fsutil::NativePath wideVictim =
      aipy::fsutil::toNativePath(victim);
  const aipy::fsutil::NativePath wideInstall =
      aipy::fsutil::toNativePath(installDir);
  if (wideVictim.empty() || wideInstall.empty()) return aipy::Value(false);

  std::wstring body;
  body += L"@echo off\r\n";
  // 等约三秒：本进程必须真的退出，映像句柄才会释放。
  body += L"ping 127.0.0.1 -n 4 >nul\r\n";
  body += L"set /a tries=0\r\n";
  body += L":retry\r\n";
  body += L"if not exist \"" + wideVictim + L"\" goto done\r\n";
  body += L"del /f /q \"" + wideVictim + L"\" >nul 2>&1\r\n";
  body += L"set /a tries+=1\r\n";
  body += L"if %tries% GEQ 10 goto done\r\n";
  body += L"ping 127.0.0.1 -n 3 >nul\r\n";
  body += L"goto retry\r\n";
  body += L":done\r\n";
  // ── 先收子目录、最后收安装目录 ──
  //
  // `rd`（不带 `/s`）只删空目录，所以顺序反过来时安装目录必然还非空、删不掉，
  // 而它之后再没有第二次机会——症状是卸载后留下一个空壳目录。
  //
  // `dirs` 由调用方按「深的在前」给出，按同一顺序收即可。
  for (const std::string& line : dirs) {
    if (line.empty()) continue;
    const aipy::fsutil::NativePath full =
        aipy::fsutil::toNativePath(joinPath(installDir, line));
    if (!full.empty()) body += L"rd \"" + full + L"\" >nul 2>&1\r\n";
  }
  // 只用 rd（不带 /s）、只在为空时删：目录里用户自己放的东西必须留着。
  body += L"rd \"" + wideInstall + L"\" >nul 2>&1\r\n";
  // 删掉脚本自己。
  body += L"(goto) 2>nul & del /f /q \"%~f0\"\r\n";

  // 开头切 UTF-8 码页：路径里可能有中文用户名。
  std::string script = "chcp 65001 >nul\r\n";
  script += aipy::fsutil::toNativeUtf8(body);

  const aipy::fsutil::NativePath wideScript =
      aipy::fsutil::toNativePath(scriptPath);
  std::FILE* file = _wfopen(wideScript.c_str(), L"wb");
  if (file == nullptr) return aipy::Value(false);
  std::fwrite(script.data(), 1, script.size(), file);
  std::fclose(file);

  // ── cmd.exe 必须给完整路径 ──
  //
  // `CreateProcessW` 的 `lpApplicationName` **不查 PATH**（只有把命令整个
  // 交给 `lpCommandLine` 并且首段可解析时才会走搜索）。传 `L"cmd.exe"` 时
  // 它直接返回 0，收尾脚本一次都不执行——症状是卸载「成功」、退出码 0，
  // 而 `uninstall.exe` 与那几个空目录一直留在盘上，同一个 `aisetup_cleanup_*.cmd`
  // 还会在 %TEMP% 里越积越多。
  //
  // 走 `GetSystemDirectoryW` 拿的是 `C:\Windows\System32`，`cmd.exe` 在那里。
  wchar_t systemDir[MAX_PATH] = {};
  const UINT systemLen = ::GetSystemDirectoryW(systemDir, MAX_PATH);
  if (systemLen == 0 || systemLen >= MAX_PATH) return aipy::Value(false);
  const std::wstring cmdExe = std::wstring(systemDir) + L"\\cmd.exe";

  // 用 CREATE_NO_WINDOW 而不是 DETACHED_PROCESS：后者让 cmd.exe 完全没有
  // 控制台，一件命令都不执行就退出，收尾永远不跑。
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring command = L"\"" + cmdExe + L"\" /c \"" + wideScript + L"\"";
  const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
  const std::wstring wideTemp = aipy::fsutil::toNativePath(tempDir);
  if (::CreateProcessW(cmdExe.c_str(), command.data(), nullptr, nullptr, FALSE,
                       flags, nullptr,
                       wideTemp.empty() ? nullptr : wideTemp.c_str(),
                       &si, &pi) == 0) {
    // 拉不起来就别留一个永远不跑的脚本：挂到重启删除兜底。
    ::MoveFileExW(wideVictim.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return aipy::Value(false);
  }
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return aipy::Value(true);
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, cleanup_script, cleanupScriptImpl);
