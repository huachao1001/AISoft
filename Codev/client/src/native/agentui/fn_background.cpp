#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <windows.h>

#include <commctrl.h>
#include <shellapi.h>
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Shell32.lib")

namespace {
constexpr UINT kTray = WM_APP + 552;
NOTIFYICONDATAW icon(HWND window) {
  NOTIFYICONDATAW data{};
  data.cbSize = sizeof(data);
  data.hWnd = window;
  data.uID = kTray;
  data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  data.uCallbackMessage = kTray;
  data.hIcon =
      reinterpret_cast<HICON>(SendMessageW(window, WM_GETICON, ICON_SMALL, 0));
  if (!data.hIcon) data.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  wcscpy_s(data.szTip, L"Codev · 远程服务运行中，单击打开");
  return data;
}
LRESULT CALLBACK tray(HWND window, UINT event, WPARAM w, LPARAM l, UINT_PTR,
                      DWORD_PTR) {
  static const UINT recreated = RegisterWindowMessageW(L"TaskbarCreated");
  if (event == recreated) {
    auto data = icon(window);
    if (!Shell_NotifyIconW(NIM_ADD, &data)) ShowWindow(window, SW_SHOW);
  }
  if ((event == kTray && (l == WM_LBUTTONUP || l == WM_RBUTTONUP)) ||
      event == WM_NCDESTROY) {
    auto data = icon(window);
    Shell_NotifyIconW(NIM_DELETE, &data);
    RemoveWindowSubclass(window, tray, kTray);
    if (event != WM_NCDESTROY) {
      ShowWindow(window, SW_SHOW);
      SetForegroundWindow(window);
      return 0;
    }
  }
  return DefSubclassProc(window, event, w, l);
}
aipy::Value background(const aipy::Value* args, int count) {
  if (count != 1) return false;
  auto view = aipy::ui::unwrapWindow(args[0]);
  if (!view) return false;
  auto window = static_cast<HWND>(view->nativeHandle());
  if (!window || !SetWindowSubclass(window, tray, kTray, 0)) return false;
  auto data = icon(window);
  if (!Shell_NotifyIconW(NIM_ADD, &data)) {
    RemoveWindowSubclass(window, tray, kTray);
    return false;
  }
  ShowWindow(window, SW_HIDE);
  return true;
}
}  // namespace
AIPY_PYLIB_FUNCTION(agentui, background, background);
