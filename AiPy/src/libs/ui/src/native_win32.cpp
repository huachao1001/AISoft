// Win32 后端：建窗口、翻译消息、GDI+ 绘制。
//
// ── 全线宽字符 API ──
//
// 脚本里的文本是 UTF-8，而 ANSI 版 API（CreateWindowExA 等）按系统代码页
// 解释，中文用户名、中文标题都会失败或乱码。所以这里一律 W 版，UTF-8 只在
// 进出脚本的边界上转换。
//
// ── 保留系统外框，只把标题栏划给客户区 ──
//
// 样式保留 `WS_CAPTION | WS_THICKFRAME`，只在 `WM_NCCALCSIZE` 里把标题栏那
// 一条划进客户区。这样投影、圆角、贴边吸附、边缘缩放全部由系统提供，我们只
// 需自绘内容。
//
// 不要改成 `WS_POPUP` 全自绘：上面那些都要自己重做，而它们正是用户对「一个
// 窗口」的全部肌肉记忆。
#include "native.h"

#include <algorithm>
#include <string>
#include <vector>

#if defined(_WIN32)

#include <windows.h>
// GDI+ 的头要用 objidl.h 里的 IStream，而 WIN32_LEAN_AND_MEAN 把 ole2.h
// 排除了，所以必须先自己 include 它——否则 GdiplusFlat.h 里几十个
// 「未定义的标识符 IStream」。
#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>

#pragma comment(lib, "gdiplus.lib")

namespace aipy {
namespace ui {
namespace native {
namespace {

constexpr const wchar_t* kWindowClass = L"AiPyUiWindow";
constexpr const wchar_t* kStateProp = L"AiPyUiState";

// ── UTF-8 ⇄ UTF-16 ──
//
// 不复用 fsutil 里的那份：那语义上是「路径转换」，这里要的是「界面文本」，
// 两者将来可能分道（界面要做 IDN 归一之类）。重复几十字节，换两个库各自演进。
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

std::string toUtf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                         static_cast<int>(wide.size()), nullptr, 0,
                                         nullptr, nullptr);
  if (needed <= 0) return std::string();
  std::string narrow(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &narrow[0], needed, nullptr, nullptr);
  return narrow;
}

int scaleFor(int dpi) { return dpi <= 0 ? 96 : dpi; }
int px(int design, int dpi) {
  return static_cast<int>(static_cast<long long>(design) * scaleFor(dpi) / 96);
}

// ── GDI+ 生命周期 ──
//
// GdiplusStartup 每进程一次。多个窗口各自 startup/shutdown 会互相踩（后一个
// shutdown 把前一个的 token 弄失效）。
ULONG_PTR g_token = 0;
bool g_started = false;

// 进程退出时收尾。放在 atexit 而不是「最后一个窗口销毁时」：窗口关掉之后
// 脚本可能还要写文件、弹诊断，那时不该把 GDI+ 拆掉——而拆早了任何一次文本
// 度量都会崩。
void shutdownGdiplus() {
  if (!g_started) return;
  Gdiplus::GdiplusShutdown(g_token);
  g_token = 0;
  g_started = false;
}

Gdiplus::Color toGdi(Color color) {
  // 我们的 Color 是 0xAARRGGBB；GDI+ 的构造函数参数顺序也是 a,r,g,b。
  return Gdiplus::Color(static_cast<BYTE>((color >> 24) & 0xFF),
                        static_cast<BYTE>((color >> 16) & 0xFF),
                        static_cast<BYTE>((color >> 8) & 0xFF),
                        static_cast<BYTE>(color & 0xFF));
}

BYTE alphaOf(Color color) { return static_cast<BYTE>((color >> 24) & 0xFF); }

// 字体族：优先中文界面字体，退回系统默认。
//
// 为什么写死几个候选：`FontFamily(L"Segoe UI")` 在只装了中文语言包的机器上
// 建不出来（GDI+ 会返回失败，字体退化成默认），字号看起来偏小。微软雅黑是
// Windows 7 之后的中文界面标准字体，先试它。
const wchar_t* pickFamily() {
  static const wchar_t* kCandidates[] = {L"Microsoft YaHei UI",
                                         L"Microsoft YaHei", L"Segoe UI",
                                         L"SimSun"};
  static const wchar_t* chosen = nullptr;
  if (chosen != nullptr) return chosen;
  for (const wchar_t* candidate : kCandidates) {
    Gdiplus::FontFamily family(candidate);
    if (family.IsAvailable()) {
      chosen = candidate;
      return chosen;
    }
  }
  chosen = L"Segoe UI";
  return chosen;
}

// 像素字号 → GDI+ 的磅值。
//
// 这是个经典错位：GDI+ 的 Font 用磅（1/72 英寸），而设计值给的是 96 DPI 下的
// 像素。直接拿像素当磅会让字看着小 25%。
Gdiplus::REAL pointsFor(int pixelSize) {
  return static_cast<Gdiplus::REAL>(pixelSize) * 72.0f / 96.0f;
}

// ── 画布的 GDI+ 实现 ──

class GdiplusCanvas : public Canvas {
 public:
  explicit GdiplusCanvas(Gdiplus::Graphics* graphics) : graphics_(graphics) {}

  void fillRect(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillRectangle(&brush, area.left, area.top, area.width(), area.height());
  }

  void fillRoundRect(const Rect& area, int radius, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    // radius <= 0 时退化成直角：调用方可能把 borderRadius 设为 0。
    const int arc = std::min({std::max(0, radius) * 2, area.width(), area.height()});
    if (arc <= 0) {
      fillRect(area, color);
      return;
    }
    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::GraphicsPath path;
    addRoundRect(path, area, arc);
    graphics_->FillPath(&brush, &path);
  }

  void strokeRoundRect(const Rect& area, int radius, int thickness,
                       Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0 || thickness <= 0) return;
    Gdiplus::Pen pen(toGdi(color), static_cast<Gdiplus::REAL>(thickness));
    // 描边往内收半个线宽，否则线会压到相邻视图上。
    const int half = thickness / 2;
    Rect box = area.inset(half, half, half, half);
    if (box.isEmpty()) return;

    const int arc = std::min({std::max(0, radius) * 2, box.width(), box.height()});
    if (arc <= 0) {
      graphics_->DrawRectangle(&pen, box.left, box.top, box.width(), box.height());
      return;
    }
    Gdiplus::GraphicsPath path;
    addRoundRect(path, box, arc);
    graphics_->DrawPath(&pen, &path);
  }

  void drawLine(int x1, int y1, int x2, int y2, int thickness,
                Color color) override {
    if (alphaOf(color) == 0 || thickness <= 0) return;
    Gdiplus::Pen pen(toGdi(color), static_cast<Gdiplus::REAL>(thickness));
    graphics_->DrawLine(&pen, x1, y1, x2, y2);
  }

  void drawText(const std::string& utf8, const Rect& box, Color color,
                int fontSize, bool bold, int align) override {
    if (utf8.empty() || box.isEmpty() || alphaOf(color) == 0) return;
    const std::wstring wide = toWide(utf8);
    if (wide.empty()) return;

    Gdiplus::Font font(pickFamily(), pointsFor(fontSize),
                       bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                       Gdiplus::UnitPoint);
    if (!font.IsAvailable()) return;
    Gdiplus::SolidBrush brush(toGdi(color));

    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetAlignment(align == 1 ? Gdiplus::StringAlignmentCenter
                                   : (align == 2 ? Gdiplus::StringAlignmentFar
                                                 : Gdiplus::StringAlignmentNear));
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    // 不裁字：超出 box 的文本仍要画出来（调用方已用 pushClip 控范围）。
    // 让 GDI+ 自己截断会把「最后一行只差一个像素」变成「整个字没了」。
    format.SetTrimming(Gdiplus::StringTrimmingNone);

    const Gdiplus::RectF layout(
        static_cast<Gdiplus::REAL>(box.left), static_cast<Gdiplus::REAL>(box.top),
        static_cast<Gdiplus::REAL>(box.width()), static_cast<Gdiplus::REAL>(box.height()));
    graphics_->DrawString(wide.c_str(), static_cast<INT>(wide.size()), &font,
                          layout, &format, &brush);
  }

  void fillEllipse(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillEllipse(&brush, area.left, area.top, area.width(), area.height());
  }

  void pushClip(const Rect& area) override {
    states_.push_back(graphics_->Save());
    if (area.isEmpty()) {
      // 空裁剪：initon 成「什么都不画」。GDI+ 里宽高 0 的 SetClip 行为未定义，
      // 所以给一个空的矩形区域（坐标在窗口外）。
      graphics_->SetClip(Gdiplus::Rect(0, 0, 0, 0), Gdiplus::CombineModeIntersect);
      return;
    }
    graphics_->SetClip(Gdiplus::Rect(area.left, area.top, area.width(), area.height()),
                       Gdiplus::CombineModeIntersect);
  }

  void popClip() override {
    if (states_.empty()) return;
    graphics_->Restore(states_.back());
    states_.pop_back();
  }

  void translate(int dx, int dy) override {
    graphics_->TranslateTransform(static_cast<Gdiplus::REAL>(dx),
                                  static_cast<Gdiplus::REAL>(dy));
  }

 private:
  // 四段弧 + 四条直线。用整型半径避免弧与直线接缝处露白（GDI+ 的浮点弧在
  // 小数坐标上会留半个像素的缝）。
  static void addRoundRect(Gdiplus::GraphicsPath& path, const Rect& area, int arc) {
    const Gdiplus::REAL x = static_cast<Gdiplus::REAL>(area.left);
    const Gdiplus::REAL y = static_cast<Gdiplus::REAL>(area.top);
    const Gdiplus::REAL w = static_cast<Gdiplus::REAL>(area.width());
    const Gdiplus::REAL h = static_cast<Gdiplus::REAL>(area.height());
    const Gdiplus::REAL d = static_cast<Gdiplus::REAL>(arc);
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
  }

  Gdiplus::Graphics* graphics_;
  std::vector<Gdiplus::GraphicsState> states_;
};

// ── 窗口状态 ──

struct WindowState {
  Window* window = nullptr;
  HWND handle = nullptr;
  HDC memoryDc = nullptr;
  HBITMAP bitmap = nullptr;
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
};

// 从 HWND 取回 WindowState。用 SetProp 而不是全局 map：窗口销毁时属性自动
// 清掉，没有「忘了 erase」导致的悬垂指针。
WindowState* stateOf(HWND handle) {
  return static_cast<WindowState*>(GetPropW(handle, kStateProp));
}

// 释放一份窗口状态。只由「窗口已经销毁、消息循环也已经退出」的两处调用，
// 所以不需要幂等——但也不做 RemovePropW：窗口销毁时系统已经把属性摘掉了，
// 而此刻那个 HWND 值理论上可能被复用给别的窗口，再去摘会摘错人。
void destroyState(WindowState* state) {
  if (state == nullptr) return;
  if (state->window != nullptr) state->window->setNativeHandle(nullptr);
  state->window = nullptr;
  if (state->bitmap != nullptr) DeleteObject(state->bitmap);
  if (state->memoryDc != nullptr) DeleteDC(state->memoryDc);
  state->bitmap = nullptr;
  state->memoryDc = nullptr;
  delete state;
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

// 客户区尺寸变化时重建离屏位图。
void recreateBacking(HDC referenceDc, WindowState* state) {
  if (state->width <= 0 || state->height <= 0) return;
  if (state->bitmap != nullptr) {
    if (state->memoryDc != nullptr) SelectObject(state->memoryDc, nullptr);
    DeleteObject(state->bitmap);
    state->bitmap = nullptr;
  }
  state->bitmap = CreateCompatibleBitmap(referenceDc, state->width, state->height);
  if (state->bitmap == nullptr || state->memoryDc == nullptr) return;
  SelectObject(state->memoryDc, state->bitmap);
}

// 整窗重画。
void repaint(HWND handle, WindowState* state) {
  if (state == nullptr || state->window == nullptr) return;
  if (state->memoryDc == nullptr || state->bitmap == nullptr) return;

  // 双缓冲：先画到内存位图，再一次性 BitBlt。直接画窗口 DC 会在
  // WM_ERASEBKGND 与 WM_PAINT 之间闪一下黑。
  {
    Gdiplus::Graphics graphics(state->memoryDc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    GdiplusCanvas canvas(&graphics);
    state->window->paintInto(canvas);
  }

  HDC windowDc = GetDC(handle);
  if (windowDc != nullptr) {
    BitBlt(windowDc, 0, 0, state->width, state->height, state->memoryDc, 0, 0, SRCCOPY);
    ReleaseDC(handle, windowDc);
  }
}

// ── WM_NCHITTEST 的实现 ──
//
// 这里是「属性驱动」与系统之间的桥。三条属性各自映射成系统的命中码：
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

  // 1) 先问视图树：它声明了什么系统行为。
  const Hit declared = window->hitTest(client.x, client.y);
  if (declared != Hit::kClient) {
    // 声明了系统行为，但若那一点上有要交互的控件，仍要留成客户区——否则
    // 按钮点不动（整个标题栏会把它吃掉）。
    if (!window->wantsPointer(client.x, client.y)) return hitCode(declared);
  }

  // 2) 没人声明时按窗口边框处理：贴着客户区外沿的几像素交给缩放。
  //    只有 systemFrame 为真（保留系统外框）时才做——无边框窗口的缩放必须
  //    显式用 resize 属性声明，那是刻意的（无边框时用户不知道边界在哪）。
  if (window->systemFrame && window->resizable) {
    const int border = px(4, window->dpi());
    const Size size = window->clientSize();
    const bool left = client.x < border;
    const bool right = client.x >= size.width - border;
    const bool top = client.y < border;
    const bool bottom = client.y >= size.height - border;
    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;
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
  //
  // 所以这三个消息不看 `window`，只要 state 还在就处理。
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
    // 把标题栏整条划进客户区（然后自己画）。左右与底部边框仍是非客户区，
    // 系统照常绘制边框、阴影并处理缩放。
    case WM_NCCALCSIZE:
      if (wparam == TRUE) return 0;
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
        HDC screen = GetDC(handle);
        recreateBacking(screen, state);
        ReleaseDC(handle, screen);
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
        if (window->textInput(toUtf8(one))) repaint(handle, state);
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

bool ensureRuntime() {
  if (g_started) return true;
  Gdiplus::GdiplusStartupInput input;
  if (Gdiplus::GdiplusStartup(&g_token, &input, nullptr) != Gdiplus::Ok) {
    return false;
  }
  g_started = true;
  std::atexit(&shutdownGdiplus);
  return true;
}

bool createWindow(Window* window) {
  if (!ensureRuntime()) return false;

  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!registerClass(instance)) return false;

  // 保留 WS_CAPTION（DWM 靠它给投影与系统圆角），再在 WM_NCCALCSIZE 里把
  // 标题栏那一条收回客户区。WS_CLIPCHILDREN 让重画不闪。
  DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  if (window->resizable) style |= WS_THICKFRAME;
  if (window->minimizable) style |= WS_MINIMIZEBOX;
  if (window->maximizable) style |= WS_MAXIMIZEBOX;
  if (!window->systemFrame) {
    style = WS_POPUP | WS_CLIPCHILDREN;
    if (window->resizable) style |= WS_THICKFRAME;
    if (window->minimizable) style |= WS_MINIMIZEBOX;
    if (window->maximizable) style |= WS_MAXIMIZEBOX;
    if (window->maximizable || window->minimizable) style |= WS_SYSMENU;
  }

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

  HDC screen = GetDC(handle);
  state->memoryDc = CreateCompatibleDC(screen);
  recreateBacking(screen, state);
  ReleaseDC(handle, screen);

  window->setNativeHandle(handle);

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

void setTimer(void* handle, unsigned id, int milliseconds) {
  SetTimer(static_cast<HWND>(handle), static_cast<UINT_PTR>(id),
           static_cast<UINT>(milliseconds), nullptr);
}

void killTimer(void* handle, unsigned id) {
  KillTimer(static_cast<HWND>(handle), static_cast<UINT_PTR>(id));
}

Size measureText(const std::string& utf8, int pixelSize, bool bold) {
  const int fallback = lineHeight(pixelSize, bold);
  if (utf8.empty()) return Size{0, fallback};
  if (!ensureRuntime()) return Size{0, fallback};

  const std::wstring wide = toWide(utf8);
  if (wide.empty()) return Size{0, fallback};

  // GDI+ 的 MeasureString 需要一个 Graphics；用 1x1 位图当目标，它不画任何
  // 东西，只量。代价是每次建一个 Bitmap，所以 measureTextSize 只在布局里按
  // 控件调用，不在逐字符循环里用。
  Gdiplus::Bitmap bitmap(1, 1, PixelFormat32bppARGB);
  Gdiplus::Graphics graphics(&bitmap);
  Gdiplus::Font font(pickFamily(), pointsFor(pixelSize),
                     bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                     Gdiplus::UnitPoint);
  if (!font.IsAvailable()) return Size{0, fallback};

  Gdiplus::StringFormat format;
  format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::RectF box;
  Gdiplus::RectF measured;
  graphics.MeasureString(wide.c_str(), static_cast<INT>(wide.size()), &font, box,
                         &format, &measured);
  // 向上取整：宽了只是留白，窄了会把最后一个字裁掉。
  return Size{static_cast<int>(measured.Width + 0.999f),
              static_cast<int>(measured.Height + 0.999f)};
}

int lineHeight(int pixelSize, bool bold) {
  // 行高用一个固定比例而不是每次都问 GDI+：布局阶段每行都问一次会明显变慢
  // （每次都要建 Bitmap + Graphics）。1.45 倍是微软雅黑在 96 DPI 下的自然行距。
  (void)bold;
  return static_cast<int>(pixelSize * 1.45f + 0.5f);
}

// 读自己。`GetModuleFileNameW` 是内核记录的真实映像路径——argv[0] 可能是
// 相对路径、可能没有扩展名、从快捷方式启动时还可能是别的东西。
bool readSelfImage(std::vector<std::uint8_t>* out) {
  if (out == nullptr) return false;
  out->clear();

  std::vector<wchar_t> path(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(
        nullptr, path.data(), static_cast<DWORD>(path.size()));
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

// 非 Windows：没有实现。所有入口返回失败，调用方报「不支持这个平台」。
#include <cstdlib>

namespace aipy {
namespace ui {
namespace native {

bool ensureRuntime() { return false; }
bool createWindow(Window*) { return false; }
int runLoop(void*) { return 1; }
void closeWindow(void*) {}
void clientSize(void*, int* width, int* height, int* dpi) {
  if (width != nullptr) *width = 0;
  if (height != nullptr) *height = 0;
  if (dpi != nullptr) *dpi = 96;
}
void setTitle(void*, const std::string&) {}
void invalidate(void*) {}
void toggleMaximize(void*) {}
void minimize(void*) {}
void setTimer(void*, unsigned, int) {}
void killTimer(void*, unsigned) {}
Size measureText(const std::string&, int pixelSize, bool bold) {
  return Size{0, lineHeight(pixelSize, bold)};
}
int lineHeight(int pixelSize, bool) {
  return static_cast<int>(pixelSize * 1.45f + 0.5f);
}
// 非 Windows 上还没有自读映像的实现。返回 false 让调用方报「找不到资源」，
// 而不是让脚本拿到一份空数据去解析。
bool readSelfImage(std::vector<std::uint8_t>*) { return false; }

}  // namespace native
}  // namespace ui
}  // namespace aipy

#endif
