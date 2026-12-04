// 安装状态：卸载项与安装范围。
//
// ── 状态一律放卸载项，不往安装目录写文件 ──
//
//   | 安装范围      | 卸载项写在 HKLM 还是 HKCU 即代表范围        |
//   | 装过没、在哪  | 卸载项的 InstallLocation                   |
//
// 安装目录因此只有应用自己的文件加一个 uninstall.exe。
#include "aipy/setup/setup.h"

#include "internal.h"
#include "registry.h"

#include <string>

namespace aipy {
namespace setup {
namespace {

// 卸载项在注册表里的相对路径。键名用显示名：同一程序只该有一个入口。
std::string uninstallKeyOf(const std::string& displayName) {
  return "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + displayName;
}

}  // namespace

std::string registerUninstallEntry(const std::string& displayName,
                                   const std::string& version,
                                   const std::string& publisher,
                                   const std::string& installDir,
                                   const std::string& uninstallCommand,
                                   const std::string& uninstallArgs, bool allUsers) {
  if (displayName.empty() || uninstallCommand.empty()) return "卸载项描述不完整";

  const std::string key = uninstallKeyOf(displayName);

  // 忽略的键会让条目变成「应用与功能」里点不动的僵尸项，所以都写。
  if (!reg::setString(allUsers, key, "DisplayName", displayName)) {
    return "无法登记卸载项名称";
  }
  if (!version.empty() && !reg::setString(allUsers, key, "DisplayVersion", version)) {
    return "无法登记卸载项版本";
  }
  if (!publisher.empty() && !reg::setString(allUsers, key, "Publisher", publisher)) {
    return "无法登记卸载项发布者";
  }
  if (!installDir.empty() && !reg::setString(allUsers, key, "InstallLocation", installDir)) {
    return "无法登记卸载项安装位置";
  }
  if (!reg::setString(allUsers, key, "UninstallString",
                      "\"" + uninstallCommand + "\" " + uninstallArgs)) {
    return "无法登记卸载命令";
  }
  if (!reg::setString(allUsers, key, "DisplayIcon", uninstallCommand + ",0")) {
    return "无法登记卸载项图标";
  }
  return {};
}

std::string unregisterUninstallEntry(const std::string& displayName, bool allUsers) {
  (void)allUsers;
  if (displayName.empty()) return {};
  // 两个根键都删：这台机器上 HKLM 与 HKCU 可能各留过一条，只清一边会让
  // 另一条永远留在「应用与功能」里。
  const std::string key = uninstallKeyOf(displayName);
  reg::deleteTree(true, key);
  reg::deleteTree(false, key);
  return {};
}

InstalledInfo queryInstalled(const std::string& displayName, bool preferredAllUsers) {
  InstalledInfo info;
  if (displayName.empty()) return info;

  // 先查请求的范围，再查另一边：两边都装时优先报请求的那一边。
  const bool order[2] = {preferredAllUsers, !preferredAllUsers};
  for (const bool allUsers : order) {
    const std::string location =
        reg::getString(allUsers, uninstallKeyOf(displayName), "InstallLocation");
    // InstallLocation 是判断「装过没」的依据：只有安装器写它。
    if (location.empty()) continue;
    // 目录已经不在了就不算装过：用户手工删了目录就该能重装。
    if (!detail::isDirectory(location)) continue;
    info.found = true;
    info.dir = location;
    info.allUsers = allUsers;
    return info;
  }
  return info;
}

bool readInstalledScope(const std::string& displayName, const std::string& installDir,
                        bool fallbackAllUsers) {
  if (!displayName.empty()) {
    const bool order[2] = {fallbackAllUsers, !fallbackAllUsers};
    for (const bool allUsers : order) {
      const std::string location =
          reg::getString(allUsers, uninstallKeyOf(displayName), "InstallLocation");
      if (location.empty()) continue;
      // 有多个安装时只认目录对得上的那条。
      if (!installDir.empty() && !detail::samePath(location, installDir)) continue;
      return allUsers;
    }
  }
  return fallbackAllUsers;
}

}  // namespace setup
}  // namespace aipy
