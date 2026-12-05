// `setup` 的系统动作：盘符、提权、快捷方式、进程、收尾、消息框。
//
// 逻辑照 AiInstaller 的旧实现（AiUI 的 install_windows.cpp）搬，理由都在
// 那些注释里：跳过系统盘、盘根探针、提权通道带模式、收尾不用 DETACHED_PROCESS。
#define _CRT_SECURE_NO_WARNINGS
#include "aipy/setup/setup.h"

#include "internal.h"
#include "registry.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
// windows.h 必须排在前面：shellapi.h / shlobj.h 依赖它先定义 EXTERN_C。
#include <windows.h>

// pylib 是静态库，`#pragma comment(lib, ...)` 会跟着 obj 进最终产物；
// 缺了它，打包安装器时链接器报「无法解析的外部符号 PathFileExistsW」
// （它来自 shlwapi，不是默认库）。
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#endif

namespace aipy {
namespace setup {
namespace {

#if defined(_WIN32)

// 卸载程序在安装目录里的固定名字。收尾脚本按它删。
constexpr const char* kUninstallFileName = "uninstall.exe";

// 递归创建目录，逐级建，最后一级失败才算失败。
bool ensureDir(const std::wstring& dir) {
  if (dir.empty()) return false;
  if (::PathFileExistsW(dir.c_str())) return true;
  std::wstring parent = dir;
  const std::size_t slash = parent.find_last_of(L'\\');
  if (slash != std::wstring::npos && slash > 2) {
    if (!ensureDir(parent.substr(0, slash))) return false;
  }
  return ::CreateDirectoryW(dir.c_str(), nullptr) != 0 ||
         ::GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring knownFolder(const KNOWNFOLDERID& id) {
  wchar_t* base = nullptr;
  if (FAILED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &base))) return {};
  std::wstring dir = base;
  ::CoTaskMemFree(base);
  return dir;
}

std::wstring startMenuPrograms(bool allUsers) {
  return allUsers ? knownFolder(FOLDERID_CommonPrograms) : knownFolder(FOLDERID_Programs);
}

// IShellLink 是 COM 对象：本库可能被一个尚未初始化 COM 的进程调用，
// 自己配对初始化，RPC_E_CHANGED_MODE 时沿用现有套间。
bool createShellLink(const std::wstring& linkPath, const std::wstring& target,
                     const std::wstring& workDir, const std::wstring& description) {
  const HRESULT comInit =
      ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool ownCom = SUCCEEDED(comInit);

  IShellLinkW* link = nullptr;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&link)))) {
    if (ownCom) ::CoUninitialize();
    return false;
  }
  link->SetPath(target.c_str());
  link->SetWorkingDirectory(workDir.c_str());
  link->SetDescription(description.c_str());

  bool ok = false;
  IPersistFile* file = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file)))) {
    ok = SUCCEEDED(file->Save(linkPath.c_str(), TRUE));
    file->Release();
  }
  link->Release();
  if (ownCom) ::CoUninitialize();
  return ok;
}

// CreateProcessW 的 lpApplicationName 不查 PATH：裸名字先解析成完整路径。
std::wstring resolveExecutable(const std::wstring& exe) {
  if (exe.find_first_of(L"\\/") != std::wstring::npos) return exe;
  wchar_t resolved[MAX_PATH] = {};
  const DWORD length = ::SearchPathW(nullptr, exe.c_str(), L".exe", MAX_PATH, resolved,
                                     nullptr);
  if (length == 0 || length >= MAX_PATH) return {};
  return resolved;
}

#endif

}  // namespace

// ── 进程与身份 ──

std::string selfPath() { return detail::selfExecutablePath(); }

bool isElevated() {
#if defined(_WIN32)
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  TOKEN_ELEVATION elevation{};
  DWORD size = sizeof(elevation);
  const BOOL ok = ::GetTokenInformation(token, TokenElevation, &elevation, size, &size);
  ::CloseHandle(token);
  return ok != 0 && elevation.TokenIsElevated != 0;
#else
  return false;
#endif
}

bool canWriteMachineRegistry() {
#if defined(_WIN32)
  // 探针键放在 `HKLM\Software` 下：与卸载项、系统集成的落点同一个根，
  // 权限要求一致。名字固定，写完立刻删——即使删失败也只是留一个空键，
  // 不会有残留数据。
  const wchar_t kProbe[] =
      L"Software\\AiInstaller\\__write_probe_do_not_use";
  HKEY key = nullptr;
  const LSTATUS created = ::RegCreateKeyExW(
      HKEY_LOCAL_MACHINE, kProbe, 0, nullptr, REG_OPTION_NON_VOLATILE,
      KEY_WRITE, nullptr, &key, nullptr);
  if (created != ERROR_SUCCESS) return false;
  ::RegCloseKey(key);
  // 删不掉不改变结论（写已经成功了）。空键留着也无害。
  ::RegDeleteKeyW(HKEY_LOCAL_MACHINE, kProbe);
  return true;
#else
  return false;
#endif
}

bool relaunchElevated(const std::string& extraArgs) {
#if defined(_WIN32)
  const std::wstring exe = detail::toWide(selfPath());
  if (exe.empty()) return false;

  // 原命令行原样带过去。只给含空格的参数加引号：无脑全加会把
  // --dir="C:\x" 变成 "--dir="C:\x""。
  std::wstring args;
  int count = 0;
  if (LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &count)) {
    for (int i = 1; i < count; ++i) {
      std::wstring arg = argv[i];
      if (!args.empty()) args += L' ';
      if (arg.find(L' ') != std::wstring::npos && arg.find(L'"') == std::wstring::npos) {
        args += L'"' + arg + L'"';
      } else {
        args += arg;
      }
    }
    ::LocalFree(argv);
  }
  if (!extraArgs.empty()) {
    if (!args.empty()) args += L' ';
    args += detail::toWide(extraArgs);
  }

  SHELLEXECUTEINFOW info{};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS;
  info.lpVerb = L"runas";
  info.lpFile = exe.c_str();
  info.lpParameters = args.empty() ? nullptr : args.c_str();
  info.nShow = SW_SHOWNORMAL;
  if (!::ShellExecuteExW(&info)) return false;
  if (info.hProcess) ::CloseHandle(info.hProcess);
  return true;
#else
  (void)extraArgs;
  return false;
#endif
}

// ── 选盘 ──

std::vector<Volume> listVolumes() {
  std::vector<Volume> volumes;
#if defined(_WIN32)
  wchar_t windowsDir[MAX_PATH] = {};
  const wchar_t systemDrive =
      (::GetWindowsDirectoryW(windowsDir, MAX_PATH) != 0) ? windowsDir[0] : L'C';
  for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
    const std::wstring root = std::wstring(1, letter) + L":\\";
    // 只认固定盘：可移动盘拔掉后程序就没了。
    if (::GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
    ULARGE_INTEGER freeBytes{};
    if (!::GetDiskFreeSpaceExW(root.c_str(), &freeBytes, nullptr, nullptr)) continue;
    Volume volume;
    volume.root = detail::toUtf8(root);
    volume.system = letter == systemDrive;
    volume.freeBytes = static_cast<unsigned long long>(freeBytes.QuadPart);
    volumes.push_back(volume);
  }
#endif
  return volumes;
}

bool volumeWritable(const std::string& root) {
#if defined(_WIN32)
  if (root.empty()) return false;
  // 有些机器只给管理员写盘根（ACL 里 Authenticated Users 只有读权限）。
  // 建一个探针文件确认能写，比让用户在安装末尾看到「无法创建目录」好。
  const std::string probe = detail::joinPath(root, ".aisetup_probe_" +
                                                        std::to_string(::GetCurrentProcessId()));
  HANDLE handle = ::CreateFileW(detail::toWide(probe).c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  ::CloseHandle(handle);
  ::DeleteFileW(detail::toWide(probe).c_str());
  return true;
#else
  (void)root;
  return false;
#endif
}

std::string pickVolume() {
  const std::vector<Volume> volumes = listVolumes();
  // 1. 非系统盘且可写，按盘符字母序取第一个。
  for (const Volume& volume : volumes) {
    if (volume.system) continue;
    if (volumeWritable(volume.root)) return volume.root;
  }
  // 2. 没有这样的盘时退系统盘——只有系统盘可用时必须能用它。
  for (const Volume& volume : volumes) {
    if (!volume.system) continue;
    if (volumeWritable(volume.root)) return volume.root;
  }
  return {};
}

std::string joinInstallDir(const std::string& volumeRoot, const std::string& subdir) {
  if (volumeRoot.empty()) return {};
  if (subdir.empty()) return {};
  return detail::joinPath(detail::stripTrailingSlash(volumeRoot), subdir);
}

std::string defaultInstallDir(const std::string& subdir) {
  return joinInstallDir(pickVolume(), subdir);
}

std::vector<std::string> missingDirectories(const std::string& dir) {
  std::vector<std::string> missing;
  std::string current = detail::stripTrailingSlash(dir);
  while (!current.empty() && current.size() > 3) {
    if (detail::isDirectory(current)) break;
    missing.push_back(current);
    current = detail::parentOf(current);
  }
  // 由内到外：调用方按这个顺序收回时，先删最里层。
  std::reverse(missing.begin(), missing.end());
  return missing;
}

// ── 快捷方式 ──

std::string createShortcut(const std::string& targetDir, const std::string& exeName,
                           const std::string& displayName, bool allUsers) {
#if defined(_WIN32)
  if (targetDir.empty() || exeName.empty()) return {};
  const std::wstring exe = detail::toWide(detail::joinPath(targetDir, exeName));
  if (!::PathFileExistsW(exe.c_str())) return "主程序不存在：" + exeName;

  const std::wstring programs = startMenuPrograms(allUsers);
  if (programs.empty()) return "取不到开始菜单目录";
  if (!ensureDir(programs)) return "无法创建开始菜单目录";

  const std::wstring link = programs + L"\\" + detail::toWide(displayName) + L".lnk";
  return createShellLink(link, exe, detail::toWide(targetDir), detail::toWide(displayName))
             ? std::string()
             : "无法创建快捷方式";
#else
  (void)targetDir; (void)exeName; (void)displayName; (void)allUsers;
  return {};
#endif
}

std::string removeShortcut(const std::string& displayName, bool allUsers) {
#if defined(_WIN32)
  const std::wstring programs = startMenuPrograms(allUsers);
  if (programs.empty() || displayName.empty()) return {};
  ::DeleteFileW((programs + L"\\" + detail::toWide(displayName) + L".lnk").c_str());
#endif
  return {};
}

// ── 执行命令 ──

int runAndWait(const std::string& exePath, const std::string& args,
               const std::string& workDir) {
#if defined(_WIN32)
  if (exePath.empty()) return -1;
  const std::wstring app = resolveExecutable(detail::toWide(exePath));
  if (app.empty()) return -1;

  std::wstring command = L'"' + app + L'"';
  if (!args.empty()) {
    command += L' ';
    command += detail::toWide(args);
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring mutableCommand = command;
  const std::wstring wideDir = detail::toWide(workDir);
  if (!::CreateProcessW(app.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, wideDir.empty() ? nullptr : wideDir.c_str(), &si,
                        &pi)) {
    return -1;
  }
  ::WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  ::GetExitCodeProcess(pi.hProcess, &code);
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return static_cast<int>(code);
#else
  (void)exePath; (void)args; (void)workDir;
  return -1;
#endif
}

bool launchDetached(const std::string& exePath, const std::string& args,
                    const std::string& workDir) {
#if defined(_WIN32)
  if (exePath.empty()) return false;
  const std::wstring app = resolveExecutable(detail::toWide(exePath));
  if (app.empty()) return false;

  std::wstring command = L'"' + app + L'"';
  if (!args.empty()) {
    command += L' ';
    command += detail::toWide(args);
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  // 不继承句柄：卸载收尾进程要能活过调用方退出。
  // 用 CREATE_NO_WINDOW 而不是 DETACHED_PROCESS：后者让 cmd.exe 拿不到控制台，
  // 一条命令都不执行就退出，收尾脚本永远不跑。
  const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
  const std::wstring wideDir = detail::toWide(workDir);
  std::wstring mutableCommand = command;
  if (!::CreateProcessW(app.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
                        flags, nullptr, wideDir.empty() ? nullptr : wideDir.c_str(),
                        &si, &pi)) {
    return false;
  }
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return true;
#else
  (void)exePath; (void)args; (void)workDir;
  return false;
#endif
}

// ── 收尾 ──

bool deleteFileOnReboot(const std::string& path) {
#if defined(_WIN32)
  if (path.empty()) return false;
  return ::MoveFileExW(detail::toWide(path).c_str(), nullptr,
                       MOVEFILE_DELAY_UNTIL_REBOOT) != 0;
#else
  (void)path;
  return false;
#endif
}

bool replaceFileOnReboot(const std::string& staged, const std::string& target) {
#if defined(_WIN32)
  if (staged.empty() || target.empty()) return false;
  if (!::PathFileExistsW(detail::toWide(staged).c_str())) return false;
  return ::MoveFileExW(detail::toWide(staged).c_str(), detail::toWide(target).c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_DELAY_UNTIL_REBOOT) != 0;
#else
  (void)staged; (void)target;
  return false;
#endif
}

bool removeEmptyDirectory(const std::string& dir) {
#if defined(_WIN32)
  if (dir.empty()) return false;
  // 只用 RemoveDirectoryW（不递归）：目录里还有东西时必须失败。
  // 卸载时「用户自己放的文件」要留着，而 `rd /s` 会把它们一起删掉。
  return ::RemoveDirectoryW(detail::toWide(dir).c_str()) != 0;
#else
  (void)dir;
  return false;
#endif
}

bool scheduleSelfCleanup(const std::string& installDir,
                         const std::vector<std::string>& createdDirs) {
#if defined(_WIN32)
  if (installDir.empty()) return false;
  wchar_t tempPath[MAX_PATH] = {};
  if (::GetTempPathW(MAX_PATH, tempPath) == 0) return false;
  const std::string tempDir = detail::toUtf8(std::wstring(tempPath));
  if (tempDir.empty()) return false;

  const std::string scriptPath = detail::joinPath(
      tempDir, "aisetup_uninstall_" + std::to_string(::GetCurrentProcessId()) + ".cmd");

  const std::wstring uninstaller =
      detail::toWide(detail::joinPath(installDir, kUninstallFileName));

  std::wstring body;
  body += L"@echo off\r\n";
  body += L"ping 127.0.0.1 -n 4 >nul\r\n";
  body += L"set /a tries=0\r\n";
  body += L":retry\r\n";
  body += L"if not exist \"" + uninstaller + L"\" goto done\r\n";  body += L"del /f /q \"" + uninstaller + L"\" >nul 2>&1\r\n";
  body += L"set /a tries+=1\r\n";
  body += L"if %tries% GEQ 10 goto done\r\n";
  body += L"ping 127.0.0.1 -n 3 >nul\r\n";
  body += L"goto retry\r\n";
  body += L":done\r\n";
  // 只用 rd（不带 /s）、只在为空时删：目录里用户自己放的东西必须留着。
  body += L"rd \"" + detail::toWide(installDir) + L"\" >nul 2>&1\r\n";
  for (auto it = createdDirs.rbegin(); it != createdDirs.rend(); ++it) {
    if (it->empty()) continue;
    body += L"rd \"" + detail::toWide(*it) + L"\" >nul 2>&1\r\n";
  }
  body += L"(goto) 2>nul & del /f /q \"%~f0\"\r\n";

  // cmd 按控制台代码页解析 .cmd；路径里可能有中文用户名，写 UTF-8 并切 65001。
  std::string script = "chcp 65001 >nul\r\n";
  script += detail::toUtf8(body);

  std::FILE* file = _wfopen(detail::toWide(scriptPath).c_str(), L"wb");
  if (file == nullptr) {
    deleteFileOnReboot(detail::joinPath(installDir, kUninstallFileName));
    return false;
  }
  std::fwrite(script.data(), 1, script.size(), file);
  std::fclose(file);

  return launchDetached("cmd.exe", "/c \"" + scriptPath + "\"", tempDir);
#else
  (void)installDir; (void)createdDirs;
  return false;
#endif
}

// ── 对话框 ──

void showMessage(const std::string& title, const std::string& message, bool error) {
#if defined(_WIN32)
  ::MessageBoxW(nullptr, detail::toWide(message).c_str(), detail::toWide(title).c_str(),
                MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
#else
  (void)title; (void)message; (void)error;
#endif
}

const char* uninstallFileName() { return kUninstallFileName; }

void exitProcess(int code, const std::string& message) {
  // 诊断走 stderr：部署脚本常常重定向 stdout 收集输出，错误混进去会把它弄脏。
  if (!message.empty()) {
    std::fprintf(stderr, "%s\n", message.c_str());
    std::fflush(stderr);
  }
  std::exit(code);
}

}  // namespace setup
}  // namespace aipy
