// 路径存在性、错误描述、换行归一，以及两个编码转换器。
//
// 唯一的例外是 `toNativeUtf8(const wchar_t*)`——它在 paths.h 里 `inline`，
// 因为它是 `os.listdir` 的逐项热路径。见 paths.h 头部与那里的注释。
#include "aipy/fsutil.h"

#include <cerrno>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif

namespace aipy {
namespace fsutil {

// ── 编码转换 ──

#if defined(_WIN32)

NativePath toNativePath(const std::string& utf8) {
  if (utf8.empty()) return NativePath();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                         static_cast<int>(utf8.size()),
                                         nullptr, 0);
  if (needed <= 0) return NativePath();
  NativePath wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &wide[0], needed);
  return wide;
}

std::string toNativeUtf8(const NativePath& native) {
  // 与指针版分开写，不转发：这里长度已知，用显式长度才不会把值中间的
  // `\0` 当成结尾（注册表值里可能出现）。
  if (native.empty()) return std::string();
  const int needed = WideCharToMultiByte(CP_UTF8, 0, native.c_str(),
                                         static_cast<int>(native.size()),
                                         nullptr, 0, nullptr, nullptr);
  if (needed <= 0) return std::string();
  std::string narrow(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, native.c_str(),
                      static_cast<int>(native.size()), &narrow[0], needed,
                      nullptr, nullptr);
  return narrow;
}

#else

NativePath toNativePath(const std::string& utf8) { return utf8; }

std::string toNativeUtf8(const NativePath& native) { return native; }

#endif

// ── 存在性 ──

bool pathExists(const std::string& path, bool* isDirectory) {
#if defined(_WIN32)
  const NativePath wide = toNativePath(path);
  if (wide.empty()) return false;
  struct _stat64 info;
  if (_wstat64(wide.c_str(), &info) != 0) return false;
  if (isDirectory != nullptr) *isDirectory = (info.st_mode & _S_IFDIR) != 0;
  return true;
#else
  struct stat info;
  if (stat(path.c_str(), &info) != 0) return false;
  if (isDirectory != nullptr) *isDirectory = S_ISDIR(info.st_mode);
  return true;
#endif
}

// ── 错误描述 ──

std::string describeError(const std::string& path, const std::string& reason) {
  if (path.empty()) return reason;
  return path + ": " + reason;
}

std::string reasonOf(int code) {
  switch (code) {
    case ENOENT:
      return "文件或目录不存在";
    case EACCES:
      return "没有访问权限";
    case EISDIR:
      return "那是一个目录";
    case ENOTDIR:
      return "路径中有一段不是目录";
    case ENOSPC:
      return "磁盘空间不足";
    case EEXIST:
      return "已经存在";
    case EBUSY:
      return "文件被占用";
    default:
      return "错误码 " + std::to_string(code);
  }
}

// ── 绝对路径 ──

std::string currentDirectory() {
#if defined(_WIN32)
  // 先问长度再分配：`MAX_PATH` 对长路径不够，而工作目录完全可能更长。
  const DWORD needed = GetCurrentDirectoryW(0, nullptr);
  if (needed == 0) return std::string();
  std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
  const DWORD got = GetCurrentDirectoryW(needed, &buffer[0]);
  if (got == 0 || got >= needed) return std::string();
  buffer.resize(got);
  return toNativeUtf8(buffer.c_str());
#else
  char buffer[4096];
  if (getcwd(buffer, sizeof(buffer)) == nullptr) return std::string();
  return std::string(buffer);
#endif
}

std::string absolutePath(const std::string& path) {
  if (path.empty()) return currentDirectory();
#if defined(_WIN32)
  const NativePath wide = toNativePath(path);
  if (wide.empty()) return path;
  // GetFullPathNameW 按当前工作目录解析相对路径，并规范化 `.` / `..`。
  // 返回所需字符数（不含结尾 0）；先问一次再分配。
  const DWORD needed = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
  if (needed == 0) return path;
  std::vector<wchar_t> buffer(static_cast<std::size_t>(needed) + 1, L'\0');
  const DWORD written = GetFullPathNameW(wide.c_str(), needed + 1,
                                        buffer.data(), nullptr);
  if (written == 0) return path;
  return toNativeUtf8(std::wstring(buffer.data(), written));
#else
  if (!path.empty() && path[0] == '/') return path;
  char buffer[4096];
  if (realpath(path.c_str(), buffer) == nullptr) return path;
  return std::string(buffer);
#endif
}

const char* exceptionTypeOf(int code) {  switch (code) {
    case ENOENT:
      return "FileNotFoundError";
    case EACCES:
    case EPERM:
      return "PermissionError";
    case EEXIST:
      return "FileExistsError";
    case EISDIR:
      return "IsADirectoryError";
    default:
      return "OSError";
  }
}

// ── 换行 ──

std::string toPlatformNewlines(const std::string& text) {
#if defined(_WIN32)
  // 非 Windows 上是恒等变换，不必走一遍拷贝。
  std::string out;
  out.reserve(text.size() + text.size() / 16);
  for (char ch : text) {
    if (ch == '\n') out.append("\r\n");
    else out.push_back(ch);
  }
  return out;
#else
  return text;
#endif
}

std::string normalizeNewlines(const std::string& raw) {
  // 一轮扫描：`\r\n` 收成一个 `\n`，孤立的 `\r` 也收成 `\n`。
  // 先查有没有 `\r`，没有就整段复制——文本模式读大文件时这省掉一次
  // 逐字节的分支。
  if (raw.find('\r') == std::string::npos) return raw;

  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const char ch = raw[i];
    if (ch == '\r') {
      out.push_back('\n');
      // `\r\n` 里的 `\n` 已被上面这个 `\n` 代表，跳过它。
      if (i + 1 < raw.size() && raw[i + 1] == '\n') ++i;
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

}  // namespace fsutil
}  // namespace aipy
