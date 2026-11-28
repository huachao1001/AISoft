// Win32 窗口后端：建窗口、翻译消息、设置外框。
//
// ── 这个文件只管「窗口」，不管「画」 ──
//
// 绘制（`Canvas`、离屏位图、字体、PNG 解码）全在 `native_gdiplus.cpp`。这里
// 出现 `HDC` / `HBITMAP` / `Gdiplus::` 就说明职责又漏回来了——那些东西属于
// 图形 API，不属于 HWND 与消息循环。
//
// ── 无标题栏 ≠ 无边框 ──
//
// 这是本文件最容易被误解的一处，也是踩过的坑：
//
//   `system_frame = True`   系统标题栏（显示标题与系统按钮）
//   `system_frame = False`  隐藏**标题栏**，保留**边框**
//   `edgeless = True`       真的无边框（WS_POPUP）
//
// 三者完全正交。默认样式保留 `WS_CAPTION | WS_THICKFRAME`——DWM 靠它给
// 投影、系统圆角、贴边吸附，窗口过程靠它拿到八向缩放的非客户区。**隐藏
// 标题栏的做法是在 `WM_NCCALCSIZE` 里让客户区顶边对齐窗口顶边**，不是删
// 样式位。删了样式位，投影与圆角一起消失，而那正是用户对「一个窗口」的
// 全部肌肉记忆。
//
// 样板是 AiUI / PyUI 的 `adjustClient`：先让 `DefWindowProc` 按样式算出默认
// 客户区（四边已扣掉边框），再把顶边抬到窗口顶。左右与底部仍是非客户区，
// 所以缩放、光标、阴影一个都不用自己实现。
#include "native.h"

#include <algorithm>
#include <string>

#if defined(_WIN32)

#include <windows.h>
#include <windowsx.h>

#pragma comment(lib, "user32.lib")

namespace aipy {
namespace ui {
namespace native {
namespace {

constexpr const wchar_t* kWindowClass = L"AiPyUiWindow";
constexpr const wchar_t* kStateProp = L"AiPyUiState";

// ── UTF-8 ⇄ UTF-16 ──
//
// 脚本里的文本是 UTF-8，而 ANSI 版 API（CreateWindowExA 等）按系统代码页
// 解释，中文用户名、中文标题都会失败或乱码。所以这里一律 W 版。
std::wstring toWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) return std::wstring();
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &wide[0], needed);
  return wide;
}

int scaleFor(int dpi) { return dpi <= 0 ? 96 : dpi; }
int px(int design, int dpi) {
  return static_cast<int>(static_cast<long long>(design) * scaleFor(dpi) / 96);
}

// ── 窗口状态 ──

struct WindowState {
  Window* window = nullptr;
  HWND handle = nullptr;
  Offscreen* offscreen = nullptr;
  int width = 0;
  int height = 0;
  bool running = true;
  // 消息循环是否正在跑。`close()` 可能从回调里被调用，那时状态**还不能删**：
  // `runLoop` 还在用它（`state->running` 就在循环条件里）。等到循环退出再收尾。
  bool looping = false;
  // 最大化按钮的按下状态。WM_NCLBUTTONDOWN 记下、WM_NCLBUTTONUP 消费，中间
  // 不交给 DefWindowProc——它会把按钮画成一个系统按下态（看起来像多出一个丑
  // 按钮），而且不会真的最大化。
  bool maxButtonDown = false;
  // 当前窗口图标。换图标时先设新的、再销毁旧的，所以两个指针分开。
  void* icon = nullptr;
};

// 从 HWND 取回 WindowState。用 SetProp 而不是全局 map：窗口销毁时属性自动
// 清掉，没有「忘了 erase」导致的悬垂指针。
WindowState* stateOf(HWND handle) {
  return static_cast<WindowState*>(GetPropW(handle, kStateProp));
}

// 释放一份窗口状态。只由「窗口已经销毁、消息循环也已经退出」的两处调用，
// 所以不做 RemovePropW：窗口销毁时系统已经把属性摘掉了，而此刻那个 HWND 值
// 理论上可能被复用给别的窗口，再去摘会摘错人。
void destroyState(WindowState* state) {
  if (state == nullptr) return;
  if (state->window != nullptr) state->window->setNativeHandle(nullptr);
  state->window = nullptr;
  destroyOffscreen(state->offscreen);
  state->offscreen = nullptr;
  if (state->icon != nullptr) destroyPlatformIcon(state->icon);
  state->icon = nullptr;
  delete state;
}

// 整窗重画。绘制本身全在绘制后端，这里只负责「什么时候画」。
void repaint(HWND handle, WindowState* state) {
  if (state == nullptr || state->window == nullptr) return;
  presentOffscreen(state->offscreen, handle, state->window);
}

// ── 窗口样式 ──
//
// 三个开关组合成样式位。抽成函数是因为它有两处调用：建窗口时，以及脚本改
// `system_frame` / `edgeless` 之后重设时。两处各写一遍必然有一处漏掉某个位。
DWORD windowStyle(const Window* window) {
  if (window->edgeless) {
    DWORD style = WS_POPUP | WS_CLIPCHILDREN;
    if (window->resizable) style |= WS_THICKFRAME;
    if (window->minimizable) style |= WS_MINIMIZEBOX;
    if (window->maximizable) style |= WS_MAXIMIZEBOX;
    if (window->maximizable || window->minimizable) style |= WS_SYSMENU;
    return style;
  }
  // WS_CAPTION 必须保留：它是 DWM 提供投影与系统圆角的**依据**，也是
  // WM_NCCALCSIZE 让位的前提。隐藏标题栏靠让位，不靠删样式位。
  DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  if (window->resizable) style |= WS_THICKFRAME;
  if (window->minimizable) style |= WS_MINIMIZEBOX;
  if (window->maximizable) style |= WS_MAXIMIZEBOX;
  return style;
}

LRESULT hitCode(Hit hit) {
  switch (hit) {
    case Hit::kCaption: return HTCAPTION;
    case Hit::kLeft: return HTLEFT;
    case Hit::kRight: return HTRIGHT;
    case Hit::kTop: return HTTOP;
    case Hit::kBottom: return HTBOTTOM;
    case Hit::kTopLeft: return HTTOPLEFT;
    case Hit::kTopRight: return HTTOPRIGHT;
    case Hit::kBottomLeft: return HTBOTTOMLEFT;
    case Hit::kBottomRight: return HTBOTTOMRIGHT;
    case Hit::kMaximizeButton: return HTMAXBUTTON;
    case Hit::kClient: break;
  }
  return HTCLIENT;
}

// ── WM_NCCALCSIZE 的实现 ──
//
// 标准做法：先让系统按 WS_CAPTION 算出默认客户区（四边已扣掉边框），再把
// 顶部整条（边框 + 标题栏）收回给自绘。左右与底部边框仍由系统绘制，所以
// 投影、圆角、左右下三条边的缩放都不变。
//
// **这是「无标题栏 ≠ 无边框」的唯一实现点。** 早先这里写的是
// `if (wparam == TRUE) return 0;`——那直接把客户区设成整个窗口，边框一起
// 吃掉，看起来像无边框窗口（投影、圆角全没）。

// 顶部缩放带：标题栏在顶上，缩放带因此落在内侧，比其它三边宽。
//
// 为什么需要它：系统给的四条边缩放带在**非客户区**，而隐藏标题栏之后那条
// 非客户区被划进了客户区。不补的话顶部恰好是「最想拖动的 8px」，用户会
// 发现自己抓不到上边缘——而那与「窗口坏了」是同一感受。
int topResizeWidth(const Window* window, int dpi) {
  if (!window->resizable) return 0;
  return px(8, dpi);
}

// WM_NCCALCSIZE 的共用实现（wparam 为 TRUE/FALSE 两种形状都要它）。
//
// 顺序是这一段唯一重要的事：**先 DefWindowProc，再改顶边**。系统要按
// WS_CAPTION | WS_THICKFRAME 算出「四边都扣掉边框」的客户区，我们只把
// 顶边抬到窗口顶。自己算边框厚度会在「可缩放 / 固定尺寸」「有无 WS_EX_*」
// 的组合上全部错一遍。
void adjustClient(HWND handle, RECT* client, const RECT& windowRect) {
  if (client == nullptr) return;
  // 最大化时窗口被外扩到屏幕外（每边 -8），客户区要对齐工作区，
  // 否则自绘标题栏会被裁掉一条。
  if (IsZoomed(handle)) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST),
                        &info)) {
      *client = info.rcWork;
    }
    return;
  }
  // 隐藏标题栏：客户区顶对齐窗口顶。左右与底部保持系统算出来的值。
  client->top = windowRect.top;
}

// 命中测试与系统之间的桥。三条属性各自映射成系统的命中码：
//
//   dragable = True            → HTCAPTION（拖动、双击最大化、系统菜单）
//   resize = "left"            → HTLEFT（边缘缩放）
//   role = "maximize"          → HTMAXBUTTON（悬停弹贴靠浮层）
//
// 三者都不是「某类控件」的专利，任何一个 View 都能声明。
LRESULT hitTest(HWND handle, WindowState* state, LPARAM lparam) {
  POINT screen{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  POINT client = screen;
  ScreenToClient(handle, &client);
  Window* window = state->window;

  RECT clientRect{};
  GetClientRect(handle, &clientRect);
  // 客户区之外一律交给系统：边框、四角、标题栏外沿都是非客户区，系统
  // 会给出正确的 HTLEFT/HTBOTTOM 之类，连阴影都不用我们管。
  if (!PtInRect(&clientRect, client)) {
    state->maxButtonDown = false;
    return DefWindowProcW(handle, WM_NCHITTEST, 0, lparam);
  }

  // 1) 先问视图树：它声明了什么系统行为。
  //
  // 顺序很关键：最大化按钮在标题栏区域内，必须**先**问视图树，否则顶部
  // 缩放带会把它吃掉，贴靠浮层永远弹不出来。
  const Hit declared = window->hitTest(client.x, client.y);
  if (declared != Hit::kClient) {
    // 声明了系统行为，但若那一点上有要交互的控件，仍要留成客户区——否则
    // 按钮点不动（整个标题栏会把它吃掉）。
    if (!window->wantsPointer(client.x, client.y)) return hitCode(declared);
  }

  // 2) 顶部缩放带：标题栏已收进客户区，所以它落在**内侧**。
  //
  // 只有隐藏系统标题栏时才需要自己补——否则那条是标题栏，用户期望拖动。
  if (!window->systemFrame && window->resizable) {
    const int band = topResizeWidth(window, window->dpi());
    if (band > 0 && client.y >= 0 && client.y < band) {
      // 左右两角仍优先（那样能斜着缩放）
      if (client.x < band) return HTTOPLEFT;
      if (client.x >= clientRect.right - band) return HTTOPRIGHT;
      if (declared == Hit::kClient) return HTTOP;
    }
  }
  return HTCLIENT;
}

// ── 窗口过程 ──

LRESULT CALLBACK windowProc(HWND handle, UINT message, WPARAM wparam,
                            LPARAM lparam) {
  WindowState* state = stateOf(handle);
  if (state == nullptr) {
    return DefWindowProcW(handle, message, wparam, lparam);
  }

  // ── 销毁路径必须在 `state->window` 为空时仍然能处理 ──
  //
  // `closeWindow()` 会先把 `state->window` 置空再 `DestroyWindow`（理由见那里）。
  // 于是 WM_DESTROY 到达时窗口对象已经不在了——如果这里对 `window == nullptr`
  // 一律走 DefWindowProc，`running` 就永远不会被清，`runLoop` 的 `GetMessage`
  // 会一直阻塞：现象是「窗口关掉了，进程还在」。
  switch (message) {
    case WM_DESTROY:
      state->running = false;
      PostQuitMessage(0);
      return 0;
    case WM_NCDESTROY:
      // 最后一个消息。窗口销毁后系统的属性已经摘掉，这里不能再用 stateOf。
      state->handle = nullptr;
      break;
    default:
      break;
  }

  if (state->window == nullptr) {
    return DefWindowProcW(handle, message, wparam, lparam);
  }
  Window* window = state->window;

  switch (message) {
    // 把标题栏那一条划进客户区（只在隐藏系统标题栏时），其余边框保持原样。
    //
    // edgeless 走 WS_POPUP，系统本来就没有标题栏与边框，这条消息不需要
    // 干预——所以两个开关的条件是不同的，不能合成一个。
    case WM_NCCALCSIZE: {
      if (window->edgeless || window->systemFrame) break;
      if (wparam == TRUE) {
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
        const RECT windowRect = params->rgrc[0];
        // 先让系统算出「四边都扣掉边框」的客户区
        DefWindowProcW(handle, message, wparam, lparam);
        adjustClient(handle, &params->rgrc[0], windowRect);
        return 0;
      }
      auto* rect = reinterpret_cast<RECT*>(lparam);
      if (rect != nullptr) {
        const RECT windowRect = *rect;
        DefWindowProcW(handle, message, wparam, lparam);
        adjustClient(handle, rect, windowRect);
        return 0;
      }
      break;
    }

    // 激活/失活时系统会把标题栏重画一遍（经典蓝框就是这么冒出来的）。
    // 只在「标题栏归我们画」时接管：系统标题栏还在时必须交给 DefWindowProc，
    // 否则标题文字不会跟着焦点变灰。
    case WM_NCACTIVATE:
      if (!window->systemFrame && !window->edgeless) {
        if (lparam != -1) {
          RedrawWindow(handle, nullptr, nullptr,
                       RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return TRUE;
      }
      break;

    case WM_NCHITTEST:
      return hitTest(handle, state, lparam);

    // HTMAXBUTTON 只为了让系统在悬停时弹出贴靠浮层。点击不能交给
    // DefWindowProc（见 WindowState::maxButtonDown 的说明），自己接住。
    case WM_NCLBUTTONDOWN:
      if (wparam == HTMAXBUTTON) {
        state->maxButtonDown = true;
        return 0;
      }
      break;

    case WM_NCLBUTTONUP:
      if (wparam == HTMAXBUTTON) {
        const bool clicked = state->maxButtonDown;
        state->maxButtonDown = false;
        if (clicked) window->toggleMaximize();
        return 0;
      }
      break;

    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      const int dpi = window->dpi();
      if (window->minWidth > 0) info->ptMinTrackSize.x = px(window->minWidth, dpi);
      if (window->minHeight > 0) info->ptMinTrackSize.y = px(window->minHeight, dpi);
      return 0;
    }

    case WM_SIZE: {
      const int width = LOWORD(lparam);
      const int height = HIWORD(lparam);
      if (width > 0 && height > 0) {
        state->width = width;
        state->height = height;
        resizeOffscreen(state->offscreen, handle, width, height);
        window->dispatchResize(width, height);
        repaint(handle, state);
      }
      return 0;
    }

    case WM_DPICHANGED: {
      // 拖到另一块不同缩放的屏幕上：按系统给的新矩形重设，再重排。
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(handle, nullptr, suggested->left, suggested->top,
                   suggested->right - suggested->left,
                   suggested->bottom - suggested->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }

    case WM_ERASEBKGND:
      // 返回 1 表示「已擦除」：双缓冲负责铺底。这里什么都不做，否则会先刷
      // 一次系统背景色再被盖住，拖动时看得见闪。
      return 1;

    case WM_PAINT: {
      PAINTSTRUCT paint{};
      BeginPaint(handle, &paint);
      repaint(handle, state);
      EndPaint(handle, &paint);
      return 0;
    }

    case WM_MOUSEMOVE: {
      // 离开事件只在第一次进入时挂 TrackMouseEvent：不挂就永远收不到
      // WM_MOUSELEAVE，悬停态会卡住。
      TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle, 0};
      TrackMouseEvent(&track);
      window->mouseMove(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      return 0;
    }

    // ── 非客户区的移动也要送到视图树 ──
    //
    // 最大化按钮返回 `HTMAXBUTTON`（为了系统的贴靠浮层），而 `WM_NCHITTEST`
    // 一旦给出非客户区命中码，Windows 之后发的是 `WM_NCMOUSEMOVE` 而不是
    // `WM_MOUSEMOVE`——那条消息不处理，悬停态就永远不亮：鼠标划过最大化
    // 按钮毫无反应，看起来像控件坏了。
    //
    // 这里自己转成客户区坐标交给视图树（标题栏那一条已经在客户区里了，
    // 所以换算就是减去窗口原点）。只做 hover，不接点击——点击由
    // WM_NCLBUTTONDOWN/UP 与系统的 HTCAPTION 各自处理。
    //
    // **`TME_NONCLIENT` 不能省。** 早先这里照抄了客户区那段
    // `TrackMouseEvent({TME_LEAVE})`，而 `TME_LEAVE` 监听的是「离开**客户区**」。
    // 最大化按钮在命中测试里是 `HTMAXBUTTON`（非客户区），所以挂上它的下一条
    // 消息就是 `WM_MOUSELEAVE`——刚设上的 hover 立刻被清掉。症状正是用户报的
    // 「最大化按钮移上去背景不变色」，而最小化/关闭按钮（客户区里的）是好的。
    case WM_NCMOUSEMOVE: {
      POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      ScreenToClient(handle, &point);
      TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT,
                            handle, 0};
      TrackMouseEvent(&track);
      window->mouseMove(point.x, point.y);
      return 0;
    }

    // 离开非客户区（比如从最大化按钮移到标题栏空白，或移出窗口）。
    // 不处理的话最后一次 hover 会留在那个按钮上，直到下次重画。
    case WM_NCMOUSELEAVE:
      window->mouseLeave();
      return 0;

    case WM_MOUSELEAVE:
      window->mouseLeave();
      return 0;

    case WM_LBUTTONDOWN: {
      SetFocus(handle);
      window->mouseDown(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      // 立刻重画：否则按下去没有反馈，观感像卡住。
      repaint(handle, state);
      return 0;
    }

    case WM_LBUTTONUP: {
      window->mouseUp(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      repaint(handle, state);
      return 0;
    }

    case WM_CHAR: {
      // wparam 已是 UTF-16 码元；转成 UTF-8 交给脚本。代理对（emoji）会分两次
      // 到达，这里按单个码元转——拼起来是调用方的事。
      const wchar_t unit = static_cast<wchar_t>(wparam);
      if (unit >= 0x20 || unit == L'\t') {
        const std::wstring one(1, unit);
        const int needed = WideCharToMultiByte(CP_UTF8, 0, one.c_str(), 1,
                                              nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
          std::string utf8(static_cast<std::size_t>(needed), '\0');
          WideCharToMultiByte(CP_UTF8, 0, one.c_str(), 1, &utf8[0], needed,
                              nullptr, nullptr);
          if (window->textInput(utf8)) repaint(handle, state);
        }
      }
      return 0;
    }

    case WM_KEYDOWN: {
      const char* name = nullptr;
      switch (wparam) {
        case VK_BACK: name = "Backspace"; break;
        case VK_RETURN: name = "Return"; break;
        case VK_ESCAPE: name = "Escape"; break;
        case VK_TAB: name = "Tab"; break;
        case VK_DELETE: name = "Delete"; break;
        case VK_HOME: name = "Home"; break;
        case VK_END: name = "End"; break;
        case VK_LEFT: name = "Left"; break;
        case VK_RIGHT: name = "Right"; break;
        case VK_UP: name = "Up"; break;
        case VK_DOWN: name = "Down"; break;
        default: break;
      }
      if (name != nullptr) {
        // 返回 true 表示有人消费了：那样才重画（否则给了普通键也重画一次，
        // 白白多一帧）。
        if (window->keyDown(name)) repaint(handle, state);
        return 0;
      }
      break;
    }

    case WM_TIMER:
      window->timerFired(static_cast<unsigned>(wparam));
      repaint(handle, state);
      return 0;

    case WM_CLOSE:
      window->dispatchClose();
      return 0;

    // WM_DESTROY 在上面（`state->window` 为空时也要处理），这里不再重复。

    default:
      break;
  }
  return DefWindowProcW(handle, message, wparam, lparam);
}

// 注册窗口类。第二次建窗口时类已存在，那是可以接受的成功。
bool registerClass(HINSTANCE instance) {
  WNDCLASSEXW klass = {};
  klass.cbSize = sizeof(klass);
  // CS_DBLCLKS：双击标题栏最大化要靠它，否则系统不产生 DBLCLK 消息。
  // CS_HREDRAW/CS_VREDRAW：尺寸变化时整窗重画（我们本来也整帧重画）。
  klass.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
  klass.lpfnWndProc = &windowProc;
  klass.hInstance = instance;
  klass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
  klass.lpszClassName = kWindowClass;
  if (RegisterClassExW(&klass) != 0) return true;
  return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

// ── 对外接口 ──

bool createWindow(Window* window) {
  // 绘制后端要先起来：文本度量与位图都在它那边。
  if (!ensureRuntime()) return false;

  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!registerClass(instance)) return false;

  const DWORD style = windowStyle(window);

  RECT rect{0, 0, px(window->initialWidth, 96), px(window->initialHeight, 96)};
  AdjustWindowRectEx(&rect, style, FALSE, 0);
  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;

  const std::wstring title = toWide(window->title);
  HWND handle = CreateWindowExW(0, kWindowClass, title.c_str(), style,
                                CW_USEDEFAULT, CW_USEDEFAULT, width, height,
                                nullptr, nullptr, instance, nullptr);
  if (handle == nullptr) return false;

  auto* state = new (std::nothrow) WindowState();
  if (state == nullptr) {
    DestroyWindow(handle);
    return false;
  }
  state->window = window;
  state->handle = handle;
  SetPropW(handle, kStateProp, state);

  RECT client{};
  GetClientRect(handle, &client);
  state->width = client.right - client.left;
  state->height = client.bottom - client.top;

  state->offscreen = createOffscreen(handle);
  resizeOffscreen(state->offscreen, handle, state->width, state->height);

  window->setNativeHandle(handle);
  applyFrame(handle, window);
  // 图标要在显示之前设好：否则任务栏会先用 exe 的嵌入图标画一下，再换成
  // 我们这张，看得出闪。
  if (window->icon) setWindowIcon(handle, window->icon->platformHandle());

  // 先显示：一个建好但看不见的窗口没办法验证布局对不对。show() 与 create()
  // 都走这里，差别只在要不要进消息循环。
  ShowWindow(handle, SW_SHOW);
  UpdateWindow(handle);
  repaint(handle, state);
  return true;
}

int runLoop(void* handle) {
  HWND window = static_cast<HWND>(handle);
  WindowState* state = stateOf(window);
  if (state == nullptr) return 1;

  state->looping = true;
  MSG message;
  while (state->running && GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  // WM_QUIT 之后可能还压着几条消息（PostQuitMessage 之后仍能 Dispatch）。
  // 把它们消化掉，否则下一次 GetMessage 会立刻返回 0，而窗口已经没了。
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  state->looping = false;

  // 收尾：位图与 DC 在窗口销毁之后释放——销毁期间系统可能补一次 WM_PAINT，
  // 那时它们还在用。到这里窗口一定已经销毁了（`running` 由 WM_DESTROY 清）。
  destroyState(state);
  return 0;
}

void closeWindow(void* handle) {
  if (handle == nullptr) return;
  HWND window = static_cast<HWND>(handle);
  WindowState* state = stateOf(window);

  // 先把窗口对象摘掉再销毁：DestroyWindow 会**同步**派发 WM_DESTROY，
  // 那时窗口过程还在查 state->window。
  if (state != nullptr) state->window = nullptr;
  DestroyWindow(window);

  // 消息循环在跑时，状态**必须**留给 runLoop 释放——它还在循环条件里读
  // `state->running`。在这里 delete 会让 runLoop 接着用一个已释放的指针
  // （症状是随机的栈帧错误，或者一个 WER「程序已停止工作」对话框）。
  //
  // 没人跑消息循环时（`create()` 之后直接 `close()`）这里就是唯一的收尾点，
  // 否则位图与 DC 会漏。
  if (state != nullptr && !state->looping) destroyState(state);
}

// 按字段重算样式。为什么需要它：`win.system_frame = False` 写在一行里，而
// 它的效果必须在一行之后可见——否则脚本得把设置挪到 show() 之前，那是
// **顺序依赖**，而顺序依赖正是属性驱动要消灭的东西。
void applyFrame(void* handle, Window* window) {
  if (handle == nullptr || window == nullptr) return;
  HWND hwnd = static_cast<HWND>(handle);
  const DWORD style = windowStyle(window);
  const DWORD current = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
  if (current == style) return;
  SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(style));
  // SWP_FRAMECHANGED 让系统重算非客户区并发一次 WM_NCCALCSIZE——那条消息
  // 才是真正把标题栏划进客户区的地方。
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                   SWP_NOACTIVATE);
  RECT client{};
  GetClientRect(hwnd, &client);
  WindowState* state = stateOf(hwnd);
  if (state != nullptr) {
    state->width = client.right - client.left;
    state->height = client.bottom - client.top;
    resizeOffscreen(state->offscreen, hwnd, state->width, state->height);
  }
  repaint(hwnd, stateOf(hwnd));
}

void setWindowIcon(void* handle, void* platformIconHandle) {
  if (handle == nullptr) return;
  HWND hwnd = static_cast<HWND>(handle);
  WindowState* state = stateOf(hwnd);
  // 先设新的（大图标给 Alt+Tab，小图标给标题栏），再销毁旧的：顺序反了会
  // 让窗口瞬间持有已销毁的 HICON。
  if (platformIconHandle != nullptr) {
    SendMessageW(hwnd, WM_SETICON, ICON_BIG,
                 reinterpret_cast<LPARAM>(platformIconHandle));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
                 reinterpret_cast<LPARAM>(platformIconHandle));
  }
  if (state != nullptr) {
    if (state->icon != nullptr) destroyPlatformIcon(state->icon);
    state->icon = platformIconHandle;
  }
}

void clientSize(void* handle, int* width, int* height, int* dpi) {
  HWND window = static_cast<HWND>(handle);
  RECT client{};
  GetClientRect(window, &client);
  if (width != nullptr) *width = client.right - client.left;
  if (height != nullptr) *height = client.bottom - client.top;
  if (dpi != nullptr) {
    // GetDpiForWindow 只有 Win10 1607+ 的 SDK 才有。用 GetDeviceCaps 兜底比
    // #if 更简单，而且行为一致。
    UINT value = 96;
    HDC screen = GetDC(window);
    if (screen != nullptr) {
      value = static_cast<UINT>(GetDeviceCaps(screen, LOGPIXELSY));
      ReleaseDC(window, screen);
    }
    *dpi = static_cast<int>(value > 0 ? value : 96);
  }
}

void setTitle(void* handle, const std::string& utf8Title) {
  SetWindowTextW(static_cast<HWND>(handle), toWide(utf8Title).c_str());
}

// 非客户区内边距。为什么自己算而不是问 `GetClientRect` 与窗口矩形之差：
// 那两者之差包含了「最大化时外扩到屏幕外」的那 8 像素，算出来的不是边框。
// 这里用 `WM_NCCALCSIZE` 的**同一条消息**问系统「你会扣多少」——它给出的
// 答案与真正生效的那次调用一致，包括 DWM 在 150% DPI 上补的那一位。
void frameInsets(void* handle, int* left, int* top, int* right, int* bottom) {
  int l = 0, t = 0, r = 0, b = 0;
  HWND hwnd = static_cast<HWND>(handle);
  if (hwnd != nullptr) {
    // 以窗口矩形为基准问系统「客户区会从哪开始」。最大化时窗口外扩到屏幕外，
    // 那时客户区等于工作区，四条边都会算出 8——所以先还原成正常尺寸再问，
    // 否则「最大化窗口的边框」这个读数没有意义。
    RECT window{};
    GetWindowRect(hwnd, &window);
    RECT client = window;
    if (SendMessageW(hwnd, WM_NCCALCSIZE, FALSE,
                     reinterpret_cast<LPARAM>(&client)) == 0) {
      l = client.left - window.left;
      t = client.top - window.top;
      r = window.right - client.right;
      b = window.bottom - client.bottom;
    }
  }
  if (left != nullptr) *left = l;
  if (top != nullptr) *top = t;
  if (right != nullptr) *right = r;
  if (bottom != nullptr) *bottom = b;
}

void invalidate(void* handle) {
  InvalidateRect(static_cast<HWND>(handle), nullptr, FALSE);
}

void toggleMaximize(void* handle) {
  HWND window = static_cast<HWND>(handle);
  ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
}

void minimize(void* handle) {
  ShowWindow(static_cast<HWND>(handle), SW_MINIMIZE);
}

bool isMaximized(void* handle) {
  if (handle == nullptr) return false;
  return IsZoomed(static_cast<HWND>(handle)) != FALSE;
}

void setTimer(void* handle, unsigned id, int milliseconds) {
  SetTimer(static_cast<HWND>(handle), static_cast<UINT_PTR>(id),
           static_cast<UINT>(milliseconds), nullptr);
}

void killTimer(void* handle, unsigned id) {
  KillTimer(static_cast<HWND>(handle), static_cast<UINT_PTR>(id));
}

// 读自己。`GetModuleFileNameW` 是内核记录的真实映像路径——argv[0] 可能是
// 相对路径、可能没有扩展名、从快捷方式启动时还可能是别的东西。
bool readSelfImage(std::vector<std::uint8_t>* out) {
  if (out == nullptr) return false;
  out->clear();

  std::vector<wchar_t> path(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                            static_cast<DWORD>(path.size()));
    if (length == 0) return false;
    // 返回值等于缓冲区大小：路径被截断了，换个大一倍的再问。
    // 注意**不要** resize 到 length——那样会把结尾的 L'\0' 也截掉，
    // 后面 CreateFileW 读到的就不是一个字符串了。
    if (static_cast<std::size_t>(length) < path.size()) break;
    path.resize(path.size() * 2);
  }

  HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0) {
    CloseHandle(file);
    return false;
  }
  out->resize(static_cast<std::size_t>(size.QuadPart));
  std::size_t done = 0;
  while (done < out->size()) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(
        (out->size() - done) > 0x10000000 ? 0x10000000 : (out->size() - done));
    if (!ReadFile(file, out->data() + done, want, &got, nullptr) || got == 0) {
      CloseHandle(file);
      out->clear();
      return false;
    }
    done += got;
  }
  CloseHandle(file);
  return true;
}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#else

// 非 Windows：没有窗口实现。所有入口返回失败，调用方报「不支持这个平台」。
#include <cstdlib>
#include <cstdint>
#include <vector>

namespace aipy {
namespace ui {
namespace native {

bool createWindow(Window*) { return false; }
int runLoop(void*) { return 1; }
void closeWindow(void*) {}
void applyFrame(void*, Window*) {}
void setWindowIcon(void*, void*) {}
void frameInsets(void*, int* left, int* top, int* right, int* bottom) {
  if (left != nullptr) *left = 0;
  if (top != nullptr) *top = 0;
  if (right != nullptr) *right = 0;
  if (bottom != nullptr) *bottom = 0;
}
void clientSize(void*, int* width, int* height, int* dpi) {
  if (width != nullptr) *width = 0;
  if (height != nullptr) *height = 0;
  if (dpi != nullptr) *dpi = 96;
}
void setTitle(void*, const std::string&) {}
void invalidate(void*) {}
void toggleMaximize(void*) {}
void minimize(void*) {}
bool isMaximized(void*) { return false; }
void setTimer(void*, unsigned, int) {}
void killTimer(void*, unsigned) {}
// 非 Windows 上还没有自读映像的实现。返回 false 让调用方报「找不到资源」，
// 而不是让脚本拿到一份空数据去解析。
bool readSelfImage(std::vector<std::uint8_t>*) { return false; }

}  // namespace native
}  // namespace ui
}  // namespace aipy

#endif
