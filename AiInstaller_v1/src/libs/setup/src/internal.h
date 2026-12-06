// `setup` 库的内部工具：宽窄字符、路径、注册表根键。
//
// 与 `aipy/fsutil.h` 分工：那一层是 fs/os/os.path 共用的「文件存在性、
// 换行、错误描述」，这里的每一条都只服务安装器（盘符、卸载项、收尾脚本），
// 所以留在本库内部、不进公共头。
#pragma once

#include <string>
#include <vector>

namespace aipy {
namespace setup {
namespace detail {

// UTF-8 ↔ UTF-16。Windows 上所有系统调用都走宽字符，中文用户名/目录不会
// 变成「文件明明在却报不存在」。
std::wstring toWide(const std::string& utf8);
std::string toUtf8(const std::wstring& wide);

// 拼路径：dir 为空返回 child；已带尾部分隔符时不重复加。
std::string joinPath(const std::string& dir, const std::string& child);
// 去掉末尾的分隔符（`C:\` 这种盘符根保留）。
std::string stripTrailingSlash(const std::string& path);
// 取父目录；没有分隔符时返回空串。
std::string parentOf(const std::string& path);

// 路径是否相等（Windows 上大小写不敏感、分隔符可混用）。
bool samePath(const std::string& a, const std::string& b);

// 目录存在且是目录。
bool isDirectory(const std::string& path);
// 递归创建目录。
bool ensureDirectoryTree(const std::string& dir);

// 读整个文件（小文件用：清单、图标）。失败返回 false。
bool readWholeFile(const std::string& path, std::vector<unsigned char>& out);
bool writeWholeFile(const std::string& path, const std::vector<unsigned char>& data);

// 文件字节数；不存在返回 -1。
long long fileSize(const std::string& path);

// 当前 exe 的完整路径（GetModuleFileNameW，不依赖 argv[0]）。
std::string selfExecutablePath();

// 注册表根键名（"HKLM" / "HKCU"）。命令占位符 `${root}` 用的就是它。
const char* rootKeyName(bool allUsers);

}  // namespace detail
}  // namespace setup
}  // namespace aipy
