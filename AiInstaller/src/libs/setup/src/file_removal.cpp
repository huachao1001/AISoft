// 卸载时的文件删除：遇到资源管理器占用的组件 dll 就先重启它再删。
//
// ── 为什么单独一个编译单元 ──
//
// 这一段要枚举进程与模块（`tlhelp32`），和 `system.cpp` 里那些「盘符、提权、
// 快捷方式」没有一行共用。放一起会让只需要 `default_install_dir` 的产物也
// 把进程枚举拖进来——按需链接的粒度是 `.obj`，同处一个 obj 就一起被抽。
//
// ── 它解决的具体症状 ──
//
// 进程内右键菜单扩展由 explorer 加载。卸载时 `DeleteFileW` 报
// ERROR_ACCESS_DENIED，脚本那一侧只看到「删除失败」；早先的做法是挂到重启
// 时删，于是「卸载完成」之后目录里还留着一份 dll，重装后右键菜单跑的可能
// 还是旧的那一份。所以这里主动识别占用者并让 explorer 重新加载。
#define _CRT_SECURE_NO_WARNINGS
#include "aipy/setup/setup.h"

#include "internal.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

#include <tlhelp32.h>

#include <cwchar>

namespace aipy {
namespace setup {
namespace {

// 路径比较：Windows 上大小写不敏感。用 `CompareStringOrdinal` 而不是自己
// 转小写——后者对非 ASCII 路径会失真，而用户名/目录里出现中文很常见。
bool samePathNoCase(const std::wstring& a, const std::wstring& b) {
  return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) ==
         CSTR_EQUAL;
}

// 去掉 `\\?\` 前缀与重复分隔符，让两条来源能比得上：
// 模块枚举给的是 `\\?\C:\...`，而我们手上的是普通路径。
std::wstring normalize(const std::wstring& path) {
  std::wstring text = path;
  if (text.rfind(L"\\\\?\\", 0) == 0) text = text.substr(4);
  // `\\?\UNC\server\share` 去掉前缀后是 `UNC\...`，还原成 `\\server\share`。
  if (text.rfind(L"UNC\\", 0) == 0) text = L"\\\\" + text.substr(4);
  return text;
}

// 一次删除尝试。顺便清掉只读位：带只读属性的文件 `DeleteFileW` 也会失败，
// 而那和「被占用」是两回事，不该触发重启 explorer。
bool deleteOnce(const std::wstring& path) {
  if (::DeleteFileW(path.c_str())) return true;
  const DWORD error = ::GetLastError();
  if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
    return true;  // 已经没了，按成功处理（幂等）。
  }
  if (error == ERROR_ACCESS_DENIED) {
    ::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (::DeleteFileW(path.c_str())) return true;
  }
  ::SetLastError(error);
  return false;
}

struct Holder {
  DWORD pid = 0;
  std::wstring name;  // 映像名，不含路径
};

// 哪些进程把这个路径当成模块加载了。
//
// 用 Toolhelp 的模块快照而不是 `EnumProcessModules`：前者按 pid 逐个开，
// 权限要求低一档，而且拿得到模块的完整路径（要按路径比，不能按名字比——
// 同一份 `shellmenu.dll` 可能装在别的应用目录里也有一份）。
std::vector<Holder> findHolders(const std::wstring& target) {
  std::vector<Holder> holders;
  const std::wstring wanted = normalize(target);

  HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return holders;

  PROCESSENTRY32W process = {};
  process.dwSize = sizeof(process);
  if (!::Process32FirstW(snapshot, &process)) {
    ::CloseHandle(snapshot);
    return holders;
  }
  do {
    // 系统进程（pid 0/4）与当前进程不用看：前者开不了，后者算不上「占用」。
    if (process.th32ProcessID == 0 || process.th32ProcessID == 4) continue;
    if (process.th32ProcessID == ::GetCurrentProcessId()) continue;

    HANDLE modules = ::CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, process.th32ProcessID);
    if (modules == INVALID_HANDLE_VALUE) continue;  // 别的用户/提权进程，跳过

    MODULEENTRY32W module = {};
    module.dwSize = sizeof(module);
    if (::Module32FirstW(modules, &module)) {
      do {
        if (samePathNoCase(normalize(module.szExePath), wanted)) {
          Holder holder;
          holder.pid = process.th32ProcessID;
          // 存**进程**的映像名，不是模块名：调用方要判断「占用者是不是
          // 资源管理器」，而 `szModule` 是那个 dll 自己的名字。
          holder.name = process.szExeFile;
          holders.push_back(holder);
          break;
        }
      } while (::Module32NextW(modules, &module));
    }
    ::CloseHandle(modules);
  } while (::Process32NextW(snapshot, &process));

  ::CloseHandle(snapshot);
  return holders;
}

// 资源管理器在 **Windows 目录**，不在 System32。
//
// ── 这条踩过，代价是一次白桌面 ──
//
// 早先这里用 `GetSystemDirectoryW` 拼出 `C:\Windows\System32\explorer.exe`，
// 那个文件根本不存在。`CreateProcessW` 失败、函数返回 false，而调用方之外
// 没有任何地方检查它——于是「结束 explorer → 尝试拉起 → 拉起失败」的结果
// 就是用户看着一片没有任务栏的桌面，要自己开任务管理器跑 explorer。
//
// 系统通常在几秒内自己重启 explorer（`AutoRestartShell=1`），但那是**兜底**，
// 不是这里可以依赖的东西：卸载流程紧接着就要删 dll，等系统慢慢拉起来之前
// 文件还锁着。所以路径必须是对的。
std::wstring explorerPath() {
  wchar_t windows[MAX_PATH] = {};
  const UINT length = ::GetWindowsDirectoryW(windows, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) return std::wstring();
  return std::wstring(windows, length) + L"\\explorer.exe";
}

bool isExplorer(const std::wstring& moduleName) {
  return samePathNoCase(moduleName, L"explorer.exe");
}

// 结束一个进程并等它真的退出。
//
// 必须等：`TerminateProcess` 只是「请求终止」，映射解除发生在进程对象真正
// 变成已退出之后。不等就重试删除，十次里大概会失败十次。
bool terminateAndWait(DWORD pid, DWORD timeoutMs) {
  HANDLE process = ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
  if (process == nullptr) return false;
  bool ok = false;
  if (::TerminateProcess(process, 1)) {
    ok = ::WaitForSingleObject(process, timeoutMs) == WAIT_OBJECT_0;
  }
  ::CloseHandle(process);
  return ok;
}

// 拉起资源管理器。它没有 `--restart` 这种参数；直接起一个，系统会接管桌面。
bool startExplorer() {
  const std::wstring exe = explorerPath();
  if (exe.empty()) return false;
  // ── 先确认文件在 ──
  //
  // 路径拼错时的 `CreateProcessW` 也只是返回 0，错误码是
  // ERROR_FILE_NOT_FOUND——与「系统拒绝启动」很难区分。先问一句文件在不在，
  // 让失败点落在「路径错了」还是「启动被拒」上。
  if (::GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info = {};
  std::wstring command = L"\"" + exe + L"\"";
  const BOOL created =
      ::CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                       0, nullptr, nullptr, &startup, &info);
  if (!created) return false;
  ::CloseHandle(info.hThread);
  ::CloseHandle(info.hProcess);
  return true;
}

// 等桌面真的回来：托盘窗口出现才算数。
//
// ── 为什么不能只看「explorer 进程在」 ──
//
// 新起的 explorer 在把 Shell_TrayWnd 建出来之前有一小段时间，那时任务栏是
// 空白的。卸载流程紧接着要重试删除，如果这时还以为「已经好了」，用户会在
// 桌面上看到它闪。所以这里等到托盘窗口出现（最多三秒），再往上报成功。
bool waitForShell(int timeoutMs) {
  const int step = 50;
  for (int waited = 0; waited <= timeoutMs; waited += step) {
    if (::FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr) return true;
    ::Sleep(step);
  }
  return false;
}

}  // namespace

std::string removeFileForcing(const std::string& path, bool restartExplorer,
                              bool* restarted, bool* shellRestored) {
  if (restarted != nullptr) *restarted = false;
  if (shellRestored != nullptr) *shellRestored = true;
  if (path.empty()) return "路径为空";

  const std::wstring wide = detail::toWide(path);
  if (wide.empty()) return "路径无法转换：" + path;

  if (deleteOnce(wide)) return std::string();
  if (!restartExplorer) {
    return "文件被占用：" + path;
  }

  // ── 找出占用者 ──
  std::vector<Holder> holders = findHolders(wide);
  bool heldByExplorer = false;
  std::string others;
  for (const Holder& holder : holders) {
    if (isExplorer(holder.name)) {
      heldByExplorer = true;
      continue;
    }
    if (!others.empty()) others += ", ";
    others += detail::toUtf8(holder.name);
  }

  // 别的程序占着不是这里该处理的事：重启别人的进程会把用户正在做的事丢掉，
  // 那种情况下报出名字让调用方决定（脚本会挂到重启时删除）。
  if (!others.empty() && !heldByExplorer) {
    return "文件被占用：" + path + "（" + others + "）";
  }

  // 没找到占用者：可能是权限、只读、或者映射已经解除但句柄还没放。不重启
  // 任何进程，只报告失败——调用方会挂到重启时删。
  if (!heldByExplorer) return "文件被占用：" + path;

  // ── 重启资源管理器 ──
  //
  // 只结束**确认持有这个 dll** 的 explorer。不做「找不到占用者就按名字杀
  // 全部 explorer」的兜底：那种猜测会让用户的桌面无故重建（打开的文件夹
  // 全关掉），而它未必能解决问题。识别不出来就报告失败，由调用方挂到重启
  // 时删除——宁可晚一次重启，也不要无端打断用户。
  bool killedAny = false;
  for (const Holder& holder : holders) {
    if (!isExplorer(holder.name)) continue;
    if (terminateAndWait(holder.pid, 10000)) killedAny = true;
  }
  if (!killedAny) return "无法结束占用文件的资源管理器：" + path;

  // ── 把桌面拉回来 ──
  //
  // 系统通常会在几秒内自己重启 explorer（`AutoRestartShell=1`），但那是兜底，
  // 不是可以依赖的：卸载紧接着要删 dll，等系统慢慢拉起来之前文件还锁着。
  // 自己先拉起一次，然后**等到托盘窗口出现**才算真的恢复。
  //
  // 早先这里只判断「explorer 进程在不在」就 `startExplorer()`，而那个函数
  // 拼错了路径（`System32\explorer.exe`），于是拉起永远失败、也没人检查——
  // 用户看到的就是一片没有任务栏的空白桌面。
  //
  // 「结束过」与「桌面回来了」是两件事，分别写进两个出参：前者让调用方重扫
  // 目录（句柄已释放），后者决定要不要向用户报「桌面没能恢复」。
  const bool shellBack =
      waitForShell(0) || (startExplorer() && waitForShell(3000));
  if (restarted != nullptr) *restarted = true;
  if (shellRestored != nullptr) *shellRestored = shellBack;

  // ── 再删 ──
  //
  // 重试几次：explorer 退出后映射解除与文件句柄关闭之间有一个很短的窗口，
  // 一次失败不代表删不掉。间隔用 `Sleep`，总共不超过两秒。
  for (int attempt = 0; attempt < 20; ++attempt) {
    if (deleteOnce(wide)) return std::string();
    ::Sleep(100);
  }

  return "文件仍被占用：" + path;
}

}  // namespace setup
}  // namespace aipy

#else

namespace aipy {
namespace setup {

std::string removeFileForcing(const std::string& path, bool, bool* restarted,
                              bool* shellRestored) {
  if (restarted != nullptr) *restarted = false;
  if (shellRestored != nullptr) *shellRestored = true;
  (void)path;
  return "当前平台不支持强制删除";
}

}  // namespace setup
}  // namespace aipy

#endif
