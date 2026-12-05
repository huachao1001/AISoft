// 内核内部通用工具：路径、文本、文件、目录。
//
// ── 为什么不用 AiUI 的那一份 ──
//
// DLL 里不能依赖 UI 配置或窗口层的能力：这里只做「文件系统 + 字符串」，
// 一个 API 都不碰窗口。与 AiZip 原版的 util 同源，去掉设置持久化与体积
// 格式化——那些只服务界面，不该编进内核。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kutil {

// ── 路径 ──
std::wstring BaseName(const std::wstring& path);
std::wstring DirName(const std::wstring& path);
std::wstring FileExtension(const std::wstring& path);  // 含点，小写
std::wstring FileStem(const std::wstring& path);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring AbsolutePath(const std::wstring& path);
bool PathExists(const std::wstring& path);
bool IsDirectory(const std::wstring& path);
bool EnsureDirectory(const std::wstring& path);
bool PathEqualsNoCase(const std::wstring& a, const std::wstring& b);

uint64_t FileSize(const std::wstring& path);
bool DeleteFile(const std::wstring& path);

// ── 编码 ──
std::string ToUtf8(const std::wstring& text);
std::wstring FromUtf8(const std::string& text);

// ── 来源收集（压缩用）──
struct SourceItem {
  std::wstring fullPath;
  std::wstring relPath;
  uint64_t size = 0;
  int64_t modifiedMillis = 0;  // Unix 纪元毫秒；0 = 未知
  uint32_t attributes = 0;
  bool isDir = false;
};
// 递归收集；relPath 是「源根名/子路径」，与资源管理器里压缩一个文件夹
// 得到的包内结构一致。
void CollectSources(const std::vector<std::wstring>& paths,
                    std::vector<SourceItem>& out);

// ── 时间 ──
int64_t NowUnixMillis();
int64_t ModifiedMillis(const std::wstring& path);

}  // namespace kutil
