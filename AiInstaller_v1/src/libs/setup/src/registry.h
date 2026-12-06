// 注册表：卸载项与 InstallCreatedDirs。
//
// ── 为什么不复用 aipy::winreg ──
//
// 那一层刻意只写 `HKCU\Software\Classes`（文件关联、右键菜单都是「谁装谁用」），
// 而安装器要按用户选的范围写 HKLM 或 HKCU 的 Uninstall 键。根键是可变的，
// 与 winreg 的定位不同，硬套会让那一层长出「可写 HKLM」的模式，而它本来
// 就不该有。
//
// ── 为什么 InstallCreatedDirs 用 REG_MULTI_SZ ──
//
// 路径本身可以含逗号、分号、竖线，任何自造分隔符都会在某个用户的路径上撞车。
#pragma once

#include <string>
#include <vector>

namespace aipy {
namespace setup {
namespace reg {

// 写字符串值（REG_SZ）。regPath 是相对根键的路径，name 空串写默认值。
bool setString(bool allUsers, const std::string& regPath, const std::string& name,
               const std::string& value);

// 读字符串值。不存在或类型不对返回空串。
std::string getString(bool allUsers, const std::string& regPath,
                      const std::string& name);

// 写多字符串（REG_MULTI_SZ）。
bool setMultiString(bool allUsers, const std::string& regPath,
                    const std::string& name, const std::vector<std::string>& values);

std::vector<std::string> getMultiString(bool allUsers, const std::string& regPath,
                                        const std::string& name);

// 递归删除整键（含键自己）。幂等。
void deleteTree(bool allUsers, const std::string& regPath);

// 通知外壳「文件关联变了」，让它丢掉缓存。
void notifyShellChanged();

}  // namespace reg
}  // namespace setup
}  // namespace aipy
