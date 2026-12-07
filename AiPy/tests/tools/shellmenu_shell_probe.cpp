// 验收探针：**外壳**会不会加载按注册表登记的那个组件。
//
// ── 为什么与 shellmenu_probe 是两件事 ──
//
// shellmenu_probe 直接 LoadLibrary 手头那个 dll，验的是「组件本身算得对不对」。
// 它完全不看注册表——把 dll 换成任意一份也能跑。
//
// 这里验的是另一层：`shellex\ContextMenuHandlers` 里那条登记，外壳会去读吗、
// 会去加载 CLSID 指向的 dll 吗。这一层坏掉时组件本身完全正常，注册表逐项
// 看也都对，而用户右键里什么都没有。
//
// ── 为什么必须用 SHCreateDefaultContextMenu ──
//
// 试过三条路，只有这条与 Explorer 弹菜单是同一段代码：
//
//   IShellFolder::GetUIObjectOf   只给静态动词，**不合并 shellex** → 永远看不到
//                                 （用它测会得到「HKLM 也是坏的」这种全灰结果，
//                                  而 HKLM 其实是好的）
//   CoCreateInstance(CLSID)       HKCU 里那份也能成功——通用 COM 激活读用户
//                                 类登记，而外壳的加载器不读。所以它会给出
//                                 「登记没问题、菜单却没有」的假绿灯
//   LoadLibrary(dll)              只证明 dll 能用，完全不看登记
//
// `SHCreateDefaultContextMenu` 的 `DEFCONTEXTMENU.aKeys` 就是「去哪些类键下找
// shellex\ContextMenuHandlers」。它因此能回答本文开头那个问题。
//
// ── 判据 ──
//
// 退出码 0 表示合并出来的菜单里真的出现了组件算的项；3 表示没有。只打印
// 布尔与项数，不打印具体文案——文案是另一份测试的事，这里要的是一个稳定的
// 是/否。
#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

struct KeyHandles {
  std::vector<HKEY> handles;
  ~KeyHandles() {
    for (HKEY key : handles) ::RegCloseKey(key);
  }
};

// 与 Explorer 一样按「*」→ 扩展名 → 该扩展名的 ProgID 三层加类键。
//
// 用 `HKEY_CLASSES_ROOT` 而不是分别打开 HKCU/HKLM：那是合并视图，正是外壳
// 自己看到的那一份。分开写会让「登记在 HKCU 还是 HKLM」这个本就难查的问题
// 再多一层手算。
void addKey(KeyHandles* keys, const std::wstring& path) {
  HKEY opened = nullptr;
  if (::RegOpenKeyExW(HKEY_CLASSES_ROOT, path.c_str(), 0, KEY_READ, &opened) ==
      ERROR_SUCCESS) {
    keys->handles.push_back(opened);
  }
}

// 拆路径：父目录 + 末段名字。SHParseDisplayName 需要父目录的 PIDL。
void splitPath(const std::wstring& target, std::wstring* parent,
               std::wstring* leaf) {
  const std::wstring::size_type slash = target.find_last_of(L"\\/");
  if (slash == std::wstring::npos) {
    *parent = L".";
    *leaf = target;
    return;
  }
  *leaf = target.substr(slash + 1);
  *parent = target.substr(0, slash);
  // 盘根 `D:` 要补成 `D:\`，否则 ParseDisplayName 会当成相对路径。
  if (parent->size() == 2 && (*parent)[1] == L':') parent->append(L"\\");
}

}  // namespace

// 用法：shellmenu_shell_probe <被右键的文件路径>
//
//       shellmenu_shell_probe <路径> --invoke <组件项序号>
//
// 后者走**聚合路径**（`SHCreateDefaultContextMenu`，Explorer 合并 shellex 的
// 同一段代码）点一下组件算出来的第 `<序号>` 项，判据是 `InvokeCommand` 返回
// S_OK。这一条是「点了没反应」的唯一有效回归——早先的测试都直接
// `CoCreateInstance` 造单个 handler，外壳送回来的 id 恰好等于 `firstCmd + i`，
// 于是「聚合时外壳会重编号」这个缺陷一直测不到。
int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::printf("usage: shellmenu_shell_probe <path> [--invoke N]\n");
    return 2;
  }
  const std::wstring target = argv[1];
  int invokeIndex = -1;
  if (argc >= 4 && std::wstring(argv[2]) == L"--invoke") {
    invokeIndex = _wtoi(argv[3]);
  }

  const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(com)) {
    std::printf("com:0x%08lX\n", static_cast<unsigned long>(com));
    return 1;
  }

  std::wstring parent;
  std::wstring leaf;
  splitPath(target, &parent, &leaf);

  PIDLIST_ABSOLUTE parentPidl = nullptr;
  if (FAILED(::SHParseDisplayName(parent.c_str(), nullptr, &parentPidl,
                                  SFGAO_FOLDER, nullptr))) {
    std::printf("parent:0\n");
    return 1;
  }
  IShellFolder* folder = nullptr;
  if (FAILED(::SHBindToObject(nullptr, parentPidl, nullptr, IID_IShellFolder,
                              reinterpret_cast<void**>(&folder))) ||
      folder == nullptr) {
    std::printf("bind:0\n");
    ::CoTaskMemFree(parentPidl);
    return 1;
  }
  PIDLIST_RELATIVE child = nullptr;
  if (FAILED(folder->ParseDisplayName(nullptr, nullptr,
                                      const_cast<LPWSTR>(leaf.c_str()),
                                      nullptr, &child, nullptr))) {
    std::printf("child:0\n");
    folder->Release();
    ::CoTaskMemFree(parentPidl);
    return 1;
  }

  KeyHandles keys;
  addKey(&keys, L"*");
  const std::wstring::size_type dot = leaf.find_last_of(L'.');
  if (dot != std::wstring::npos) {
    const std::wstring ext = leaf.substr(dot);
    addKey(&keys, ext);
    wchar_t progId[512] = {};
    DWORD size = sizeof(progId);
    if (::RegGetValueW(HKEY_CLASSES_ROOT, ext.c_str(), nullptr, RRF_RT_REG_SZ,
                       nullptr, progId, &size) == ERROR_SUCCESS &&
        progId[0] != L'\0') {
      addKey(&keys, progId);
    }
  }

  DEFCONTEXTMENU dcm = {};
  dcm.hwnd = ::GetConsoleWindow();
  dcm.pidlFolder = parentPidl;
  dcm.psf = folder;
  dcm.cidl = 1;
  dcm.apidl = const_cast<PCUITEMID_CHILD*>(&child);
  dcm.cKeys = static_cast<UINT>(keys.handles.size());
  dcm.aKeys = keys.handles.data();

  IContextMenu* menu = nullptr;
  const HRESULT created = ::SHCreateDefaultContextMenu(
      &dcm, IID_IContextMenu, reinterpret_cast<void**>(&menu));
  if (FAILED(created) || menu == nullptr) {
    std::printf("create:0x%08lX\n", static_cast<unsigned long>(created));
    folder->Release();
    ::CoTaskMemFree(child);
    ::CoTaskMemFree(parentPidl);
    return 1;
  }

  HMENU popup = ::CreatePopupMenu();
  const UINT firstCmd = 1;
  menu->QueryContextMenu(popup, 0, firstCmd, 0x7FFF, CMF_NORMAL);
  const int count = ::GetMenuItemCount(popup);

  // 判据：菜单里出现组件算出来的项。它一定在我们注册的那份模型里带
  // `{stem}` / `{target}` 展开后的样子，所以按「用爱压」/「解压到」/
  // 「压缩到」这类固定前缀认。
  //
  // 不用项数：其他软件装的处理器会让项数在机器之间漂。
  //
  // ── 前缀认项必须与「dll 真的加载了」合取 ──
  //
  // 别家的处理器完全可能产出同样前缀的项（好压的菜单里就有「解压到…」
  // 与「压缩到…」）。只看文案时，插件没加载会报成 `has_component:1`，
  // 而调用方按序号去点这些项，点中的是**别家程序**的菜单——实测踩过：
  // 一次未提权的外壳测试点了三项好压的菜单，把好压的窗口弹了出来。
  //
  // 外壳加载组件是进程内的，所以 `shellmenu.dll` 不在模块表里时，菜单里
  // 就不可能出现它算出来的项。这条合取把「文案碰巧相同」排除掉。
  const bool componentLoaded =
      ::GetModuleHandleW(L"shellmenu.dll") != nullptr;
  bool found = false;
  int componentOrdinal = -1;   // 组件项里第几个（0 起，跳过分隔符）
  UINT targetId = 0;
  for (int index = 0; index < count; ++index) {
    wchar_t text[512] = {};
    ::GetMenuStringW(popup, index, text, 512, MF_BYPOSITION);
    const std::wstring label = text;
    if (componentLoaded &&
        (label.find(L"用爱压") != std::wstring::npos ||
         label.find(L"解压到") != std::wstring::npos ||
         label.find(L"压缩到") != std::wstring::npos)) {
      found = true;
      ++componentOrdinal;
      if (componentOrdinal == invokeIndex) {
        targetId = ::GetMenuItemID(popup, index);
      }
    }
  }
  // 外壳加载组件是**进程内**的，所以加载过就一定在本进程的模块表里。
  // 这一条把「合并出项了」与「根本没调组件」分开：没有它，别的处理器碰巧
  // 产出一句同样前缀的文案也会被当成通过。
  const bool loaded = componentLoaded;

  std::printf("count:%d\n", count);
  std::printf("component_loaded:%d\n", loaded ? 1 : 0);
  std::printf("has_component:%d\n", found ? 1 : 0);

  // ── 点一下 ──
  //
  // **必须按 MSDN 传偏移量，不能传菜单里读到的绝对 id。**
  // `IContextMenu::InvokeCommand` 规定的低位是「项 id - idCmdFirst」，即
  // 从 0 开始的偏移量。早先这里传的是 `GetMenuItemID(...)`（绝对 id），
  // 而组件当时按 1 开始算下标，两者恰好抵消——于是「点第 1 项压缩，实际
  // 执行了第 0 项用爱压打开」这个错位一直测不出来，用户看到的就是「点
  // 压缩却提示这不是压缩文件」。探针必须与真实外壳同一种语义。
  bool invokeOk = true;
  if (invokeIndex >= 0) {
    if (targetId == 0) {
      std::printf("invoke_target:%d\n", -1);
      invokeOk = false;
    } else {
      // 菜单项是 `firstCmd + i`，偏移量就是 i。这里按 DOM 顺序找到该项
      // 在菜单里的位置（跳过 separator 之后的位置也算不准），所以直接用
      // 「id - firstCmd」——那正是 MSDN 定义的偏移量。
      const UINT offset = targetId - firstCmd;
      CMINVOKECOMMANDINFO info = {};
      info.cbSize = sizeof(info);
      info.hwnd = ::GetConsoleWindow();
      info.nShow = SW_SHOWNORMAL;
      info.lpVerb = MAKEINTRESOURCEA(offset);
      const HRESULT invoked = menu->InvokeCommand(
          reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
      std::printf("invoke_target:%u\n", targetId);
      std::printf("invoke_offset:%u\n", offset);
      std::printf("invoke_result:0x%08lX\n",
                  static_cast<unsigned long>(invoked));
      // 组件的 `GetCommandString` 回 E_NOTIMPL，取不到参数——这里能给的只有
      // 「菜单里那一项的文案」，靠它判断点的是哪一项。
      std::printf("invoke_label:");
      for (int k = 0; k < count; ++k) {
        if (::GetMenuItemID(popup, k) == targetId) {
          wchar_t text[512] = {};
          ::GetMenuStringW(popup, k, text, 512, MF_BYPOSITION);
          std::wprintf(L"%ls", text);
        }
      }
      std::printf("\n");
      invokeOk = SUCCEEDED(invoked);
    }
  }

  ::DestroyMenu(popup);
  menu->Release();
  folder->Release();
  ::CoTaskMemFree(child);
  ::CoTaskMemFree(parentPidl);
  if (SUCCEEDED(com)) ::CoUninitialize();
  if (invokeIndex >= 0) return invokeOk ? 0 : 4;
  return found ? 0 : 3;
}
