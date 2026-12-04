// `os.filedialog.folder(title, start_dir)` —— 选一个目录。
//
// 返回：一串路径；取消时是 None。
//
// ── 为什么用 `GetOpenFileNameW` 而不是 `SHBrowseForFolder` ──
//
// 后者是 Win95 时代的选择框：一棵树、点一下只选中不进去、外观与现在的资源
// 管理器完全不同。`GetOpenFileNameW` 从 Vista 起支持「选文件夹」模式，用的
// 是同一个系统对话框，外观与「打开文件」一致，用户不需要学第二套操作。
//
// 代价是那个 flag 没有公开的宏名（SDK 只在文档里写成 `OFN_PICKFOLDERS`,
// 值 0x00200000），所以这里直接写字面量并加注释——写一个自造的宏名会让读
// 代码的人以为 SDK 里有它。
#include "filedialog.h"

#include <string>
#include <vector>

namespace {

aipy::Value folderImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value();
#if defined(_WIN32)
  const std::wstring title = aipy::filedialog::toWide(args[0].toString());
  const std::wstring startDir = aipy::filedialog::toWide(args[1].toString());

  std::vector<wchar_t> buffer(aipy::filedialog::kPathBufferChars, L'\0');
  OPENFILENAMEW ofn{};
  aipy::filedialog::fillCommon(&ofn, title, startDir);
  ofn.lpstrFile = buffer.data();
  ofn.nMaxFile = aipy::filedialog::kPathBufferChars;
  // 0x00200000 = OFN_PICKFOLDERS（见文件头）。
  ofn.Flags |= 0x00200000 | OFN_PATHMUSTEXIST;

  if (!GetOpenFileNameW(&ofn)) return aipy::Value();

  std::string path = aipy::filedialog::toUtf8(buffer.data());
  if (path.empty()) return aipy::Value();
  // 选目录时系统返回的末尾可能带分隔符。留着它，脚本再 `os.path.join`
  // 一次就会得到 `C:\a\\b`——虽然能打开，但显示出来是错的。
  while (path.size() > 0 && (path[path.size() - 1] == '\\' ||
                             path[path.size() - 1] == '/')) {
    path.resize(path.size() - 1);
  }
  return aipy::Value(path);
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", folder, folderImpl);
