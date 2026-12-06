// 配置模块：按 AiInstaller/config_abi.h 的标准 ABI 调用应用的配置 dll。
//
// ── 为什么必须在 C++ 里做 ──
//
// `AiSetupConfigApply` 返回的是**结构体**（code + message 指针），
// `AiSetupConfigRemove` 也是。`os.dll.call` 只能拿整数/字符串返回值，拼不出
// 这种形状；把结构体布局摊成两次调用又会把「哪个字段在哪个偏移」写进脚本。
// 所以这一层留在库侧，脚本只拿到一句可读的失败原因。
//
// ── 每次调用重新加载 ──
//
// 这些调用只发生在安装、修复与卸载，频率极低；缓存句柄反而要在整个程序生命
// 期里持有 dll，升级时会锁住文件（旧实现踩过）。
#include "aipy/setup/setup.h"

#include "internal.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>

#include <cstdint>
#endif

// 应用侧的头文件只有 `include/AiInstaller/config_abi.h` 一份；这里不复制一份
// 结构体定义，否则「字段加了但安装器没跟上」会变成静默的内存错位。
#if defined(_WIN32)
#include "AiInstaller/config_abi.h"
#endif

namespace aipy {
namespace setup {
namespace {

#if defined(_WIN32)

using ApplyFn = AiSetupConfigResult (*)(const AiSetupConfigRequest*);
using RemoveFn = AiSetupConfigResult (*)(const AiSetupConfigRequest*);
using ReadyFn = int (*)(const AiSetupConfigRequest*);
using VersionFn = int (*)(void);

// 一次加载的会话：构造时装，析构时卸。
class Session {
 public:
  Session(const std::string& installDir, const std::string& moduleName)
      : installDir_(detail::toWide(installDir)) {
    const std::string path = detail::joinPath(installDir, moduleName);
    module_ = ::LoadLibraryW(detail::toWide(path).c_str());
    if (module_ == nullptr) {
      error_ = "配置模块加载失败：" + moduleName +
               "（错误 " + std::to_string(::GetLastError()) + "）";
      return;
    }

    apply_ = reinterpret_cast<ApplyFn>(::GetProcAddress(module_, "AiSetupConfigApply"));
    remove_ = reinterpret_cast<RemoveFn>(::GetProcAddress(module_, "AiSetupConfigRemove"));
    ready_ = reinterpret_cast<ReadyFn>(::GetProcAddress(module_, "AiSetupConfigIsReady"));
    version_ = reinterpret_cast<VersionFn>(::GetProcAddress(module_, "AiSetupConfigVersion"));

    if (apply_ == nullptr || remove_ == nullptr || ready_ == nullptr ||
        version_ == nullptr) {
      error_ = "配置模块缺少标准导出：" + moduleName;
      return;
    }
    // 版本不符时宁可不用：语义已经变了，按旧理解调用可能写坏注册表。
    if (version_() != AISETUP_CONFIG_API_VERSION) {
      error_ = "配置模块接口版本不匹配：" + moduleName;
    }
  }

  ~Session() {
    if (module_ != nullptr) ::FreeLibrary(module_);
  }

  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  bool usable() const { return error_.empty(); }
  const std::string& error() const { return error_; }

  AiSetupConfigResult apply(const std::wstring& hostExe, bool allUsers,
                            bool inlineRun) {
    const AiSetupConfigRequest request = makeRequest(hostExe, allUsers, inlineRun);
    return apply_(&request);
  }
  AiSetupConfigResult remove(const std::wstring& hostExe, bool allUsers) {
    const AiSetupConfigRequest request = makeRequest(hostExe, allUsers, false);
    return remove_(&request);
  }
  int ready(const std::wstring& hostExe, bool allUsers) {
    const AiSetupConfigRequest request = makeRequest(hostExe, allUsers, false);
    return ready_(&request);
  }

 private:
  // 指针都指向本对象的成员，调用期间一直有效。
  AiSetupConfigRequest makeRequest(const std::wstring& hostExe, bool allUsers,
                                   bool inlineRun) {
    AiSetupConfigRequest request{};
    request.apiVersion = AISETUP_CONFIG_API_VERSION;
    request.installDir = installDir_.c_str();
    request.hostExePath = hostExe.c_str();
    request.flags = inlineRun ? AISETUP_CONFIG_INLINE : AISETUP_CONFIG_ALL;
    request.allUsers = allUsers ? 1 : 0;
    return request;
  }

  std::wstring installDir_;
  std::string error_;
  HMODULE module_ = nullptr;
  ApplyFn apply_ = nullptr;
  RemoveFn remove_ = nullptr;
  ReadyFn ready_ = nullptr;
  VersionFn version_ = nullptr;
};

std::string resultText(const AiSetupConfigResult& result) {
  if (result.code == 0) return {};
  return detail::toUtf8(result.message != nullptr ? result.message
                                                 : L"配置模块返回失败");
}

// 三个入口共用一段「加载 → 检查 → 调用」，差别只在最后一步。
// 返回值：空串表示成功，非空是可读原因。
template <typename Call>
std::string runConfig(const std::string& installDir, const std::string& moduleName,
                      bool keepGoingOnLoadFailure, Call call) {
  if (moduleName.empty()) return {};  // 没有配置模块是合法状态
  Session session(installDir, moduleName);
  if (!session.usable()) {
    // 卸载时模块缺失/损坏不算失败：文件正被别的进程占用（资源管理器常驻
    // 加载配置 dll）很常见，硬拦会把文件也一起留在盘上。但原因要交出去，
    // 否则用户看到「卸载了但菜单还在」而没有任何提示。
    return keepGoingOnLoadFailure ? std::string() : session.error();
  }
  return resultText(call(session));
}

#endif

}  // namespace

std::string applyConfig(const std::string& installDir, const std::string& hostExe,
                        const std::string& moduleName, bool allUsers,
                        bool inlineRun) {
#if defined(_WIN32)
  const std::wstring host = detail::toWide(hostExe);
  return runConfig(installDir, moduleName, false,
                   [&](Session& session) {
                     return session.apply(host, allUsers, inlineRun);
                   });
#else
  (void)installDir; (void)hostExe; (void)moduleName; (void)allUsers;
  (void)inlineRun;
  return {};
#endif
}

std::string removeConfig(const std::string& installDir, const std::string& hostExe,
                         const std::string& moduleName, bool allUsers) {
#if defined(_WIN32)
  const std::wstring host = detail::toWide(hostExe);
  return runConfig(installDir, moduleName, true,
                   [&](Session& session) { return session.remove(host, allUsers); });
#else
  (void)installDir; (void)hostExe; (void)moduleName; (void)allUsers;
  return {};
#endif
}

bool queryConfig(const std::string& installDir, const std::string& hostExe,
                 const std::string& moduleName, bool allUsers) {
#if defined(_WIN32)
  if (moduleName.empty()) return true;
  Session session(installDir, moduleName);
  if (!session.usable()) return false;
  return session.ready(detail::toWide(hostExe), allUsers) == 1;
#else
  (void)installDir; (void)hostExe; (void)moduleName; (void)allUsers;
  return false;
#endif
}

}  // namespace setup
}  // namespace aipy
