// 右键菜单组件的验收探针：按资源管理器的方式加载 shellmenu.dll，
// 算出菜单项，并可以「点」其中一项。
//
// ── 为什么必须有它 ──
//
// 菜单文案、显示条件、点下去执行哪一条，全在组件里；而 `os.shellmenu` 那边
// 只看得到注册表里的模型。模型写对了、组件算错了，只查注册表的测试照样全绿，
// 用户看到的是「右键没有项」或「点了没反应」。
//
// 两类缺陷只有真的走一遍 COM 才暴露：
//
//   1. 绝对命令 id 与下标混用。外壳给的 `firstCmd` 通常不是 0，把 `lpVerb`
//      直接当下标会错位一项（点「压缩」执行「打开」）——菜单上完全看不出来。
//   2. `selection_` / `commands_` 跨轮不清理。外壳不保证只查一次。
//
// 所以这里刻意用一个**非 0** 的 firstCmd（7），并支持按位置调 InvokeCommand。
//
// 它不是交付物：`pcc --exe` 的打包链路上没有它，只在 AiPy 自己的构建/测试
// 里编出来。所以这里的 C++ 不受「打包不编译 C++」那条约束。
#include <windows.h>
#include <shlobj.h>
#include <shlobj_core.h>
#include <shlwapi.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// 最小 IDataObject：只答 CF_HDROP，够 `IShellExtInit::Initialize` 用。
class DropData final : public IDataObject {
 public:
  explicit DropData(std::vector<std::wstring> paths) : paths_(std::move(paths)) {}

  IFACEMETHODIMP QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (riid == IID_IUnknown || riid == IID_IDataObject) {
      *out = static_cast<IDataObject*>(this);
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

  IFACEMETHODIMP GetData(FORMATETC* format, STGMEDIUM* medium) override {
    if (!format || !medium || format->cfFormat != CF_HDROP) {
      return DV_E_FORMATETC;
    }
    // DROPFILES + 每个路径一个双空终止的宽字符串。
    SIZE_T bytes = sizeof(DROPFILES);
    for (const std::wstring& path : paths_) {
      bytes += (path.size() + 1) * sizeof(wchar_t);
    }
    bytes += sizeof(wchar_t);  // 列表末尾的额外空字符

    HGLOBAL memory = ::GlobalAlloc(GHND, bytes);
    if (!memory) return E_OUTOFMEMORY;
    auto* drop = static_cast<DROPFILES*>(::GlobalLock(memory));
    if (!drop) {
      ::GlobalFree(memory);
      return E_OUTOFMEMORY;
    }
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    auto* cursor = reinterpret_cast<wchar_t*>(
        reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES));
    for (const std::wstring& path : paths_) {
      ::memcpy(cursor, path.c_str(), (path.size() + 1) * sizeof(wchar_t));
      cursor += path.size() + 1;
    }
    *cursor = L'\0';
    ::GlobalUnlock(memory);

    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = memory;
    medium->pUnkForRelease = nullptr;
    return S_OK;
  }
  IFACEMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP QueryGetData(FORMATETC* format) override {
    return (format && format->cfFormat == CF_HDROP) ? S_OK : DV_E_FORMATETC;
  }
  IFACEMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    if (out) out->ptd = nullptr;
    return DATA_S_SAMEFORMATETC;
  }
  IFACEMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP EnumFormatEtc(DWORD, IEnumFORMATETC** out) override {
    if (out) *out = nullptr;
    return E_NOTIMPL;
  }
  IFACEMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  IFACEMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
  IFACEMETHODIMP EnumDAdvise(IEnumSTATDATA**) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }

 private:
  ~DropData() = default;
  LONG refs_ = 1;
  std::vector<std::wstring> paths_;
};

using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
using CanUnloadNowFn = HRESULT(WINAPI*)();

// 组件的 CLSID，与 shellmenu.cpp / shellmenu.h 里那份一致。
const CLSID kClsid = {0x8F3C1E2A, 0x7B4D, 0x4A6E,
                      {0x9C, 0x1F, 0x2D, 0x3E, 0x4F, 0x5A, 0x6B, 0x7C}};

void printUtf8(const wchar_t* text) {
  char buffer[2048] = {};
  ::WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer, sizeof(buffer), nullptr,
                        nullptr);
  std::printf("%s", buffer);
}

}  // namespace

// 用法：shellmenu_probe <dll> <path> [path...] [--invoke <位置>]
//
// 输出（给测试脚本解析）：
//   items:<条数>
//   item:<位置> <命令 id> <文字>
//   sep:<位置>
//   invoke:<命令 id> 0x<结果>
//   can_unload:0x<结果>
int wmain(int argc, wchar_t** argv) {
  if (argc < 3) {
    std::fwprintf(stderr,
                  L"usage: shellmenu_probe <dll> <path> [path...] "
                  L"[--invoke <position>]\n");
    return 2;
  }
  const std::wstring dll = argv[1];

  std::vector<std::wstring> paths;
  int invokeAt = -1;
  for (int i = 2; i < argc; ++i) {
    const std::wstring token = argv[i];
    if (token == L"--invoke") {
      if (i + 1 >= argc) return 2;
      invokeAt = _wtoi(argv[++i]);
      continue;
    }
    paths.push_back(token);
  }
  if (paths.empty()) return 2;

  HMODULE module = ::LoadLibraryW(dll.c_str());
  if (!module) {
    std::fwprintf(stderr, L"cannot load %s (error %lu)\n", dll.c_str(),
                  ::GetLastError());
    return 1;
  }
  auto getClassObject = reinterpret_cast<GetClassObjectFn>(
      reinterpret_cast<void*>(::GetProcAddress(module, "DllGetClassObject")));
  if (!getClassObject) {
    std::fwprintf(stderr, L"no DllGetClassObject\n");
    return 1;
  }

  IClassFactory* factory = nullptr;
  HRESULT hr = getClassObject(kClsid, IID_IClassFactory,
                              reinterpret_cast<void**>(&factory));
  if (FAILED(hr) || !factory) {
    std::fwprintf(stderr, L"DllGetClassObject failed: 0x%08lX\n", hr);
    return 1;
  }

  IContextMenu* menu = nullptr;
  hr = factory->CreateInstance(nullptr, IID_IContextMenu,
                               reinterpret_cast<void**>(&menu));
  factory->Release();
  if (FAILED(hr) || !menu) {
    std::fwprintf(stderr, L"CreateInstance failed: 0x%08lX\n", hr);
    return 1;
  }

  // IContextMenu 与 IShellExtInit 是两个基类子对象，指针偏移不同，必须各自
  // QueryInterface。用 reinterpret_cast 在单继承布局下「碰巧」能跑，但那是在
  // 赌实现细节。
  IShellExtInit* init = nullptr;
  hr = menu->QueryInterface(IID_IShellExtInit,
                            reinterpret_cast<void**>(&init));
  if (FAILED(hr) || !init) {
    std::fwprintf(stderr, L"QueryInterface(IShellExtInit) failed: 0x%08lX\n",
                  hr);
    return 1;
  }
  auto* data = new DropData(paths);
  hr = init->Initialize(nullptr, data, nullptr);
  data->Release();
  init->Release();
  if (FAILED(hr)) {
    std::fwprintf(stderr, L"Initialize failed: 0x%08lX\n", hr);
    return 1;
  }

  HMENU popup = ::CreatePopupMenu();
  // 刻意非 0：错位的实现会在这里露馅。
  const UINT firstCmd = 7;
  hr = menu->QueryContextMenu(popup, 0, firstCmd, firstCmd + 0x6FFF,
                              CMF_NORMAL);
  if (FAILED(hr)) {
    std::fwprintf(stderr, L"QueryContextMenu failed: 0x%08lX\n", hr);
    return 1;
  }
  std::printf("items:%d\n", HRESULT_CODE(hr));
  const int total = ::GetMenuItemCount(popup);
  for (int i = 0; i < total; ++i) {
    wchar_t text[512] = {};
    ::GetMenuStringW(popup, i, text, 512, MF_BYPOSITION);
    if (text[0] == L'\0') {
      std::printf("sep:%d\n", i);
      continue;
    }
    std::printf("item:%d %u ", i, ::GetMenuItemID(popup, i));
    printUtf8(text);
    std::printf("\n");
  }

  if (invokeAt >= 0) {
    const UINT id = ::GetMenuItemID(popup, invokeAt);
    if (id == 0 || id == static_cast<UINT>(-1)) {
      std::fwprintf(stderr, L"no command at position %d\n", invokeAt);
      return 1;
    }
    // MSDN：低位是「项 id - idCmdFirst」，即从 0 开始的偏移量。传绝对 id
    // 会掩盖「组件把偏移量当 1 起始」这个错位——它与错误的 `-1` 恰好抵消。
    const UINT offset = id - firstCmd;
    CMINVOKECOMMANDINFO invoke = {};
    invoke.cbSize = sizeof(invoke);
    invoke.lpVerb = MAKEINTRESOURCEA(offset);
    invoke.nShow = SW_SHOWNORMAL;
    const HRESULT invoked = menu->InvokeCommand(&invoke);
    std::printf("invoke:%u offset:%u 0x%08lX\n", id, offset,
                static_cast<unsigned long>(invoked));
  }

  ::DestroyMenu(popup);
  menu->Release();

  auto canUnload = reinterpret_cast<CanUnloadNowFn>(
      reinterpret_cast<void*>(::GetProcAddress(module, "DllCanUnloadNow")));
  if (canUnload) {
    std::printf("can_unload:0x%08lX\n", static_cast<unsigned long>(canUnload()));
  }
  ::FreeLibrary(module);
  return 0;
}
