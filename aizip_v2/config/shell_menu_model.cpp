// 右键菜单内容：选中了什么 → 显示哪些项。
//
// ── 为什么必须有这个文件 ──
// 注册表静态动词的文字在注册那一刻就定死了，做不出「解压到 "a"」这种按
// 实际文件名算出来的文案。原版 AiZip 靠进程内的 IContextMenu 组件做到，
// 这里照同一条路：本文件被编进 COM 组件（见 CMakeLists.txt 的
// aiui_add_shell_menu_dll），资源管理器每次弹菜单都会调它。
//
// 它跑在资源管理器进程里，所以只能做纯字符串计算：不碰注册表、不读配置、
// 不链接压缩内核、不分配长期资源。
//
// ── 规则与原版一字不差 ──
// 与 AiZip/src/app/shell_menu_model.cpp 同一份逻辑、同一批文案。改一处必须
// 同步另一处，否则「原版怎么显示、新版怎么显示」会分叉。
#include <string>
#include <vector>

namespace AiUI {

struct ShellSelectionItem {
  std::wstring path;
  bool isDirectory = false;
};

struct ShellMenuItem {
  std::wstring label;
  std::wstring arguments;
  bool separatorAfter = false;
};

struct ShellMenuResult {
  std::vector<ShellMenuItem> items;
};

}  // namespace AiUI

namespace {

// 与 arc::Archive::IsArchiveFile 保持同一张表；改一处必须同步另一处。
// 组件里不能链接压缩内核，所以只能各自持有一份。
constexpr const wchar_t* kArchiveExts[] = {
    L".zip",  L".7z",   L".rar", L".tar", L".gz",  L".tgz", L".bz2", L".tbz2",
    L".xz",   L".txz",  L".cab", L".iso", L".wim", L".img", L".jar", L".apk",
    L".aar",  L".epub", L".lzh", L".arj", L".z",   L".001",
};

wchar_t lower(wchar_t c) {
  return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

bool equalsNoCase(const std::wstring& a, const std::wstring& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (lower(a[i]) != lower(b[i])) return false;
  }
  return true;
}

// 擅长处理两种分隔符：磁盘路径用 '\'，压缩包内成员用 '/'
size_t lastSeparator(const std::wstring& path) { return path.find_last_of(L"\\/"); }

// 去目录，并去掉结尾分隔符
std::wstring baseName(const std::wstring& path) {
  const size_t sep = lastSeparator(path);
  std::wstring name = (sep == std::wstring::npos) ? path : path.substr(sep + 1);
  while (!name.empty() && (name.back() == L'\\' || name.back() == L'/')) name.pop_back();
  return name;
}

// 去目录去扩展名
std::wstring fileStem(const std::wstring& path) {
  const std::wstring name = baseName(path);
  const size_t dot = name.find_last_of(L'.');
  return (dot == std::wstring::npos) ? name : name.substr(0, dot);
}

std::wstring dirName(const std::wstring& path) {
  const size_t sep = lastSeparator(path);
  if (sep == std::wstring::npos) return {};
  return path.substr(0, sep);
}

// 含点的小写扩展名
std::wstring fileExtension(const std::wstring& path) {
  const std::wstring name = baseName(path);
  const size_t dot = name.find_last_of(L'.');
  if (dot == std::wstring::npos || dot == 0) return {};
  std::wstring ext = name.substr(dot);
  for (auto& c : ext) c = lower(c);
  return ext;
}

bool isArchiveName(const std::wstring& path) {
  const std::wstring ext = fileExtension(path);
  if (ext.empty()) return false;
  for (const auto* candidate : kArchiveExts) {
    if (equalsNoCase(ext, candidate)) return true;
  }
  return false;
}

// 解压目标目录名：压缩包主名（"a.tar.gz" → "a"）。
// 规则与 util::ArchiveStem 一致——组件不链接应用代码，只能各持一份。
std::wstring extractFolderName(const std::wstring& path) {
  static const wchar_t* kDoubleExts[] = {L".tar.gz", L".tar.bz2", L".tar.xz",
                                         L".tar.zst", L".tar.z"};
  const std::wstring name = baseName(path);
  std::wstring lowerName = name;
  for (auto& c : lowerName) c = lower(c);

  for (const wchar_t* ext : kDoubleExts) {
    const std::wstring suffix = ext;
    if (lowerName.size() > suffix.size() &&
        lowerName.compare(lowerName.size() - suffix.size(), suffix.size(), suffix) == 0) {
      return name.substr(0, name.size() - suffix.size());
    }
  }

  const std::wstring stem = fileStem(path);
  return stem.empty() ? L"archive" : stem;
}

// 压缩输出名：单选取主名，多选取父目录名。
// 多选用第一个文件的名字会让用户以为只压了那一个，看不出整批都进去了。
std::wstring compressTargetName(const std::vector<AiUI::ShellSelectionItem>& selection) {
  if (selection.empty()) return L"archive";

  if (selection.size() > 1) {
    const std::wstring name = baseName(dirName(selection.front().path));
    return name.empty() ? L"archive" : name;
  }

  const auto& first = selection.front();
  const std::wstring name = first.isDirectory ? baseName(first.path) : fileStem(first.path);
  return name.empty() ? L"archive" : name;
}

}  // namespace

AiUI::ShellMenuResult aiuiBuildShellMenu(const std::vector<AiUI::ShellSelectionItem>& selection) {  AiUI::ShellMenuResult result;
  if (selection.empty()) return result;

  // ── 「用爱压打开...」永远在第一项 ──
  //
  // 它不依赖后缀：用户想把任何东西交给爱压，都从这里进。不带 arguments 表示
  // 「就用这个路径启动」——压缩包就打开浏览，其它文件由 `open_path` 按内容
  // 判断、认不出来就提示「这不是压缩文件」（见 perform_pending 的分流）。
  //
  // ── 为什么它后面**不**加分隔线 ──
  // 它就是本程序的第一个动作，和下面的解压/压缩属于同一组。加了线之后它被
  // 单独隔出来，看起来像另一个程序的菜单项，用户报的就是这个。
  //
  // 多选时这一项指向第一个选中项：打开动作只对「一个文件」有明确语义。
  result.items.push_back({L"用爱压打开...", L"", false});

  bool allArchives = true;
  for (const auto& item : selection) {
    // 目录永远不算压缩包：打包一个目录才是常见诉求
    if (item.isDirectory || !isArchiveName(item.path)) allArchives = false;
  }

  // 解压只对单个压缩包有明确语义：多选时"解压到哪里"指向不明。
  // 其余情况（含"压缩包 + 普通文件"混选）一律给压缩入口——
  // 之前的写法是"只要选中里有压缩包就只给解压"，混选时解压项又不成立，
  // 结果右键菜单整个是空的。
  if (allArchives && selection.size() == 1) {
    // 「解压到...」是要用户自己选位置的通用入口，放在带具体目录名的那项之前
    result.items.push_back({L"解压到...", L"-extract", false});
    // 解压到同名子目录：目录名取压缩包主名，自动创建。
    // 名字加引号，长名字或含空格时一眼能看清边界。
    result.items.push_back({L"解压到 \"" + extractFolderName(selection.front().path) + L"\"",
                            L"-extract-to-folder", false});
    // 直接摊到当前目录，不建子目录
    result.items.push_back({L"解压到当前目录", L"-extract-here", true});
    return result;
  }

  // 输出名加引号，长名字或含空格时一眼能看清边界
  result.items.push_back(
      {L"压缩到 \"" + compressTargetName(selection) + L".zip\"", L"-compress-zip", false});
  result.items.push_back({L"添加到压缩文件...", L"-compress", true});
  return result;
}
