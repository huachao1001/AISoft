// `setup` pylib：通用安装器需要的系统能力。
//
// ── 这个库只做脚本做不到的事 ──
//
// 读写文件用 `fs`/`os`，界面用 `ui`，线程用 `threading`。这里剩下的是必须
// 走 Win32 的那几件：拆安装包、解压、登记卸载项、建快捷方式、提权、跑命令、
// 调配置 dll。**编排留在脚本里**——读脚本就能看出装的时候先干什么。
#pragma once

#include <string>
#include <vector>

namespace aipy {
namespace setup {

// ── 进程 ──

// 当前 exe 的完整路径（走 GetModuleFileNameW，不依赖 argv[0]）。
std::string selfPath();
bool isElevated();

// ── 安装包 ──

// 清单原文。没打包返回空串。
std::string packageManifest();

// 包内文件表（相对路径，按清单顺序）。没打包返回空表。
std::vector<std::string> packageFiles();

// 包内某个文件解压后的字节数；不在包里返回 -1。
long long packageFileSize(const std::string& relativePath);

// 解一个包内文件到 targetPath（父目录自动建）。返回空串表示成功。
std::string packageExtract(const std::string& relativePath,
                           const std::string& targetPath);

// 包里有没有待安装的文件。卸载副本是「本体 + 清单、载荷为空」的合法包。
bool packageHasPayload();

// 把安装器本体（去掉清单与压缩块）复制到 targetPath，用作 uninstall.exe。
std::string copySelfTo(const std::string& targetPath);

// 把清单写进一个已存在的 AiPy 产物，使其成为卸载副本（载荷为空）。
std::string embedManifestIn(const std::string& exePath,
                            const std::string& manifestText);

// ── 卸载项 ──

// 登记卸载项。返回空串表示成功。
std::string registerUninstallEntry(const std::string& displayName,
                                   const std::string& version,
                                   const std::string& publisher,
                                   const std::string& installDir,
                                   const std::string& uninstallCommand,
                                   const std::string& uninstallArgs, bool allUsers);
std::string unregisterUninstallEntry(const std::string& displayName, bool allUsers);

// 已装过吗（卸载项的 InstallLocation 指向的目录仍然存在才算）。
struct InstalledInfo {
  bool found = false;
  std::string dir;
  bool allUsers = false;
};
InstalledInfo queryInstalled(const std::string& displayName, bool preferredAllUsers);

// 某条卸载项登记的范围。查不到时返回 fallback。
bool readInstalledScope(const std::string& displayName, const std::string& installDir,
                        bool fallbackAllUsers);

// ── 快捷方式 ──

std::string createShortcut(const std::string& targetDir, const std::string& exeName,
                           const std::string& displayName, bool allUsers);
std::string removeShortcut(const std::string& displayName, bool allUsers);

// ── 提权 ──

// 以管理员身份重启自己并带上 extraArgs。true 表示已拉起新进程，调用方应退出。
bool relaunchElevated(const std::string& extraArgs);

// ── 选盘 ──

struct Volume {
  std::string root;  // "D:\\"
  bool system = false;
  unsigned long long freeBytes = 0;
};
std::vector<Volume> listVolumes();
bool volumeWritable(const std::string& root);
// 优先非系统盘且可写；没有才退系统盘。
std::string pickVolume();
std::string joinInstallDir(const std::string& volumeRoot, const std::string& subdir);
std::string defaultInstallDir(const std::string& subdir);

// 目标路径上哪几级目录现在还不存在（由内到外）。
std::vector<std::string> missingDirectories(const std::string& dir);

// ── 命令 ──

// 等命令返回，给出退出码。裸文件名按 PATH 解析。
int runAndWait(const std::string& exePath, const std::string& args,
               const std::string& workDir);
bool launchDetached(const std::string& exePath, const std::string& args,
                    const std::string& workDir);

// ── 目录与收尾 ──

// 删一个空目录；非空返回 false（不递归）。
bool removeEmptyDirectory(const std::string& dir);

bool deleteFileOnReboot(const std::string& path);
bool replaceFileOnReboot(const std::string& staged, const std::string& target);

// 写一个 .cmd，在本进程退出后删掉 uninstall.exe，再按 createdDirs 收回空目录。
bool scheduleSelfCleanup(const std::string& installDir,
                         const std::vector<std::string>& createdDirs);

// ── 配置模块（config_abi.h 的标准 ABI）──

// `inlineRun` 为真时把 AISETUP_CONFIG_INLINE 传给模块：要求它在安装器进程内
// 直接完成，不要另起一个 GUI 进程。静态安装走这条——没人能关掉那个窗口。
std::string applyConfig(const std::string& installDir, const std::string& hostExe,
                        const std::string& moduleName, bool allUsers,
                        bool inlineRun);
std::string removeConfig(const std::string& installDir, const std::string& hostExe,
                         const std::string& moduleName, bool allUsers);

// ── 对话框 ──

void showMessage(const std::string& title, const std::string& message, bool error);

// 结束进程：`message` 非空时写到 stderr，然后以 `code` 退出。
//
// 静默模式必须走这条路而不是消息框：模态框要等一个永远不会来的点击，部署
// 脚本会**无限期挂住**（进程还活着，连超时都不触发）。退出码才是唯一的信号。
[[noreturn]] void exitProcess(int code, const std::string& message);

}  // namespace setup
}  // namespace aipy
