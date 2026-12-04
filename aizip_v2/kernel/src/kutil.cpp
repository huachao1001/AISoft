// 路径、文本、文件、目录的最小实现。
//
// 与 AiZip 的 util.cpp 同源，去掉一切与界面有关的项（设置持久化、体积
// 格式化、Crc 格式化）：内核只做压缩，不该拖进界面层的概念。
#include "kutil.h"

#include <windows.h>

#include <algorithm>

namespace kutil {
namespace {

std::wstring LowerAscii(const std::wstring& text) {
  std::wstring out = text;
  for (auto& c : out) {
    if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
  }
  return out;
}

// FILETIME（1601 起、100ns）→ Unix 纪元毫秒。
int64_t FileTimeToUnixMillis(const FILETIME& ft) {
  ULARGE_INTEGER value{};
  value.LowPart = ft.dwLowDateTime;
  value.HighPart = ft.dwHighDateTime;
  constexpr uint64_t kEpochDiff = 116444736000000000ULL;
  if (value.QuadPart <= kEpochDiff) return 0;
  return static_cast<int64_t>((value.QuadPart - kEpochDiff) / 10000ULL);
}

// 包内路径统一用 '/'：7-Zip 各格式都按它分隔，用 '\\' 会让同一个目录在包里
// 出现两个名字（src/ 与 src\sub/），解出时又要额外做一次归一。
std::wstring ArchivePath(const std::wstring& dir, const std::wstring& name) {
  return dir.empty() ? name : dir + L"/" + name;
}

void CollectRecursive(const std::wstring& baseDir, const std::wstring& rel,
                      std::vector<SourceItem>& out) {
  WIN32_FIND_DATAW data;
  const std::wstring pattern = baseDir + L"\\*";
  HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return;

  do {
    const std::wstring name = data.cFileName;
    if (name == L"." || name == L"..") continue;

    SourceItem item;
    item.fullPath = baseDir + L"\\" + name;
    item.relPath = ArchivePath(rel, name);
    item.isDir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    item.attributes = data.dwFileAttributes;
    item.modifiedMillis = FileTimeToUnixMillis(data.ftLastWriteTime);
    item.size = item.isDir ? 0
                           : (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                                 data.nFileSizeLow;
    out.push_back(item);
    if (item.isDir) CollectRecursive(item.fullPath, item.relPath, out);
  } while (::FindNextFileW(find, &data));

  ::FindClose(find);
}

}  // namespace

std::wstring BaseName(const std::wstring& path) {
  // 兼容包内路径的 '/' 分隔。
  const size_t sep = path.find_last_of(L"\\/");
  std::wstring name = (sep == std::wstring::npos) ? path : path.substr(sep + 1);
  while (!name.empty() && (name.back() == L'\\' || name.back() == L'/')) name.pop_back();
  return name;
}

std::wstring DirName(const std::wstring& path) {
  const size_t sep = path.find_last_of(L"\\/");
  if (sep == std::wstring::npos) return L"";
  if (sep == 2 && path[1] == L':') return path.substr(0, 3);
  return path.substr(0, sep);
}

std::wstring FileExtension(const std::wstring& path) {
  const size_t dot = path.find_last_of(L'.');
  const size_t sep = path.find_last_of(L"\\/");
  if (dot == std::wstring::npos) return L"";
  if (sep != std::wstring::npos && dot < sep) return L"";
  return LowerAscii(path.substr(dot));
}

std::wstring FileStem(const std::wstring& path) {
  const std::wstring base = BaseName(path);
  const size_t dot = base.find_last_of(L'.');
  return (dot == std::wstring::npos) ? base : base.substr(0, dot);
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  std::wstring out = a;
  if (out.back() != L'\\' && out.back() != L'/') out.push_back(L'\\');
  size_t i = 0;
  while (i < b.size() && (b[i] == L'\\' || b[i] == L'/')) ++i;
  out.append(b.substr(i));
  return out;
}

bool PathExists(const std::wstring& path) {
  return ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool IsDirectory(const std::wstring& path) {
  const DWORD attr = ::GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool EnsureDirectory(const std::wstring& path) {
  if (path.empty()) return false;
  if (IsDirectory(path)) return true;
  // 逐级创建：一层一层建，遇到已存在的段就跳过。
  std::wstring acc;
  for (size_t i = 0; i < path.size(); ++i) {
    acc.push_back(path[i]);
    const bool atSeparator = (path[i] == L'\\' || path[i] == L'/');
    const bool atDriveColon = (i == 1 && path[1] == L':');
    if (atSeparator || atDriveColon || i + 1 == path.size()) {
      if (!acc.empty() && !IsDirectory(acc)) ::CreateDirectoryW(acc.c_str(), nullptr);
    }
  }
  return IsDirectory(path);
}

bool PathEqualsNoCase(const std::wstring& a, const std::wstring& b) {
  return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

uint64_t FileSize(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
  return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

bool DeleteFile(const std::wstring& path) {
  if (::DeleteFileW(path.c_str())) return true;
  // 只读文件要先去掉属性再删——压缩失败时清理产物会撞上这一条。
  const DWORD attr = ::GetFileAttributesW(path.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) return true;
  ::SetFileAttributesW(path.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
  return ::DeleteFileW(path.c_str()) != 0;
}

std::string ToUtf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) return {};
  std::string out(static_cast<size_t>(size - 1), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
  return out;
}

std::wstring FromUtf8(const std::string& text) {
  if (text.empty()) return {};
  const int size = ::MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  if (size <= 1) return {};
  std::wstring out(static_cast<size_t>(size - 1), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
  return out;
}

void CollectSources(const std::vector<std::wstring>& paths, std::vector<SourceItem>& out) {
  for (const std::wstring& p : paths) {
    if (!PathExists(p)) continue;

    SourceItem root;
    root.fullPath = p;
    root.relPath = BaseName(p);

    // 一次属性查询取齐目录标记、大小与时间：两次查询之间文件可能被改，
    // 而大小与时间必须来自同一份快照（导出时按它们判断「改没改」）。
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!::GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &data)) continue;
    root.isDir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    root.attributes = data.dwFileAttributes;
    root.modifiedMillis = FileTimeToUnixMillis(data.ftLastWriteTime);
    if (!root.isDir) {
      root.size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    }
    out.push_back(root);
    if (root.isDir) CollectRecursive(p, root.relPath, out);
  }
}

int64_t NowUnixMillis() {
  FILETIME ft;
  ::GetSystemTimeAsFileTime(&ft);
  return FileTimeToUnixMillis(ft);
}

int64_t ModifiedMillis(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
  return FileTimeToUnixMillis(data.ftLastWriteTime);
}

}  // namespace kutil
