// `os.remove_force(path, restart_explorer)` —— 删一个文件，必要时重启资源管理器。
//
// 返回 `[error, restarted, shell_restored]`：
//
//   error          空串或可读原因
//   restarted      这次**结束过** explorer（任务栏会闪一下）
//   shell_restored 调用结束时桌面是完好的
//
// ── 为什么普通的 os.remove 不够 ──
//
// 进程内 shell 扩展（右键菜单组件）的 dll 会被 `explorer.exe` 加载，而且可能
// 长期留在它的地址空间里。此时 `DeleteFileW` 报 `ERROR_ACCESS_DENIED`，脚本
// 侧只看到「删除失败」。早先的做法是挂到重启时删——于是「卸载完成」之后安装
// 目录里还留着那份 dll，重装之后用户右键看到的可能还是旧版本。
//
// ── 为什么返回三元组而不是 bool ──
//
// 「删掉了」「怎么删掉的」「桌面还在不在」是三件事：
//
// * 「正常删掉」与「重启了资源管理器才删掉」要分开——后者该在结果页说一句，
//   否则用户会觉得桌面莫名其妙闪了一下。
// * 「重启过」不等于「桌面回来了」：路径拼错或启动被拒时 explorer 被结束了、
//   新的却没起来。只看前两项会把白桌面当成成功。
//
// ── 不碰非 explorer 的占用者 ──
//
// 重启别人的进程会把用户正在做的事丢掉。识别出是别的程序时只报出它的名字，
// 由调用方挂到重启时删除——宁可晚一次重启，也不要无端打断用户。
//
// 也不做「找不到占用者就按名字杀全部 explorer」的兜底：那种猜测会让用户的
// 桌面无故重建（打开的文件夹全关掉），而且未必能解决问题。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

#include <tlhelp32.h>
#endif

namespace {

#if defined(_WIN32)

// 路径比较：Windows 上大小写不敏感。用 `CompareStringOrdinal` 而不是自己
// 转小写——后者对非 ASCII 路径会失真，而用户名/目录里出现中文很常见。
bool samePathNoCase(const std::wstring& a, const std::wstring& b) {
  return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

// 去掉 `\\?\` 前缀，让两条来源能比得上：模块枚举给的是 `\\?\C:\...`，
// 而我们手上的是普通路径。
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
  std::wstring name;  // 进程映像名，不含路径
};

// 哪些进程把这个路径当成模块加载了。
//
// 用 Toolhelp 的模块快照而不是 `EnumProcessModules`：前者按 pid 逐个开，
// 权限要求低一档，而且拿得到模块的完整路径（要按路径比，不能按名字比——
// 同一份 dll 可能装在别的应用目录里也有一份）。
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
// 就是用户看着一片没有任务栏的桌面。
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
  // 先确认文件在：路径拼错时 `CreateProcessW` 也只是返回 0，错误码是
  // ERROR_FILE_NOT_FOUND——与「系统拒绝启动」很难区分。
  if (::GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info = {};
  std::wstring command = L"\"" + exe + L"\"";
  const BOOL created =
      ::CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                       nullptr, nullptr, &startup, &info);
  if (!created) return false;
  ::CloseHandle(info.hThread);
  ::CloseHandle(info.hProcess);
  return true;
}

// 等桌面真的回来：托盘窗口出现才算数。
//
// 新起的 explorer 在把 `Shell_TrayWnd` 建出来之前有一小段时间，那时任务栏是
// 空白的。卸载流程紧接着要重试删除，如果这时还以为「已经好了」，用户会在
// 桌面上看到它闪。所以等到托盘窗口出现（最多三秒）再往上报成功。
bool waitForShell(int timeoutMs) {
  const int step = 50;
  for (int waited = 0; waited <= timeoutMs; waited += step) {
    if (::FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr) return true;
    ::Sleep(step);
  }
  return false;
}

#endif

aipy::Value removeForceImpl(const aipy::Value* args, int count) {
  const std::string path = count >= 1 ? args[0].toString() : std::string();
  // 默认允许重启资源管理器：卸载一个挂了 shell 扩展的程序本来就要把那个
  // 扩展从外壳里摘掉，这是预期内的动作，不是副作用。
  const bool restartExplorer = count >= 2 ? args[1].toBool() : true;
  bool restarted = false;
  bool shellRestored = true;
  std::string error;

#if defined(_WIN32)
  const aipy::fsutil::NativePath wide = aipy::fsutil::toNativePath(path);
  if (path.empty() || wide.empty()) {
    error = "路径为空";
  } else if (deleteOnce(wide)) {
    error = std::string();
  } else if (!restartExplorer) {
    error = "文件被占用：" + path;
  } else {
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
      others += aipy::fsutil::toNativeUtf8(holder.name);
    }

    if (!others.empty() && !heldByExplorer) {
      error = "文件被占用：" + path + "（" + others + "）";
    } else if (!heldByExplorer) {
      // 没找到占用者：可能是权限、只读、或者映射已解除但句柄没放。不重启
      // 任何进程，只报告失败——调用方会挂到重启时删。
      error = "文件被占用：" + path;
    } else {
      // ── 重启资源管理器 ──
      //
      // 只结束**确认持有这个 dll** 的 explorer。识别不出来就报告失败，
      // 由调用方挂到重启时删除——宁可晚一次重启，也不要无端打断用户。
      bool killedAny = false;
      for (const Holder& holder : holders) {
        if (!isExplorer(holder.name)) continue;
        if (terminateAndWait(holder.pid, 10000)) killedAny = true;
      }
      if (!killedAny) {
        error = "无法结束占用文件的资源管理器：" + path;
      } else {
        // 「结束过」与「桌面回来了」是两件事，分别写进两个出参：前者让
        // 调用方重扫目录（句柄已释放），后者决定要不要报「桌面没能恢复」。
        const bool shellBack =
            waitForShell(0) || (startExplorer() && waitForShell(3000));
        restarted = true;
        shellRestored = shellBack;

        // 重试几次：explorer 退出后映射解除与文件句柄关闭之间有一个很短的
        // 窗口，一次失败不代表删不掉。
        bool deleted = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
          if (deleteOnce(wide)) {
            deleted = true;
            break;
          }
          ::Sleep(100);
        }
        error = deleted ? std::string() : "文件仍被占用：" + path;
      }
    }
  }
#else
  error = "当前平台不支持强制删除";
#endif

  if (!error.empty()) aipy::diagnose(error);
  aipy::Value::List result;
  result.push_back(aipy::Value(error));
  result.push_back(aipy::Value(restarted));
  result.push_back(aipy::Value(shellRestored));
  return aipy::Value::list(std::move(result));
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, remove_force, removeForceImpl);
