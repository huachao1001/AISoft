// 资源管理器右键菜单的 COM 组件（进程内）。
//
// ── 为什么必须走 COM ──
// 注册表静态动词的文字在注册那一刻就定死了，做不出「解压到 "a"」这种按
// 实际文件名算出来的文案。原版 AiZip 用的就是进程内 IContextMenu 组件，
// 这里照同一条路。
//
// ── 它跑在资源管理器的进程里 ──
// 所以：不分配长期资源、不启线程、任何失败都安静返回——崩了就是崩资源管理器。
// 真正的活（压缩/解压）全部交给宿主 exe，本组件只算「显示哪几项」。
//
// ── 与 AiUI 的 AiZipExt 是同一套设计 ──
// 外壳（本文件）+ 逻辑（shell_menu_model.cpp，编进同一个 dll）。原版把两者
// 拆成两个 dll 是为了「改文案不用重启资源管理器」；本工程只有一个配置 dll，
// 拆开会让安装包多两个文件，而这里的文案改动频率不值得那个代价。
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <new>
#include <string>
#include <vector>

#include "shell_menu_ids.h"

// ── 与 AiUI 的 ShellMenuHandler 结构同形 ──
//
// 不从 AiUI 引头文件：本工程只有一个 dll，为两个 struct 拉一整个跨平台 UI
// 库的 include 目录不值当。字段名与语义照抄，`shell_menu_model.cpp` 里那份
// 逻辑与原版一字不差，所以两边的数据结构必须同形。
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

// 由 shell_menu_model.cpp 实现：选中了什么 → 显示哪些项
AiUI::ShellMenuResult aiuiBuildShellMenu(const std::vector<AiUI::ShellSelectionItem>& selection);

namespace {

// 菜单项命令 id 的上限。QueryContextMenu 给的区间通常远小于这个数。
constexpr UINT kMaxItems = 32;

// 活着的处理器对象数：DllCanUnloadNow 据此判断能不能卸载。
LONG g_objectCount = 0;

HINSTANCE g_module = nullptr;

bool IsDirectoryPath(const std::wstring& path) {
  const DWORD attr = ::GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// 宿主程序图标 → 菜单位图。
// 菜单由系统绘制，只能通过 MIIM_BITMAP 给一张位图；位图必须活到菜单关闭，
// 所以由处理器对象持有，析构时释放。
HBITMAP IconToBitmap(HICON icon, int size) {
  if (!icon || size <= 0) return nullptr;

  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = size;
  // 负高度 = 自上而下，直接对应菜单的绘制顺序
  info.bmiHeader.biHeight = -size;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  HDC screen = ::GetDC(nullptr);
  void* bits = nullptr;
  HBITMAP bitmap = ::CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap) {
    ::ReleaseDC(nullptr, screen);
    return nullptr;
  }
  // 先清零：图标带 alpha，底色留 0 才是透明
  if (bits) ::memset(bits, 0, static_cast<size_t>(size) * size * 4);

  HDC dc = ::CreateCompatibleDC(screen);
  HGDIOBJ old = ::SelectObject(dc, bitmap);
  ::DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
  ::SelectObject(dc, old);
  ::DeleteDC(dc);
  ::ReleaseDC(nullptr, screen);
  return bitmap;
}

// 菜单图标边长：随 DPI 放大，否则高分屏上会糊成一团
int MenuIconSize() {
  HDC screen = ::GetDC(nullptr);
  if (!screen) return 16;
  const int dpi = ::GetDeviceCaps(screen, LOGPIXELSX);
  ::ReleaseDC(nullptr, screen);
  return dpi > 0 ? ::MulDiv(16, dpi, 96) : 16;
}

std::wstring Quote(const std::wstring& s) {
  std::wstring out = L"\"";
  out += s;
  out += L"\"";
  return out;
}

// 宿主 exe 的路径。注册时写进 CLSID\AppPath，避免依赖「exe 与 dll 同目录」
// 这种脆弱假设——用户完全可能把 exe 挪到别处。
//
// 必须读两个根键：组件可能注册在 HKLM（所有用户安装），而 HKCU 里常常还
// 留着开发期那份登记。只读 HKCU 会出现「装好的程序点右键，启动的却是构建
// 目录里那份 exe」——注册表逐项看都对，行为就是不对。
//
// 顺序上先信 HKLM：能装到 HKLM 的那份是走过安装流程的，比开发副本可信。
std::wstring AppPath() {
  const std::wstring key =
      std::wstring(L"Software\\Classes\\CLSID\\") + AIZIP_SHELL_MENU_CLSID + L"\\AppPath";
  for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    if (::RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buffer, &size) ==
            ERROR_SUCCESS &&
        buffer[0] != L'\0' && ::PathFileExistsW(buffer)) {
      return buffer;
    }
  }
  // 兜底：组件与 exe 由同一个程序释放，通常在同一目录
  wchar_t dllPath[MAX_PATH] = {};
  if (!::GetModuleFileNameW(g_module, dllPath, MAX_PATH)) return {};
  ::PathRemoveFileSpecW(dllPath);
  std::wstring exe = dllPath;
  exe += L"\\";
  exe += AIZIP_SHELL_MENU_EXE_NAME;
  return ::PathFileExistsW(exe.c_str()) ? exe : std::wstring();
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
  IFACEMETHODIMP_(ULONG) AddRef() override { return ::InterlockedIncrement(&refs_); }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  // 记录选中的路径，后面算菜单用
  IFACEMETHODIMP Initialize(PCIDLIST_ABSOLUTE, IDataObject* data, HKEY) override {
    selection_.clear();
    if (!data) return E_INVALIDARG;

    FORMATETC fmt = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium = {};
    if (FAILED(data->GetData(&fmt, &medium))) return S_OK;  // 拿不到就当空选择

    if (auto* drop = static_cast<HDROP>(::GlobalLock(medium.hGlobal))) {
      const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < count; ++i) {
        const UINT len = ::DragQueryFileW(drop, i, nullptr, 0);
        if (len == 0) continue;
        // 用 vector 当缓冲：C++14 的 std::wstring::data() 返回 const 指针，
        // 传给要 LPWSTR 的 API 编不过。
        std::vector<wchar_t> buffer(len + 1, L'\0');
        ::DragQueryFileW(drop, i, buffer.data(), len + 1);
        AiUI::ShellSelectionItem item;
        item.path = std::wstring(buffer.data(), len);
        item.isDirectory = IsDirectoryPath(item.path);
        selection_.push_back(std::move(item));
      }
      ::GlobalUnlock(medium.hGlobal);
    }
    ::ReleaseStgMedium(&medium);
    return S_OK;
  }

  IFACEMETHODIMP QueryContextMenu(HMENU menu, UINT index, UINT firstCmd, UINT lastCmd,
                                  UINT flags) override {
    // 默认动词与拖放场合不插入
    if (flags & (CMF_DEFAULTONLY | CMF_VERBSONLY)) return MakeResult(0);
    if (selection_.empty()) return MakeResult(0);

    // 业务规则在 shell_menu_model.cpp；这里只负责把结果摆进菜单，
    // 异常一律吞掉——抛回资源管理器等于崩它。
    std::vector<AiUI::ShellMenuItem> items;
    try {
      items = aiuiBuildShellMenu(selection_).items;
    } catch (...) {
      return MakeResult(0);
    }

    const UINT capacity = lastCmd - firstCmd + 1;
    if (items.size() > capacity) items.resize(capacity);

    // ── 记下这一轮的起始命令 id ──
    //
    // `InvokeCommand` 收到的 `lpVerb` 是**绝对命令 id**（`firstCmd + 下标`），
    // 而 items 是按 0 开始的下标索引。不减去 `firstCmd` 就是把两者当成同一个
    // 东西——资源管理器给的 firstCmd 通常不是 0，于是每一下点击都错位一项：
    // 点「压缩到 xxx.zip」实际执行的是第一项「用爱压打开...」（参数为空，被
    // 当成打开那个普通文件 → 提示「这不是压缩文件」）。
    //
    // 这个错位在菜单上完全看不出来，只有真的点下去才暴露，所以必须在这里
    // 记住它、在 InvokeCommand 里减掉。
    firstCommand_ = firstCmd;

    // 每项都带上宿主程序图标：菜单里一眼能认出是谁
    HBITMAP icon = iconBitmap();
    for (size_t i = 0; i < items.size(); ++i) {
      const UINT cmd = firstCmd + static_cast<UINT>(i);
      ::InsertMenuW(menu, index++, MF_BYPOSITION | MF_STRING, cmd, items[i].label.c_str());
      if (icon) {
        MENUITEMINFOW info = {};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_BITMAP;
        info.hbmpItem = icon;
        ::SetMenuItemInfoW(menu, cmd, FALSE, &info);
      }
      if (items[i].separatorAfter) {
        ::InsertMenuW(menu, index++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
      }
    }
    return MakeResult(static_cast<USHORT>(items.size()));
  }

  IFACEMETHODIMP InvokeCommand(CMINVOKECOMMANDINFO* info) override {
    if (!info) return E_INVALIDARG;
    // 只认整数命令 id；传字符串名的（别的程序按动词名调用）一律拒绝
    if (HIWORD(info->lpVerb) != 0) return E_INVALIDARG;

    const UINT cmd = LOWORD(info->lpVerb);
    if (cmd >= kMaxItems) return E_INVALIDARG;
    // 绝对 id → items 下标。见 QueryContextMenu 里 firstCommand_ 的注释。
    if (cmd < firstCommand_) return E_INVALIDARG;
    const UINT index = cmd - firstCommand_;

    std::vector<AiUI::ShellMenuItem> items;
    try {
      items = aiuiBuildShellMenu(selection_).items;
    } catch (...) {
      return E_FAIL;
    }
    if (index >= items.size()) return E_INVALIDARG;

    return RunCommand(items[index].arguments);
  }

  IFACEMETHODIMP GetCommandString(UINT_PTR, UINT, UINT*, LPSTR, UINT) override {
    // 不需要帮助文字与规范动词名
    return E_NOTIMPL;
  }

 private:
  ~ContextMenu() {
    if (icon_) ::DeleteObject(icon_);
    ::InterlockedDecrement(&g_objectCount);
  }

  // 宿主图标按需取一次；同一处理器生命周期内复用
  HBITMAP iconBitmap() {
    if (iconLoaded_) return icon_;
    iconLoaded_ = true;

    const std::wstring exe = AppPath();
    if (exe.empty()) return nullptr;

    const int size = MenuIconSize();
    // 取小图标：菜单项高度有限，系统会再缩放到合适尺寸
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
    for (const auto& item : selection_) {
      command += L' ';
      command += Quote(item.path);
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    if (!::CreateProcessW(exe.c_str(), buffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                          &si, &pi)) {
      return HRESULT_FROM_WIN32(::GetLastError());
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return S_OK;
  }

  LONG refs_ = 1;
  std::vector<AiUI::ShellSelectionItem> selection_;
  // 这一轮 QueryContextMenu 拿到的起始命令 id。`InvokeCommand` 的 lpVerb 是
  // 绝对 id，减掉它才是 items 下标（见 QueryContextMenu 里的注释）。
  UINT firstCommand_ = 0;
  // 菜单图标：由本对象持有，菜单关闭后才释放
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
  IFACEMETHODIMP_(ULONG) AddRef() override { return ::InterlockedIncrement(&refs_); }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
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
    if (lock) ::InterlockedIncrement(&serverLocks_);
    else ::InterlockedDecrement(&serverLocks_);
    return S_OK;
  }

  static LONG ServerLocks() { return serverLocks_; }

 private:
  ~ClassFactory() = default;
  LONG refs_ = 1;
  // C++14 没有 inline 变量：定义在类外（见下方 namespace 末尾）。
  static LONG serverLocks_;
};

}  // namespace

// 静态成员定义。C++14 没有 inline 变量，必须单独一处。
// 匿名命名空间里的类，类外定义写全名即可。
LONG ClassFactory::serverLocks_ = 0;

// ── 导出的 DLL 入口 ──
//
// 名字必须是标准的两个，资源管理器按名查找。与配置 ABI 的四个函数不冲突
// （它们是普通 C 导出）。原版 AiZip 的 AiZipExt.dll 也是同一个 dll 同时
// 承担这两件事。

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_module = instance;
    ::DisableThreadLibraryCalls(instance);
  }
  return TRUE;
}

// 这两个函数在 combaseapi.h 里已声明为 `STDAPI`（= EXTERN_C HRESULT
// STDAPICALLTYPE）。这里必须用同一个宏，否则链接说明不一致（C2375）。
// 导出交给 .def（shell_menu.def），不写 __declspec。
STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
  // 资源管理器会用各种 CLSID 试探，必须精确比对
  wchar_t text[64] = {};
  if (::StringFromGUID2(clsid, text, 64) <= 0) return CLASS_E_CLASSNOTAVAILABLE;
  if (::CompareStringOrdinal(text, -1, AIZIP_SHELL_MENU_CLSID, -1, TRUE) != CSTR_EQUAL) {
    return CLASS_E_CLASSNOTAVAILABLE;
  }
  auto* factory = new (std::nothrow) ClassFactory();
  if (!factory) return E_OUTOFMEMORY;
  const HRESULT hr = factory->QueryInterface(riid, ppv);
  factory->Release();
  return hr;
}

STDAPI DllCanUnloadNow() {
  return (g_objectCount == 0 && ClassFactory::ServerLocks() == 0) ? S_OK : S_FALSE;
}
