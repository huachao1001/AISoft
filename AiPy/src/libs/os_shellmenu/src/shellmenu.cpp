// shellmenu.dll —— AiPy 的通用「资源管理器右键菜单」组件（进程内 COM）。
//
// ── 为什么这个 dll 放在 AiPy 里，而不是每个应用自己写一份 ──
//
// 右键菜单的文案要按「右键那一刻选中的是哪个文件」算出来（`解压到 "a"`、
// `压缩到 "a.zip"`），而注册表静态动词的文字在注册那一刻就定死了。能做到
// 动态文案的只有资源管理器进程内的 `IContextMenu` 扩展——按定义就是一个
// DLL。以前每个 AiPy 应用都得自己写一份一模一样的 COM 外壳，再加一份自己的
// 菜单模型。这里把「外壳」抽成一份通用的，菜单内容改成从注册表读：
//
//   CLSID\{...}\Menu\ArchiveExts = .zip;.7z;...      哪些后缀算压缩包
//   CLSID\{...}\Menu\DoubleExts  = .tar.gz;...       双段后缀（算主名用）
//   CLSID\{...}\Menu\Title       = 用爱压打开...      第一项（永远显示）
//   CLSID\{...}\Menu\Argument    =                   第一项的参数
//   CLSID\{...}\Menu\item0\Label = 解压到 "{stem}"    第二项起，逐项一个子键
//   CLSID\{...}\Menu\item0\Argument  = -extract-to-folder
//   CLSID\{...}\Menu\item0\When      = singleArchive
//   CLSID\{...}\Menu\item0\Separator = 0
//
// 于是 Python 侧只要写一份菜单模型（`os.shellmenu.register_component`），
// 不用碰 C++；换文案、加一项都不需要重新编译这个 dll。
//
// ── 它跑在资源管理器的进程里 ──
//
// 所以：不启动线程、不持有长期资源、不弹任何东西、任何失败都安静返回——
// 崩了就是崩资源管理器。它只做「读一遍注册表、算几个字符串」，真正的活
// （压缩/解压）全部交给宿主 exe。
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <new>
#include <string>
#include <vector>

#include <cstdio>

// ── 组件标识 ──
//
// 发布后不能再改：已安装用户的 CLSID 与挂载键都由它推出，改了等于让他们的
// 菜单失效，而卸载时也找不到旧的那一份。Python 侧的
// `os.shellmenu.component()` 从注册表读同一个值，两边只有这一处定义。
#define AIPY_SHELLMENU_CLSID L"{8F3C1E2A-7B4D-4A6E-9C1F-2D3E4F5A6B7C}"
#define AIPY_SHELLMENU_DLL_NAME L"shellmenu.dll"
#define AIPY_SHELLMENU_HANDLER_ID L"AIUI_AiPyShellMenu"

namespace {

// 菜单项命令 id 的上限。QueryContextMenu 给的区间通常远小于这个数。
constexpr UINT kMaxItems = 32;

LONG g_objectCount = 0;
HINSTANCE g_module = nullptr;

// ── 注册表小工具 ──
//
// 只读 `HKCU\Software\Classes\CLSID\{...}` 这一棵树。写它的代码在 Python 侧
// （`os.shellmenu`），这里只是读取端——两边读写的键名必须一致。
std::wstring clsidKey() {
  return std::wstring(L"Software\\Classes\\CLSID\\") + AIPY_SHELLMENU_CLSID;
}

std::wstring readString(HKEY root, const std::wstring& key,
                        const wchar_t* name) {
  std::wstring path = key;
  wchar_t buffer[2048] = {};
  DWORD size = sizeof(buffer);
  if (::RegGetValueW(root, path.c_str(), name,
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buffer,
                     &size) != ERROR_SUCCESS) {
    return std::wstring();
  }
  return std::wstring(buffer);
}

// 按「HKLM 优先、HKCU 兜底」读一个值。
//
// ── 为什么两个根键都要读 ──
//
// 配置端（`os.shellmenu.register_component`）把 CLSID 树写在 **HKLM**——
// Win11 的 Explorer 只从那里找 shellex 组件（见 shellmenu_component.cpp 里
// `kComponentScope` 的实测记录）。但早先的版本写在 HKCU，而用户机器上可能
// 还留着那一份。
//
// 只读一个根键会漏掉另一种：
//   * 只读 HKCU → 新装的（HKLM）读不到，菜单一个字都不出现
//   * 只读 HKLM → 旧装的（HKCU）读不到，升级用户会以为菜单坏了
//
// HKLM 优先与 COM 的解析顺序一致：组件能被加载，说明它的登记在 HKLM（或
// 两处都有），那模型也该以同一份为准。
std::wstring readValue(const std::wstring& key, const wchar_t* name) {
  std::wstring value = readString(HKEY_LOCAL_MACHINE, key, name);
  if (!value.empty()) return value;
  return readString(HKEY_CURRENT_USER, key, name);
}

std::vector<std::wstring> splitList(const std::wstring& text) {
  std::vector<std::wstring> out;
  std::wstring current;
  for (const wchar_t ch : text) {
    if (ch != L';') {
      current.push_back(ch);
      continue;
    }
    if (!current.empty()) out.push_back(current);
    current.clear();
  }
  if (!current.empty()) out.push_back(current);
  return out;
}

wchar_t lower(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a')
                                    : ch;
}

bool equalsNoCase(const std::wstring& a, const std::wstring& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (lower(a[i]) != lower(b[i])) return false;
  }
  return true;
}

bool endsWithNoCase(const std::wstring& text, const std::wstring& suffix) {
  if (text.size() < suffix.size()) return false;
  return equalsNoCase(text.substr(text.size() - suffix.size()), suffix);
}

size_t lastSeparator(const std::wstring& path) {
  return path.find_last_of(L"\\/");
}

std::wstring baseName(const std::wstring& path) {
  const size_t sep = lastSeparator(path);
  std::wstring name = (sep == std::wstring::npos) ? path : path.substr(sep + 1);
  while (!name.empty() && (name.back() == L'\\' || name.back() == L'/')) {
    name.pop_back();
  }
  return name;
}

std::wstring dirName(const std::wstring& path) {
  const size_t sep = lastSeparator(path);
  return (sep == std::wstring::npos) ? std::wstring() : path.substr(0, sep);
}

std::wstring fileStem(const std::wstring& path) {
  const std::wstring name = baseName(path);
  const size_t dot = name.find_last_of(L'.');
  return (dot == std::wstring::npos) ? name : name.substr(0, dot);
}

std::wstring fileExtension(const std::wstring& path) {
  const std::wstring name = baseName(path);
  const size_t dot = name.find_last_of(L'.');
  if (dot == std::wstring::npos || dot == 0) return std::wstring();
  return name.substr(dot);
}

bool IsDirectoryPath(const std::wstring& path) {
  const DWORD attr = ::GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES &&
         (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// ── 一次选择 + 菜单模型 ──

struct SelectionItem {
  std::wstring path;
  bool isDirectory = false;
};

struct MenuItem {
  std::wstring label;
  std::wstring arguments;
  std::wstring when;      // "always" / "singleArchive" / "notSingleArchive"
  bool separatorAfter = false;
};

struct Model {
  std::vector<std::wstring> archiveExts;
  std::vector<std::wstring> doubleExts;
  std::wstring title;
  std::wstring titleArgument;
  bool titleSeparatorAfter = false;
  std::vector<MenuItem> items;
};

bool readModel(Model* model) {
  const std::wstring base = clsidKey() + L"\\Menu";
  model->archiveExts = splitList(readValue(base, L"ArchiveExts"));
  model->doubleExts = splitList(readValue(base, L"DoubleExts"));
  model->title = readValue(base, L"Title");
  model->titleArgument = readValue(base, L"Argument");
  model->titleSeparatorAfter = readValue(base, L"Separator") == L"1";

  // 逐项读 `item0`、`item1`……直到某个编号缺失。用「编号连续」当终止条件
  // 而不是固定项数：模型是 Python 侧写的，项数会变。
  for (UINT index = 0; index < kMaxItems; ++index) {
    const std::wstring key =
        base + L"\\item" + std::to_wstring(index);
    const std::wstring label = readValue(key, nullptr);
    if (label.empty()) break;
    MenuItem item;
    item.label = label;
    item.arguments = readValue(key, L"Argument");
    item.when = readValue(key, L"When");
    if (item.when.empty()) item.when = L"always";
    item.separatorAfter = readValue(key, L"Separator") == L"1";
    model->items.push_back(std::move(item));
  }
  return true;
}

// 双段后缀：`a.tar.gz` 的主名是 `a`，不是 `a.tar`。漏掉这一条的症状是
// 「解压目录叫 a.tar，用户以为多了一层」。
std::wstring stemOf(const std::wstring& path,
                    const std::vector<std::wstring>& doubleExts) {
  const std::wstring name = baseName(path);
  for (const std::wstring& ext : doubleExts) {
    if (endsWithNoCase(name, ext) && name.size() > ext.size()) {
      return name.substr(0, name.size() - ext.size());
    }
  }
  const std::wstring stem = fileStem(path);
  return stem.empty() ? L"archive" : stem;
}

bool isArchiveName(const std::wstring& path,
                   const std::vector<std::wstring>& archiveExts) {
  if (IsDirectoryPath(path)) return false;
  const std::wstring ext = fileExtension(path);
  if (ext.empty()) return false;
  for (const std::wstring& candidate : archiveExts) {
    if (equalsNoCase(ext, candidate)) return true;
  }
  return false;
}

// 「压缩目标名」：多选取父目录名（用第一个文件的名字会让用户以为只压了
// 那一个），单个目录取目录名，单个文件取主名。
std::wstring compressTargetName(const std::vector<SelectionItem>& selection,
                                const std::vector<std::wstring>& doubleExts) {
  if (selection.empty()) return L"archive";
  if (selection.size() > 1) {
    const std::wstring name = baseName(dirName(selection.front().path));
    return name.empty() ? L"archive" : name;
  }
  const SelectionItem& first = selection.front();
  const std::wstring name = first.isDirectory ? baseName(first.path)
                                              : stemOf(first.path, doubleExts);
  return name.empty() ? L"archive" : name;
}

// 把 `{stem}` / `{name}` / `{parent}` / `{target}` / `{path}` 换成实际值。
//
// 只做这一遍替换，没有转义：菜单文字是给人看的，模板里的 `{` 也不需要
// 表达（真实文件名里出现 `{stem}` 的概率可以忽略，换成实际值反而更自然）。
std::wstring expand(const std::wstring& text,
                    const std::vector<SelectionItem>& selection,
                    const Model& model) {
  if (selection.empty()) return text;
  const SelectionItem& first = selection.front();
  const std::wstring stem = stemOf(first.path, model.doubleExts);
  const std::wstring name = baseName(first.path);
  const std::wstring parent = baseName(dirName(first.path));
  const std::wstring target = compressTargetName(selection, model.doubleExts);

  std::wstring out;
  out.reserve(text.size() + 32);
  for (size_t i = 0; i < text.size();) {
    if (text[i] != L'{') {
      out.push_back(text[i]);
      ++i;
      continue;
    }
    const size_t close = text.find(L'}', i);
    if (close == std::wstring::npos) {
      out.append(text, i, std::wstring::npos);
      break;
    }
    const std::wstring key = text.substr(i + 1, close - i - 1);
    if (key == L"stem") {
      out += stem;
    } else if (key == L"name") {
      out += name;
    } else if (key == L"parent") {
      out += parent;
    } else if (key == L"target") {
      out += target;
    } else if (key == L"path") {
      out += first.path;
    } else {
      out.append(text, i, close - i + 1);
    }
    i = close + 1;
  }
  return out;
}

// `When` 的求值。只有三种，都是「这次选择的形状」，与具体应用无关：
//
//   always           永远显示
//   singleArchive    恰好一个压缩包（后缀在 ArchiveExts 里）
//   notSingleArchive 其余全部情况
//
// 三种已经覆盖「压缩包只给解压、普通文件/多选只给压缩」。再多一种就等于
// 在注册表里发明一门小语言，而那种东西只有写它的人看得懂。
bool itemVisible(const MenuItem& item,
                 const std::vector<SelectionItem>& selection,
                 const Model& model) {
  if (item.when == L"always") return true;

  bool allArchives = selection.size() == 1;
  for (const SelectionItem& entry : selection) {
    if (!isArchiveName(entry.path, model.archiveExts)) allArchives = false;
  }
  if (item.when == L"singleArchive") return allArchives;
  if (item.when == L"notSingleArchive") return !allArchives;
  return true;
}

// 菜单图标：宿主程序图标 → 菜单位图。位图必须活到菜单关闭，所以由处理器
// 对象持有，析构时释放。
HBITMAP IconToBitmap(HICON icon, int size) {
  if (!icon || size <= 0) return nullptr;

  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = size;
  info.bmiHeader.biHeight = -size;  // 负高度 = 自上而下
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  HDC screen = ::GetDC(nullptr);
  void* bits = nullptr;
  HBITMAP bitmap =
      ::CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap) {
    ::ReleaseDC(nullptr, screen);
    return nullptr;
  }
  // 图标带 alpha，底色留 0 才是透明
  if (bits) ::memset(bits, 0, static_cast<size_t>(size) * size * 4);

  HDC dc = ::CreateCompatibleDC(screen);
  HGDIOBJ old = ::SelectObject(dc, bitmap);
  ::DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
  ::SelectObject(dc, old);
  ::DeleteDC(dc);
  ::ReleaseDC(nullptr, screen);
  return bitmap;
}

int MenuIconSize() {
  HDC screen = ::GetDC(nullptr);
  if (!screen) return 16;
  const int dpi = ::GetDeviceCaps(screen, LOGPIXELSX);
  ::ReleaseDC(nullptr, screen);
  return dpi > 0 ? ::MulDiv(16, dpi, 96) : 16;
}

std::wstring Quote(const std::wstring& text) {
  return L"\"" + text + L"\"";
}

// 宿主 exe 的路径。注册时写进 `CLSID\{...}\AppPath`，避免依赖「exe 与 dll
// 同目录」这种脆弱假设——用户完全可能把 exe 挪到别处。
//
// 两个根键都读：组件可能注册在 HKLM（所有用户安装），而 HKCU 里常常还留着
// 开发期那份登记。只读 HKCU 会出现「装好的程序点右键，启动的却是构建目录
// 里那份 exe」。
std::wstring AppPath() {
  const std::wstring key = clsidKey() + L"\\AppPath";
  for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    if (::RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
                       buffer, &size) == ERROR_SUCCESS &&
        buffer[0] != L'\0' && ::PathFileExistsW(buffer)) {
      return buffer;
    }
  }
  // 兜底：组件与 exe 通常由同一个程序释放，但 exe 叫什么只有注册表知道。
  // 猜不到就返回空串——菜单不出现好过启动错程序。
  return {};
}

// ── 处理器本体 ──

class ContextMenu final : public IContextMenu, public IShellExtInit {
 public:
  ContextMenu() { ::InterlockedIncrement(&g_objectCount); }

  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_IContextMenu) {
      *ppv = static_cast<IContextMenu*>(this);
    } else if (riid == IID_IShellExtInit) {
      *ppv = static_cast<IShellExtInit*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  IFACEMETHODIMP_(ULONG) AddRef() override {
    return ::InterlockedIncrement(&refs_);
  }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  // 记录选中的路径并把菜单模型读一遍。读注册表放在 Initialize 而不是
  // QueryContextMenu：那两者在同一个线程上，但 Initialize 只调一次。
  IFACEMETHODIMP Initialize(PCIDLIST_ABSOLUTE, IDataObject* data,
                            HKEY) override {
    selection_.clear();
    readModel(&model_);
    if (!data) return E_INVALIDARG;

    FORMATETC fmt = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium = {};
    if (FAILED(data->GetData(&fmt, &medium))) return S_OK;

    if (auto* drop = static_cast<HDROP>(::GlobalLock(medium.hGlobal))) {
      const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < count; ++i) {
        const UINT len = ::DragQueryFileW(drop, i, nullptr, 0);
        if (len == 0) continue;
        std::vector<wchar_t> buffer(len + 1, L'\0');
        ::DragQueryFileW(drop, i, buffer.data(), len + 1);
        SelectionItem item;
        item.path = std::wstring(buffer.data(), len);
        item.isDirectory = IsDirectoryPath(item.path);
        selection_.push_back(std::move(item));
      }
      ::GlobalUnlock(medium.hGlobal);
    }
    ::ReleaseStgMedium(&medium);
    return S_OK;
  }

  IFACEMETHODIMP QueryContextMenu(HMENU menu, UINT index, UINT firstCmd,
                                  UINT lastCmd, UINT flags) override {
    if (flags & (CMF_DEFAULTONLY | CMF_VERBSONLY)) return MakeResult(0);
    if (selection_.empty()) return MakeResult(0);

    // 每轮重算：外壳不保证只调一次（重新查询、子菜单展开都可能再来一遍）。
    // 不清空时上一轮的命令参数还留着，下标从 0 起却读到了旧的项——
    // 症状是「菜单显示对了，点下去执行的是上一次那一项」。
    commands_.clear();
    insertedIds_.clear();

    // ── 把「显示哪几项」算出来 ──
    //
    // 第一项（`Title`）永远显示；其余按 `When` 过滤。模型为空（Python 侧
    // 还没注册）时返回 0：菜单里不出现本程序，比出现一堆空文案好。
    std::vector<MenuItem> visible;
    if (!model_.title.empty()) {
      MenuItem title;
      title.label = expand(model_.title, selection_, model_);
      title.arguments = model_.titleArgument;
      title.separatorAfter = model_.titleSeparatorAfter;
      visible.push_back(std::move(title));
    }
    for (const MenuItem& item : model_.items) {
      if (!itemVisible(item, selection_, model_)) continue;
      MenuItem shown = item;
      shown.label = expand(item.label, selection_, model_);
      visible.push_back(std::move(shown));
    }
    if (visible.empty()) return MakeResult(0);

    const UINT capacity = lastCmd - firstCmd + 1;
    if (visible.size() > capacity) visible.resize(capacity);

    // `InvokeCommand` 收到的 `lpVerb` 是**绝对命令 id**（`firstCmd + 下标`），
    // 而 items 是按 0 开始的下标。不减去 `firstCmd` 就会每一下点击都错位
    // 一项——点「压缩」执行的是「打开」。这个错位在菜单上完全看不出来。
    firstCommand_ = firstCmd;

    HBITMAP icon = iconBitmap();
    for (size_t i = 0; i < visible.size(); ++i) {
      commands_.push_back(visible[i].arguments);
      const UINT cmd = firstCmd + static_cast<UINT>(i);
      insertedIds_.push_back(cmd);
      ::InsertMenuW(menu, index++, MF_BYPOSITION | MF_STRING, cmd,
                    visible[i].label.c_str());
      if (icon) {
        MENUITEMINFOW info = {};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_BITMAP;
        info.hbmpItem = icon;
        ::SetMenuItemInfoW(menu, cmd, FALSE, &info);
      }
      if (visible[i].separatorAfter) {
        ::InsertMenuW(menu, index++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
      }
    }
    return MakeResult(static_cast<USHORT>(visible.size()));
  }

  IFACEMETHODIMP InvokeCommand(CMINVOKECOMMANDINFO* info) override {
    if (!info) return E_INVALIDARG;
    // 只认整数命令 id；传字符串名的（别的程序按动词名调用）一律拒绝
    if (HIWORD(info->lpVerb) != 0) return E_INVALIDARG;

    // ── 下标换算：`lpVerb` 的低位是**从 0 开始**的偏移量 ──
    //
    // 这是 MSDN 的约定（`IContextMenu::InvokeCommand`）：低位是
    // `菜单项 id - idCmdFirst`。我们在 `QueryContextMenu` 里插的是
    // `firstCmd + i`，所以外壳送回来的偏移量恰好就是 `i`。
    //
    // 早先这里写的是 `commands_[cmd - 1]`（当成 1 开始），整体错位一项：
    // 普通文件的菜单是 [0]用爱压打开 [1]压缩到 x.zip [2]添加到压缩文件，
    // 用户点「压缩」（第 1 项）时外壳送 1，减 1 得到 0——执行的是
    // 「用爱压打开」（空参数），对 txt 就弹「这不是压缩文件」。用户报的
    // 「点压缩却提示不是压缩文件」正是这一条。
    //
    // 之前所有探针都传 `firstCmd + 位置`（1 开始的绝对 id），与错误的
    // `-1` 恰好抵消，于是测试一直绿——这是「测试方法本身有盲区」。
    // 现在探针也改成按 MSDN 传偏移量。
    //
    // 另保留一条绝对 id 兜底：少数宿主会把 `firstCmd + i` 原样送回来
    // （`firstCmd` 通常远大于项数，所以与本条 0 起始不冲突）。
    const UINT cmd = LOWORD(info->lpVerb);

    if (cmd < commands_.size()) {
      return RunCommand(commands_[cmd]);
    }
    if (cmd >= firstCommand_ && cmd - firstCommand_ < commands_.size()) {
      return RunCommand(commands_[cmd - firstCommand_]);
    }
    return E_INVALIDARG;
  }

  IFACEMETHODIMP GetCommandString(UINT_PTR, UINT, UINT*, LPSTR, UINT) override {
    return E_NOTIMPL;
  }

 private:
  ~ContextMenu() {
    if (icon_) ::DeleteObject(icon_);
    ::InterlockedDecrement(&g_objectCount);
  }

  HBITMAP iconBitmap() {
    if (iconLoaded_) return icon_;
    iconLoaded_ = true;

    const std::wstring exe = AppPath();
    if (exe.empty()) return nullptr;

    const int size = MenuIconSize();
    HICON icon = nullptr;
    if (::ExtractIconExW(exe.c_str(), 0, nullptr, &icon, 1) > 0 && icon) {
      icon_ = IconToBitmap(icon, size);
      ::DestroyIcon(icon);
    }
    return icon_;
  }

  static HRESULT MakeResult(USHORT count) {
    return MAKE_HRESULT(SEVERITY_SUCCESS, 0, count);
  }

  // 启动宿主 exe 并把选中的路径按约定传过去
  HRESULT RunCommand(const std::wstring& arguments) {
    if (selection_.empty()) return E_FAIL;

    const std::wstring exe = AppPath();
    if (exe.empty()) return E_FAIL;

    std::wstring command = Quote(exe);
    if (!arguments.empty()) {
      command += L' ';
      command += arguments;
    }
    for (const SelectionItem& item : selection_) {
      command += L' ';
      command += Quote(item.path);
    }

    // ── 测试钩子：把「本来要执行的命令行」写下来，不启动进程 ──
    //
    // 判据必须能看见**参数**，而不只是 `S_OK`。点「压缩」却执行了
    // 「用爱压打开」时宿主照样返回 S_OK，只是它启动的命令不带
    // `-compress-zip`——用户看到的是「点压缩却提示这不是压缩文件」。
    // 测试环境里没有一个真宿主可启动，所以这里允许把命令行落盘。
    //
    // 只在环境变量存在时生效，生产路径零开销（一次 getenv 之外的判空）。
    {
      DWORD need = ::GetEnvironmentVariableW(L"AIPY_SHELLMENU_ECHO", nullptr, 0);
      if (need > 0) {
        std::wstring target(need, L'\0');
        const DWORD got = ::GetEnvironmentVariableW(
            L"AIPY_SHELLMENU_ECHO", &target[0], need);
        if (got > 0 && got < need) {
          target.resize(got);
          HANDLE file = ::CreateFileW(target.c_str(), FILE_APPEND_DATA,
                                      FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
          if (file != INVALID_HANDLE_VALUE) {
            std::string utf8;
            int size = ::WideCharToMultiByte(CP_UTF8, 0, command.c_str(),
                                             static_cast<int>(command.size()),
                                             nullptr, 0, nullptr, nullptr);
            if (size > 0) {
              utf8.resize(static_cast<size_t>(size));
              ::WideCharToMultiByte(CP_UTF8, 0, command.c_str(),
                                    static_cast<int>(command.size()),
                                    &utf8[0], size, nullptr, nullptr);
              utf8 += "\r\n";
              DWORD written = 0;
              ::WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()),
                          &written, nullptr);
            }
            ::CloseHandle(file);
          }
          return S_OK;
        }
      }
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    if (!::CreateProcessW(exe.c_str(), buffer.data(), nullptr, nullptr, FALSE,
                          0, nullptr, nullptr, &si, &pi)) {
      return HRESULT_FROM_WIN32(::GetLastError());
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return S_OK;
  }

  LONG refs_ = 1;
  std::vector<SelectionItem> selection_;
  Model model_;
  // 这一轮 QueryContextMenu 里每一项的参数，下标与插入顺序一致。
  std::vector<std::wstring> commands_;
  // 这一轮**真正插进菜单的 id**（`firstCmd + i`）。`InvokeCommand` 送回来的
  // lpVerb 可能与它不等（聚合外壳会重编号），所以先按这张表精确匹配，
  // 再退回相对序号。见 InvokeCommand 的注释。
  std::vector<UINT> insertedIds_;
  // 这一轮拿到的起始命令 id。
  UINT firstCommand_ = 0;
  HBITMAP icon_ = nullptr;
  bool iconLoaded_ = false;
};

// ── 类工厂 ──

class ClassFactory final : public IClassFactory {
 public:
  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_IClassFactory) {
      *ppv = static_cast<IClassFactory*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  IFACEMETHODIMP_(ULONG) AddRef() override {
    return ::InterlockedIncrement(&refs_);
  }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid,
                                void** ppv) override {
    if (ppv) *ppv = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    // 分配失败不能把异常抛回资源管理器
    auto* obj = new (std::nothrow) ContextMenu();
    if (!obj) return E_OUTOFMEMORY;
    const HRESULT hr = obj->QueryInterface(riid, ppv);
    obj->Release();
    return hr;
  }

  IFACEMETHODIMP LockServer(BOOL lock) override {
    if (lock) {
      ::InterlockedIncrement(&serverLocks_);
    } else {
      ::InterlockedDecrement(&serverLocks_);
    }
    return S_OK;
  }

  static LONG ServerLocks() { return serverLocks_; }

 private:
  ~ClassFactory() = default;
  LONG refs_ = 1;
  static LONG serverLocks_;
};

}  // namespace

LONG ClassFactory::serverLocks_ = 0;

// ── 导出的 DLL 入口 ──
//
// 名字必须是标准的两个，资源管理器按名查找。

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_module = instance;
    ::DisableThreadLibraryCalls(instance);
  }
  return TRUE;
}

// 这两个函数在 combaseapi.h 里已声明为 `STDAPI`（= EXTERN_C HRESULT
// STDAPICALLTYPE）。这里必须用同一个宏，否则链接说明不一致（C2375）。
// 导出交给 .def，不写 __declspec。
STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
  // 资源管理器会用各种 CLSID 试探，必须精确比对
  wchar_t text[64] = {};
  if (::StringFromGUID2(clsid, text, 64) <= 0) {
    return CLASS_E_CLASSNOTAVAILABLE;
  }
  if (::CompareStringOrdinal(text, -1, AIPY_SHELLMENU_CLSID, -1, TRUE) !=
      CSTR_EQUAL) {
    return CLASS_E_CLASSNOTAVAILABLE;
  }
  auto* factory = new (std::nothrow) ClassFactory();
  if (!factory) return E_OUTOFMEMORY;
  const HRESULT hr = factory->QueryInterface(riid, ppv);
  factory->Release();
  return hr;
}

STDAPI DllCanUnloadNow() {
  return (g_objectCount == 0 && ClassFactory::ServerLocks() == 0) ? S_OK
                                                                 : S_FALSE;
}
