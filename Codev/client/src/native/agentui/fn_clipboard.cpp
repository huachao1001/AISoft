// Clipboard formats that the text editor cannot handle. Keep normal text paste
// on AiPy's input path, including its selection and undo handling.
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <filesystem>
#include <vector>
#pragma comment(lib, "Windowscodecs.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Shell32.lib")

namespace {
using aipy::Value;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
constexpr size_t kMaxBytes = 128 * 1024 * 1024;
UINT pngFormat() {
  static UINT png = RegisterClipboardFormatW(L"PNG");
  return png;
}
UINT mimeFormat() {
  static UINT mime = RegisterClipboardFormatW(L"image/png");
  return mime;
}
struct Clipboard {
  bool open = false;
  Clipboard() {
    for (int i = 0; i < 4 && !open; ++i) {
      open = OpenClipboard(nullptr) != FALSE;
      if (!open) Sleep(2);
    }
  }
  ~Clipboard() { if (open) CloseClipboard(); }
};

bool loadBytes(UINT fmt, std::vector<BYTE>& bytes) {
  auto handle = GetClipboardData(fmt);
  if (!handle) return false;
  const auto size = GlobalSize(handle);
  if (!size || size > kMaxBytes) return false;
  const auto* data = static_cast<const BYTE*>(GlobalLock(handle));
  if (!data) return false;
  BITMAPFILEHEADER header{};
  const bool dib = fmt == CF_DIB || fmt == CF_DIBV5;
  if (dib) {
    BITMAPINFOHEADER info{};
    if (size >= sizeof(info)) memcpy(&info, data, sizeof(info));
    size_t offset = info.biSize;
    if (offset == sizeof(info) && info.biCompression == BI_BITFIELDS) offset += 12;
    if (info.biClrUsed) offset += size_t(info.biClrUsed) * sizeof(RGBQUAD);
    else if (info.biBitCount <= 8) offset += (size_t(1) << info.biBitCount) * sizeof(RGBQUAD);
    if (info.biSize < sizeof(info) || offset >= size) {
      GlobalUnlock(handle);
      return false;
    }
    header.bfType = 0x4d42;
    header.bfSize = static_cast<DWORD>(sizeof(header) + size);
    header.bfOffBits = static_cast<DWORD>(sizeof(header) + offset);
  }
  bytes.resize((dib ? sizeof(header) : 0) + size);
  if (dib) memcpy(bytes.data(), &header, sizeof(header));
  memcpy(bytes.data() + (dib ? sizeof(header) : 0), data, size);
  GlobalUnlock(handle);
  return true;
}

bool savePng(std::vector<BYTE>& bytes, const fs::path& path) {
  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICStream> input, output;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> source;
  ComPtr<IWICBitmapEncoder> encoder;
  ComPtr<IWICBitmapFrameEncode> frame;
  UINT w = 0, h = 0;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&factory))) ||
      FAILED(factory->CreateStream(&input)) ||
      FAILED(input->InitializeFromMemory(bytes.data(), static_cast<DWORD>(bytes.size()))) ||
      FAILED(factory->CreateDecoderFromStream(input.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
      FAILED(decoder->GetFrame(0, &source)) || FAILED(source->GetSize(&w, &h)) ||
      !w || !h || uint64_t(w) * h > 40000000) return false;
  return SUCCEEDED(factory->CreateStream(&output)) &&
         SUCCEEDED(output->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
         SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
         SUCCEEDED(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache)) &&
         SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
         SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) &&
         SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) &&
         SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

Value paste(const Value* args, int count) {
  if (count != 1) return {};
  std::vector<BYTE> bytes;
  {
    Clipboard clipboard;
    if (!clipboard.open) return {};
    auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (drop) {
      Value::List paths;
      const UINT n = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
      for (UINT i = 0; i < n && i < 33; ++i) {
        std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, 0);
        auto length = DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size()));
        if (!length) continue;
        path.resize(length);
        paths.emplace_back(fs::path(path).u8string());
      }
      return Value::list(std::move(paths));
    }
    if (!loadBytes(pngFormat(), bytes) && !loadBytes(mimeFormat(), bytes) &&
        !loadBytes(CF_DIBV5, bytes) && !loadBytes(CF_DIB, bytes)) return {};
  }
  GUID id{};
  if (FAILED(CoCreateGuid(&id))) return {};
  wchar_t guid[40]{};
  StringFromGUID2(id, guid, 40);
  auto path = fs::u8path(args[0].toString()) / (std::wstring(L"paste-") + guid + L".png");
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec) return {};
  auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  bool ok = savePng(bytes, path);
  if (SUCCEEDED(hr)) CoUninitialize();
  if (!ok) {
    fs::remove(path, ec);
    return {};
  }
  return Value(path.u8string());
}

// Some apps publish both a bitmap and a URL. Intercept before Input pastes
// the URL, but only when the visible composer owns the keyboard focus.
struct PasteHook {
  std::weak_ptr<aipy::ui::Window> owner;
  std::weak_ptr<aipy::ui::View> local, remote;
};
bool editing(std::shared_ptr<aipy::ui::View> input) {
  if (!input || !input->focused) return false;
  for (auto* p = input.get(); p; p = p->parent())
    if (!p->visible || !p->enabled) return false;
  return true;
}
LRESULT CALLBACK pasteKey(HWND hwnd, UINT msg, WPARAM key, LPARAM data, UINT_PTR id, DWORD_PTR ref) {
  auto* hook = reinterpret_cast<PasteHook*>(ref);
  if (msg == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, pasteKey, id);
    delete hook;
  } else if ((msg == WM_PASTE || (msg == WM_KEYDOWN &&
              ((key == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) ||
               (key == VK_INSERT && (GetKeyState(VK_SHIFT) & 0x8000))))) &&
             (editing(hook->local.lock()) || editing(hook->remote.lock())) &&
             (IsClipboardFormatAvailable(CF_HDROP) || IsClipboardFormatAvailable(pngFormat()) ||
              IsClipboardFormatAvailable(mimeFormat()) || IsClipboardFormatAvailable(CF_DIB) ||
              IsClipboardFormatAvailable(CF_DIBV5))) {
    if (auto owner = hook->owner.lock(); owner && owner->onKey) {
      if (msg != WM_KEYDOWN || !(data & (1LL << 30)))
        owner->onKey(Value::list({Value("PasteAttachment")}));
      return 0;
    }
  }
  return DefSubclassProc(hwnd, msg, key, data);
}
Value install(const Value* args, int count) {
  if (count != 3) return false;
  auto window = aipy::ui::unwrapWindow(args[0]);
  if (!window || !window->nativeHandle()) return false;
  auto hook = std::make_unique<PasteHook>();
  hook->owner = window;
  hook->local = aipy::ui::unwrapView(args[1]);
  hook->remote = aipy::ui::unwrapView(args[2]);
  if (!SetWindowSubclass(static_cast<HWND>(window->nativeHandle()), pasteKey, 456,
                         reinterpret_cast<DWORD_PTR>(hook.get()))) return false;
  hook.release();
  return true;
}
}  // namespace

AIPY_PYLIB_FUNCTION(agentui, paste_attachments, paste);
AIPY_PYLIB_FUNCTION(agentui, bind_attachment_paste, install);
