// 直接驱动 AiZipConfig.dll 的 IContextMenu，验证「点第 N 项执行第 N 项」。
//
// ── 为什么必须有它 ──
// 命令 id 错位这个缺陷在菜单上完全看不出来：文案对、分组对、图标对，只有真的
// 点下去才发现执行的是另一个动作。实测过的那一版把 `LOWORD(lpVerb)` 直接当
// items 下标用，而它是**绝对命令 id**（`firstCmd + 下标`），资源管理器给的
// firstCmd=7 时点「压缩到 xxx.zip」得到 id=8，而列表只有 3 项——`InvokeCommand`
// 直接返回 E_INVALIDARG，用户看到的是「点了没反应」。
//
// 判据：点「压缩到 xxx.zip」之后磁盘上真的出现那个 zip。
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstdio>
#include <string>

namespace {

// 最小的 IDataObject：只答 CF_HDROP，别的格式一律失败。
class DropData final : public IDataObject {
 public:
  explicit DropData(const std::wstring& path) : path_(path) {}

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
  IFACEMETHODIMP_(ULONG) AddRef() override { return ::InterlockedIncrement(&refs_); }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  IFACEMETHODIMP GetData(FORMATETC* fmt, STGMEDIUM* medium) override {
    if (fmt == nullptr || medium == nullptr) return E_INVALIDARG;
    if (fmt->cfFormat != CF_HDROP || !(fmt->tymed & TYMED_HGLOBAL)) {
      return DV_E_FORMATETC;
    }
    const SIZE_T pathBytes = (path_.size() + 2) * sizeof(wchar_t);
    HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT,
                                   sizeof(DROPFILES) + pathBytes);
    if (memory == nullptr) return E_OUTOFMEMORY;
    auto* drop = static_cast<DROPFILES*>(::GlobalLock(memory));
    if (drop == nullptr) {
      ::GlobalFree(memory);
      return E_OUTOFMEMORY;
    }
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    auto* names = reinterpret_cast<wchar_t*>(
        reinterpret_cast<unsigned char*>(drop) + sizeof(DROPFILES));
    ::memcpy(names, path_.c_str(), (path_.size() + 1) * sizeof(wchar_t));
    names[path_.size() + 1] = L'\0';
    ::GlobalUnlock(memory);

    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = memory;
    medium->pUnkForRelease = nullptr;
    return S_OK;
  }
  IFACEMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
  IFACEMETHODIMP QueryGetData(FORMATETC* fmt) override {
    return (fmt != nullptr && fmt->cfFormat == CF_HDROP) ? S_OK : DV_E_FORMATETC;
  }
  IFACEMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
  IFACEMETHODIMP EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
  IFACEMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP DUnadvise(DWORD) override { return E_NOTIMPL; }
  IFACEMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return E_NOTIMPL; }

 private:
  ~DropData() = default;
  LONG refs_ = 1;
  std::wstring path_;
};

// 宿主 exe 路径：组件从 CLSID\AppPath 读它。这里同样读，保证测的是
// 「装好之后真正会启动的那个 exe」。
std::wstring AppPathFromRegistry() {
  wchar_t buffer[MAX_PATH * 2] = {};
  DWORD size = sizeof(buffer);
  const wchar_t* key =
      L"Software\\Classes\\CLSID\\{7B1F2C3A-5D4E-4F60-9A8B-1C2D3E4F5A6B}\\AppPath";
  for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    size = sizeof(buffer);
    if (::RegGetValueW(root, key, nullptr, RRF_RT_REG_SZ, nullptr, buffer, &size) ==
        ERROR_SUCCESS && buffer[0] != L'\0') {
      return std::wstring(buffer);
    }
  }
  return std::wstring();
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc < 3) {
    std::printf("usage: probe_com <dll> <target-file> <menu-index>\n");
    return 2;
  }
  const std::wstring dll = argv[1];
  const std::wstring target = argv[2];
  const int wantIndex = _wtoi(argv[3]);

  HMODULE module = ::LoadLibraryW(dll.c_str());
  if (module == nullptr) {
    std::printf("LoadLibrary failed: %lu\n", ::GetLastError());
    return 1;
  }
  using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
  auto getClassObject = reinterpret_cast<GetClassObjectFn>(
      ::GetProcAddress(module, "DllGetClassObject"));
  if (getClassObject == nullptr) {
    std::printf("DllGetClassObject missing\n");
    return 1;
  }

  const CLSID clsid = {0x7B1F2C3A, 0x5D4E, 0x4F60,
                       {0x9A, 0x8B, 0x1C, 0x2D, 0x3E, 0x4F, 0x5A, 0x6B}};
  IClassFactory* factory = nullptr;
  HRESULT hr = getClassObject(clsid, IID_IClassFactory,
                              reinterpret_cast<void**>(&factory));
  if (FAILED(hr) || factory == nullptr) {
    std::printf("class object failed: 0x%08lx\n", hr);
    return 1;
  }

  IContextMenu* menu = nullptr;
  hr = factory->CreateInstance(nullptr, IID_IContextMenu,
                               reinterpret_cast<void**>(&menu));
  factory->Release();
  if (FAILED(hr) || menu == nullptr) {
    std::printf("create instance failed: 0x%08lx\n", hr);
    return 1;
  }

  void* shellInitRaw = nullptr;
  hr = menu->QueryInterface(IID_IShellExtInit, &shellInitRaw);
  if (FAILED(hr) || shellInitRaw == nullptr) {
    std::printf("IShellExtInit missing: 0x%08lx\n", hr);
    return 1;
  }
  auto* shellInit = static_cast<IShellExtInit*>(shellInitRaw);
  DropData* data = new DropData(target);
  hr = shellInit->Initialize(nullptr, data, nullptr);
  data->Release();
  if (FAILED(hr)) {
    std::printf("Initialize failed: 0x%08lx\n", hr);
    return 1;
  }

  // 非 0 的 firstCmd：真实资源管理器就是这么给的，而错位的实现在 0 上
  // 恰好也是对的——用 0 测永远发现不了。
  const UINT kFirstCmd = 7;
  HMENU popup = ::CreatePopupMenu();
  hr = menu->QueryContextMenu(popup, 0, kFirstCmd, kFirstCmd + 31, 0x00000000);
  const int count = static_cast<int>(HRESULT_CODE(hr));
  std::printf("items: %d\n", count);

  for (int i = 0; i < ::GetMenuItemCount(popup); ++i) {
    wchar_t text[256] = {};
    ::GetMenuStringW(popup, i, text, 256, MF_BYPOSITION);
    const UINT id = ::GetMenuItemID(popup, i);
    char utf8[512] = {};
    ::WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), nullptr, nullptr);
    std::printf("  [%d] id=%u %s\n", i, id, utf8);
  }
  ::DestroyMenu(popup);

  if (wantIndex < 0) {
    menu->Release();
    ::FreeLibrary(module);
    return 0;
  }

  // 按资源管理器的行为给**绝对命令 id**。
  const UINT absolute = kFirstCmd + static_cast<UINT>(wantIndex);
  std::printf("invoking absolute id %u (index %d)\n", absolute, wantIndex);
  CMINVOKECOMMANDINFO info = {};
  info.cbSize = sizeof(info);
  info.lpVerb = MAKEINTRESOURCEA(absolute);
  hr = menu->InvokeCommand(&info);
  std::printf("InvokeCommand -> 0x%08lx\n", hr);

  menu->Release();
  ::FreeLibrary(module);
  return SUCCEEDED(hr) ? 0 : 1;
}
