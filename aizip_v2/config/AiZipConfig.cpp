// AiZipConfig.dll —— 卸载入口，按 AiInstaller 的标准配置 ABI 导出。
//
// ── 为什么需要一个 DLL ──
// 安装器的卸载路径只有一条：调用安装目录里 [config] module 声明的 dll，
// 让它导出 `AiSetupConfigRemove`。清单里的 [commands] 只在**安装**时执行，
// 没有对应的「卸载命令」。所以要让「卸载应用时顺手清掉右键菜单与文件关联」，
// 就必须有一个这样的 dll。
//
// ── 为什么它只是转发 ──
// 真正的注册逻辑在 AiZip.exe 里（`src/shellsetup.py`），由 Python 脚本维护
// 那些注册表键。把同一套逻辑在 C++ 里再写一遍，两处必然漂移——而漂移的
// 症状是「主程序装的菜单，卸载后还剩一半」。所以这一层只做一件事：
// 起一个 `AiZip.exe --uninstall`，等它跑完，把结果翻成 ABI 的返回值。
//
// ── 它不是 COM 外壳 ──
// 原版 `AiZipExt.dll` 同时是资源管理器的 shell 扩展（`IContextMenu`），
// 所以必须常驻、必须按位数编。本程序用静态动词注册菜单（见 src/shellsetup.py
// 顶部），外壳不加载任何 dll。这个 dll 只在安装/卸载那一刻被加载一次。
//
// ── 为什么还要实现 Apply / IsReady ──
// ABI 要求四个函数齐全，缺一即视为模块不可用。安装时安装器会调 Apply，
// 所以这里也转发成 `AiZip.exe`（不带参数启动一次即会自注册），保持
// 「安装器装的」与「主程序自愈时装的」是同一套东西。
//
// ── 静默安装：带 AISETUP_CONFIG_INLINE 时不启动 GUI ──
// 「启动主程序让它自注册」在交互式安装里没问题，但在无人值守部署里会留下
// 一个没人关得掉的窗口和进程。安装器在静默模式下会带上这个标志，此时改为
// 同步跑 `AiZip.exe --install-integration`：它只写注册表，写完立即退出。
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <string>

#define AISETUP_CONFIG_EXPORTS
#include "AiInstaller/config_abi.h"

#include "shell_menu_ids.h"

namespace {

// 结果缓冲：ABI 要求 message 活到下次调用，不能是栈上的字符串。
std::wstring g_message;

AiSetupConfigResult ok() {
  g_message.clear();
  return AiSetupConfigResult{0, g_message.c_str()};
}

AiSetupConfigResult fail(const std::wstring& message) {
  g_message = message;
  return AiSetupConfigResult{1, g_message.c_str()};
}

// 把 exe 路径包进引号：安装目录可能带空格（`C:\Program Files\...`）。
std::wstring quote(const std::wstring& text) { return L"\"" + text + L"\""; }

// 起一个子进程并等它结束，返回它的退出码；起不来时返回 -1。
//
// ── 为什么要等 ──
// 卸载器要在我们清完注册表之后才删文件。不等的话它会先删掉 AiZip.exe，
// 而我们的子进程还没跑——症状是「卸载完成，右键菜单还在」，因为那个
// 清理进程启动失败或跑了个已被删除的映像。
int runAndWait(const std::wstring& commandLine) {
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};

  // CreateProcessW 会就地修改命令行缓冲，所以必须先复制一份到可写内存。
  std::wstring mutableCommand = commandLine;
  const BOOL started =
      CreateProcessW(nullptr, &mutableCommand[0], nullptr, nullptr, FALSE,
                     CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  if (!started) return -1;

  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return static_cast<int>(code);
}

// 取请求里的 exe 路径；缺失时为空。
//
// 不自己从 installDir 拼名字：ABI 明确给了 `hostExePath`，而安装器可能把
// 应用改了名（或装在子目录里）。用调用方给的才是唯一正确的来源——原版
// aizip_config.cpp 也是这么写的。
std::wstring hostExe(const AiSetupConfigRequest* request) {
  if (request == nullptr || request->hostExePath == nullptr) return std::wstring();
  return std::wstring(request->hostExePath);
}

bool versionOk(const AiSetupConfigRequest* request) {
  return request != nullptr && request->apiVersion == AISETUP_CONFIG_API_VERSION;
}

// 取安装目录。ABI 给了就不猜；缺失时退回 exe 所在目录——两者在正常安装里
// 是同一个地方，但组件必须与 exe 同目录，用哪个都得对。
std::wstring installDirOf(const AiSetupConfigRequest* request,
                          const std::wstring& exe) {
  if (request != nullptr && request->installDir != nullptr &&
      request->installDir[0] != L'\0') {
    return std::wstring(request->installDir);
  }
  const size_t slash = exe.find_last_of(L'\\');
  return slash == std::wstring::npos ? std::wstring() : exe.substr(0, slash);
}

// ── 右键菜单组件的注册 ──
//
// 这一段是 AiUI src/os/windows/shell_menu_register.cpp 的等价实现，只保留
// 「组件已在磁盘上」那条路（componentResourceId = 0）。放在这里而不是链接
// AiUI 库：为一段注册逻辑拉进整套 UI 库，dll 会从几十 KB 涨到几 MB。
//
// 注册布局（全部在 HKCU\Software\Classes 下，不需要管理员）：
//   CLSID\{...}                          默认值 = 显示名
//   CLSID\{...}\InprocServer32           默认值 = 组件绝对路径
//                                        ThreadingModel = Apartment
//   CLSID\{...}\AppPath                  默认值 = 宿主 exe 绝对路径
//   *\shellex\ContextMenuHandlers\AIUI_AIZip              默认值 = CLSID
//   Directory\shellex\ContextMenuHandlers\AIUI_AIZip      默认值 = CLSID
std::wstring regWrite(HKEY root, const std::wstring& key, const wchar_t* name,
                      const std::wstring& value) {
  HKEY handle = nullptr;
  if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &handle,
                      nullptr) != ERROR_SUCCESS) {
    return L"无法写入注册表：" + key;
  }
  const LONG result = RegSetValueExW(
      handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(handle);
  return result == ERROR_SUCCESS ? std::wstring() : L"无法写入注册表值：" + key;
}

std::wstring regRead(HKEY root, const std::wstring& key, const wchar_t* name) {
  HKEY handle = nullptr;
  if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &handle) != ERROR_SUCCESS) {
    return std::wstring();
  }
  wchar_t buffer[MAX_PATH * 2] = {};
  DWORD size = sizeof(buffer);
  const LONG result = RegQueryValueExW(handle, name, nullptr, nullptr,
                                       reinterpret_cast<BYTE*>(buffer), &size);
  RegCloseKey(handle);
  return result == ERROR_SUCCESS ? std::wstring(buffer) : std::wstring();
}

// 删一棵键。不存在也算成功（注销是幂等的）。
void regDeleteTree(HKEY root, const std::wstring& key) {
  RegDeleteTreeW(root, key.c_str());
}

// 菜单挂载键。前缀 AIUI_ 与 AiUI 的实现保持一致：旧版本不带前缀，
// 注册时顺手清掉，否则会同时出现两套入口。
std::wstring handlerKey(const wchar_t* target) {
  return std::wstring(L"Software\\Classes\\") + target +
         L"\\shellex\\ContextMenuHandlers\\AIUI_" AIZIP_SHELL_MENU_HANDLER_ID;
}

std::wstring registerMenuHandler(const std::wstring& installDir,
                                 const std::wstring& exe) {
  const std::wstring dll = installDir + L"\\" AIZIP_SHELL_MENU_COMPONENT;
  if (!PathFileExistsW(dll.c_str())) {
    return L"安装目录里没有右键菜单组件：" AIZIP_SHELL_MENU_COMPONENT;
  }

  const std::wstring clsidKey =
      std::wstring(L"Software\\Classes\\CLSID\\") + AIZIP_SHELL_MENU_CLSID;
  std::wstring error = regWrite(HKEY_CURRENT_USER, clsidKey, nullptr, L"AiZip 右键菜单");
  if (!error.empty()) return error;
  error = regWrite(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", nullptr, dll);
  if (!error.empty()) return error;
  // 资源管理器在 UI 线程上调用组件，必须是 Apartment
  error = regWrite(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", L"ThreadingModel",
                   L"Apartment");
  if (!error.empty()) return error;
  // 组件启动谁；写在这里就不必假设组件与 exe 同目录
  error = regWrite(HKEY_CURRENT_USER, clsidKey + L"\\AppPath", nullptr, exe);
  if (!error.empty()) return error;

  // 挂到「所有文件」与「所有目录」两处
  for (const wchar_t* target : {L"*", L"Directory"}) {
    error = regWrite(HKEY_CURRENT_USER, handlerKey(target), nullptr, AIZIP_SHELL_MENU_CLSID);
    if (!error.empty()) return error;
    // 旧版本用不带 AIUI_ 前缀的键；不清掉会同时出现两套入口
    regDeleteTree(HKEY_CURRENT_USER,
                  std::wstring(L"Software\\Classes\\") + target +
                      L"\\shellex\\ContextMenuHandlers\\" AIZIP_SHELL_MENU_HANDLER_ID);
  }

  // ── 清掉旧版的静态菜单项 ──
  //
  // 上一版用注册表静态动词。升级安装时它们还在，会与 COM 组件一起出现，
  // 同一批动作在右键里重复两遍。在这里顺手删，用户不必先卸载再装。
  for (const wchar_t* target : {L"*", L"Directory"}) {
    for (const wchar_t* id :
         {L"aizip.open", L"aizip.extract", L"aizip.extract.to",
          L"aizip.extract.here", L"aizip.compress", L"aizip.compress.zip",
          L"aizip.compress.dir", L"aizip.compress.zip.dir"}) {
      regDeleteTree(HKEY_CURRENT_USER,
                    std::wstring(L"Software\\Classes\\") + target + L"\\shell\\" + id);
    }
  }

  // 拆掉另一个根键里的影子登记（HKCR 是合并视图，HKCU 优先）。
  // 换过安装范围、或开发期跑过免安装副本之后，HKLM 里会留一份指向旧路径的
  // 同名 CLSID，而实际生效的正是它——注册表逐项看都对，右键却加载了另一份。
  const std::wstring otherInproc =
      regRead(HKEY_LOCAL_MACHINE, clsidKey + L"\\InprocServer32", nullptr);
  const bool otherIsOurs =
      CompareStringOrdinal(otherInproc.c_str(), -1, dll.c_str(), -1, TRUE) == CSTR_EQUAL;
  if (!otherIsOurs) {
    for (const wchar_t* target : {L"*", L"Directory"}) {
      regDeleteTree(HKEY_LOCAL_MACHINE, handlerKey(target));
    }
    regDeleteTree(HKEY_LOCAL_MACHINE, clsidKey);
  }

  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  return std::wstring();
}

void unregisterMenuHandler() {
  // 两个根键都清：注销时没人能确定当初装在哪一边。
  // CLSID 与挂载键都是本程序独占的命名空间，删掉不会误伤别人。
  for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    for (const wchar_t* target : {L"*", L"Directory"}) {
      regDeleteTree(root, handlerKey(target));
      regDeleteTree(root, std::wstring(L"Software\\Classes\\") + target +
                              L"\\shellex\\ContextMenuHandlers\\" AIZIP_SHELL_MENU_HANDLER_ID);
    }
    regDeleteTree(root, std::wstring(L"Software\\Classes\\CLSID\\") +
                            AIZIP_SHELL_MENU_CLSID);

    // ── 旧版的静态菜单项 ──
    //
    // 上一版用注册表静态动词（`*\shell\aizip.xxx`）。换成 COM 组件之后那些
    // 项没人删了，留着会在右键里重复出现同一批动作，而主程序的自愈逻辑已经
    // 不再管它们。
    for (const wchar_t* target : {L"*", L"Directory"}) {
      for (const wchar_t* id :
           {L"aizip.open", L"aizip.extract", L"aizip.extract.to",
            L"aizip.extract.here", L"aizip.compress", L"aizip.compress.zip",
            L"aizip.compress.dir", L"aizip.compress.zip.dir"}) {
        regDeleteTree(root, std::wstring(L"Software\\Classes\\") + target +
                                L"\\shell\\" + id);
      }
    }
  }
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

}  // namespace

extern "C" {

AISETUP_CONFIG_API AiSetupConfigResult
AiSetupConfigApply(const AiSetupConfigRequest* request) {
  if (!versionOk(request)) return fail(L"接口版本不匹配");
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return fail(L"缺少主程序路径");
  const std::wstring dir = installDirOf(request, exe);

  // ── 在本模块里直接注册，不再起子进程 ──
  //
  // 早先是「跑一次 AiZip.exe --install-integration，让它自己写注册表」。
  // 那条路要等一个完整的进程启动（约 300ms），而且换来的只是「主程序启动时
  // 也会自愈」这一条副作用——而自愈本来就还在（见 src/main.py 的
  // install_shell_integration）。安装器只需要结果，不需要那个进程。
  const std::wstring error = registerMenuHandler(dir, exe);
  if (!error.empty()) return fail(error);
  return ok();
}

AISETUP_CONFIG_API AiSetupConfigResult
AiSetupConfigRemove(const AiSetupConfigRequest* request) {
  if (!versionOk(request)) return fail(L"接口版本不匹配");
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return fail(L"缺少主程序路径");

  // 先撤菜单组件，再让主程序清文件关联（那一份规则在 shellsetup.py 里，
  // 与主程序自愈时用的是同一套，不能在这里抄第二遍）。
  unregisterMenuHandler();

  const int code = runAndWait(quote(exe) + L" --uninstall");
  if (code < 0) return fail(L"无法执行 " + exe + L" --uninstall");
  if (code != 0) return fail(L"卸载清理失败（退出码 " + std::to_wstring(code) + L"）");
  return ok();
}

AISETUP_CONFIG_API int AiSetupConfigIsReady(const AiSetupConfigRequest* request) {
  if (!versionOk(request)) return -1;
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return -1;
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return 0;

  // 组件与宿主路径都得对。只判「exe 存在」的话，换过目录之后菜单仍指向
  // 旧路径，而安装器会认为一切就绪、什么都不修。
  const std::wstring dir = installDirOf(request, exe);
  const std::wstring dll = dir + L"\\" AIZIP_SHELL_MENU_COMPONENT;
  if (!PathFileExistsW(dll.c_str())) return 0;

  const std::wstring clsidKey =
      std::wstring(L"Software\\Classes\\CLSID\\") + AIZIP_SHELL_MENU_CLSID;
  const std::wstring inproc =
      regRead(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", nullptr);
  if (CompareStringOrdinal(inproc.c_str(), -1, dll.c_str(), -1, TRUE) != CSTR_EQUAL) {
    return 0;
  }
  const std::wstring appPath = regRead(HKEY_CURRENT_USER, clsidKey + L"\\AppPath", nullptr);
  if (CompareStringOrdinal(appPath.c_str(), -1, exe.c_str(), -1, TRUE) != CSTR_EQUAL) {
    return 0;
  }
  // 挂载键必须指向本 CLSID
  const std::wstring mounted = regRead(HKEY_CURRENT_USER, handlerKey(L"*"), nullptr);
  if (CompareStringOrdinal(mounted.c_str(), -1, AIZIP_SHELL_MENU_CLSID, -1, TRUE) != CSTR_EQUAL) {
    return 0;
  }
  return 1;
}

AISETUP_CONFIG_API int AiSetupConfigVersion(void) {
  return AISETUP_CONFIG_API_VERSION;
}

}  // extern "C"
