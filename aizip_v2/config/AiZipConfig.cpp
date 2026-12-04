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

#include <string>

#define AISETUP_CONFIG_EXPORTS
#include "AiInstaller/config_abi.h"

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

}  // namespace

extern "C" {

AISETUP_CONFIG_API AiSetupConfigResult
AiSetupConfigApply(const AiSetupConfigRequest* request) {
  if (!versionOk(request)) return fail(L"接口版本不匹配");
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return fail(L"缺少主程序路径");

  // ── 静默安装：同步跑一次注册动作，立即退出 ──
  //
  // 无人值守部署没有人能关窗口，所以不能走下面那条「启动主程序」的路。
  // `--install-integration` 只写注册表就退出，这里必须等它结束——安装器
  // 紧接着要报告安装结果。
  if ((request->flags & AISETUP_CONFIG_INLINE) != 0) {
    const int code = runAndWait(quote(exe) + L" --install-integration");
    if (code < 0) return fail(L"无法执行 " + exe + L" --install-integration");
    if (code != 0) {
      return fail(L"注册系统集成失败（退出码 " + std::to_wstring(code) + L"）");
    }
    return ok();
  }

  // 不带开关启动一次：主程序的 `install_shell_integration` 会把菜单与关联
  // 按当前 exe 路径重写一遍（幂等）。等它退出——它是个 GUI 程序，装完就
  // 停在那儿等用户关窗，所以这里不等待，直接返回。
  //
  // 不等待的理由与 Remove 相反：安装时主程序是**用户接下来要用**的东西，
  // 让它留在前台比让进度条卡住更合理。安装器只关心文件落盘完成。
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  std::wstring command = quote(exe);
  if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, 0, nullptr,
                      nullptr, &startup, &process)) {
    return fail(L"无法启动主程序");
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return ok();
}

AISETUP_CONFIG_API AiSetupConfigResult
AiSetupConfigRemove(const AiSetupConfigRequest* request) {
  if (!versionOk(request)) return fail(L"接口版本不匹配");
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return fail(L"缺少主程序路径");

  // `--uninstall` 是静默的：不开窗、不弹框，清完就退出。
  // 必须等它结束——卸载器紧接着要删文件（包括这个 exe）。
  const int code = runAndWait(quote(exe) + L" --uninstall");
  if (code < 0) return fail(L"无法执行 " + exe + L" --uninstall");
  if (code != 0) return fail(L"卸载清理失败（退出码 " + std::to_wstring(code) + L"）");
  return ok();
}

AISETUP_CONFIG_API int AiSetupConfigIsReady(const AiSetupConfigRequest* request) {
  // 「就绪」= 主程序存在。注册表项是否齐全由主程序下次启动时自愈，
  // 在这里逐项查注册表等于把 shellsetup.py 的规则抄第二遍。
  if (!versionOk(request)) return -1;
  const std::wstring exe = hostExe(request);
  if (exe.empty()) return -1;
  const DWORD attributes = GetFileAttributesW(exe.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) return 0;
  return 1;
}

AISETUP_CONFIG_API int AiSetupConfigVersion(void) {
  return AISETUP_CONFIG_API_VERSION;
}

}  // extern "C"
