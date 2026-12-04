// `os.filedialog` 的内部共用层：对话框参数的构造与路径转换。
//
// 四个函数里前三个都要拼 `OPENFILENAMEW`，那一段（过滤器表、缓冲区、标题、
// 初值目录）抄四遍就会有一份改漏。它不属于任何单个函数，但也不是脚本可见
// 的能力，所以放头文件、只在本库内部包含。
//
// ── 为什么这些 inline 全写在头里 ──
//
// 本库的四个导出函数各占一个 `.cpp`，它们都要用这几个工具。写成 `.cpp` 就
// 是跨 obj 调用（本项目关 `/GL`，实测每个调用点多一档开销），而这里的函数
// 全是十几行的薄封装——跨 obj 没有任何收益，只是让「哪个函数在哪个 obj」
// 多一层要维护的东西。
#pragma once

#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <commdlg.h>
#endif

namespace aipy {
namespace filedialog {

// 本库只实现 Windows 外壳能力。别的平台上四个函数返回空值而不是链接失败
// ——`system.pylib` 是跨平台归档，某个模块只在一个平台有效时，另外两个
// 平台的构建不该因此挂掉。
#if defined(_WIN32)

// `GetOpenFileNameW` 直接把结果写进调用方给的缓冲区。32768 个宽字符约
// 128 KB：`MAX_PATH` 不是现代 Windows 的上限（长路径可到 32767），而
// `OPENFILENAME` 不支持「不够就再来一次」，缓冲区不足时只返回
// `FNERR_BUFFERTOOSMALL`。那条分支几乎不可能被测到，一次给够最省事。
constexpr DWORD kPathBufferChars = 32768;

inline std::wstring toWide(const std::string& text) {
  return aipy::fsutil::toNativePath(text);
}

inline std::string toUtf8(const wchar_t* text) {
  return aipy::fsutil::toNativeUtf8(text);
}

// ── 过滤器表：`["名称", "模式", "名称", "模式", ...]` ──
//
// `GetOpenFileNameW` 要的是「双 NULL 结尾的宽字符串序列」，每两项一组。
// 元素个数是奇数时最后那个名字没有配对的模式，直接丢掉：留着的话 Windows
// 会把下一个名字当模式用，下拉框里出现两个字面量拼在一起的怪东西。
//
// 为什么不用 `"文本文件|*.txt"` 这种分隔串：本语言没有 `%` 格式化、也没有
// 反转义，而路径里本来就可能出现 `|`——定好的转义规则脚本侧无法表达。
inline std::wstring buildFilterString(const aipy::Value& filters) {
  std::wstring out;
  if (filters.isList()) {
    const aipy::Value::List& items = filters.asList();
    const std::size_t pairs = items.size() / 2;
    for (std::size_t i = 0; i < pairs; ++i) {
      const std::string label = items[i * 2].toString();
      const std::string pattern = items[i * 2 + 1].toString();
      if (label.empty() && pattern.empty()) continue;
      out += toWide(label);
      out.push_back(L'\0');
      out += toWide(pattern);
      out.push_back(L'\0');
    }
  }
  if (out.empty()) {
    // 一个类型都没有时下拉框是空的，用户会以为对话框坏了。补一个「所有
    // 文件」，与系统默认一致。
    out += L"所有文件";
    out.push_back(L'\0');
    out += L"*.*";
    out.push_back(L'\0');
  }
  // 双 NULL 结尾：上面每个字符串已带一个，这里补最后一个。
  out.push_back(L'\0');
  return out;
}

// 三个对话框中共同的几项：所有者窗口、标题、初值目录、退出时不改当前目录。
//
// `lpstrInitialDir` 只有在「这个进程还没选过目录」时生效，之后系统会顺着
// 用户上一次的操作走——这正是想要的：第一次给默认值，之后尊重用户。
inline void fillCommon(OPENFILENAMEW* ofn, const std::wstring& title,
                       const std::wstring& startDir) {
  ofn->lStructSize = sizeof(OPENFILENAMEW);
  ofn->hwndOwner = GetActiveWindow();
  ofn->lpstrTitle = title.empty() ? nullptr : title.c_str();
  ofn->lpstrInitialDir = startDir.empty() ? nullptr : startDir.c_str();
  // `OFN_NOCHANGEDIR`：不加时对话框会顺手把本进程的当前目录改成用户选的
  // 那个——脚本之后再写相对路径就落在别的地方了。
  ofn->Flags = OFN_EXPLORER | OFN_NOCHANGEDIR;
}

// 多选时 `GetOpenFileNameW` 写的是「目录 \0 文件名 \0 ... \0 \0」。
//
// 只选一项时它写的是**完整路径**、没有目录那一段，所以长度 1 直接就是答案；
// 长度大于 1 时第一个字段是目录，其余是文件名。
inline aipy::Value multiResult(const wchar_t* buffer) {
  std::vector<std::string> fields;
  const wchar_t* cursor = buffer;
  while (*cursor != L'\0') {
    const std::string item = toUtf8(cursor);
    if (!item.empty()) fields.push_back(item);
    cursor += wcslen(cursor) + 1;
  }
  if (fields.empty()) return aipy::Value();
  if (fields.size() == 1) {
    return aipy::Value::list(aipy::Value::List{fields[0]});
  }
  const std::string directory = fields[0];
  aipy::Value::List items;
  items.reserve(fields.size() - 1);
  for (std::size_t i = 1; i < fields.size(); ++i) {
    items.push_back(aipy::Value(directory + "\\" + fields[i]));
  }
  return aipy::Value::list(std::move(items));
}

// 单个路径的对话框结果：空串（用户取消）返回 None。
//
// 取消不报错：它不是异常，写成错误会让每个调用点都要判一次「这是取消还是
// 真出错」，而这两者对脚本的处理是一样的——都是「没选」。
inline aipy::Value singleResult(const wchar_t* buffer) {
  const std::string path = toUtf8(buffer);
  if (path.empty()) return aipy::Value();
  return aipy::Value(path);
}

#endif  // _WIN32

}  // namespace filedialog
}  // namespace aipy
