// 绘制后端的 GDI+ 实现：Canvas、离屏目标、文本度量、图片解码。
//
// ── 为什么从 native_win32.cpp 里拆出来 ──
//
// 「窗口」与「绘制」是两种不同的平台能力，换平台时不一定一起换：一个平台
// 可以是 Win32 窗口 + GDI+ 绘制，也可以是 Win32 窗口 + Skia 绘制（那样字体
// 渲染更好）。拆开之后 `native_win32.cpp` 里连一个 `HDC` 都不该出现——它只
// 管 HWND 与消息循环。
//
// 判据在编译上：这个文件是唯一 include `<gdiplus.h>` 的地方。别处出现它，
// 就说明绘制细节漏进了窗口层或纯 C++ 层。
//
// ── 不写 `using namespace Gdiplus` ──
//
// GDI+ 的 `Color` / `Point` / `Rect` / `Size` 与本库同名。加了 using 之后
// 每一处都得靠参数个数消歧，而那种代码读起来像猜谜。所以一律写全名。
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
// WIC 解 PNG/JPG。GDI+ 自带的 LoadImage 对内存流与 ICO 多尺寸支持不全，
// 而图标恰好是「带 alpha 的小图」，WIC 的转换器能把任意格式规整成 32bpp。
#include <wincodec.h>
#include <wrl/client.h>
// SHCreateMemStream：把一段内存包成 IStream 给 WIC。它在 shlwapi.h 里。
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace aipy {
namespace ui {
namespace native {
namespace {

using Microsoft::WRL::ComPtr;

// ── GDI+ 生命周期 ──
//
// GdiplusStartup 每进程一次。多个窗口各自 startup/shutdown 会互相踩（后一个
// shutdown 把前一个的 token 弄失效）。
ULONG_PTR g_token = 0;
bool g_started = false;

// ── 为什么**不**调 GdiplusShutdown ──
//
// 一开始这里用 std::atexit(shutdownGdiplus) 收尾，结果是产物在退出时
// 0xC0000005。原因：texit 注册的处理函数与静态析构函数按**反序**跑，而
// GDI+ 收尾是运行期注册的，于是它先跑；随后脚本持有的 Icon（shared_ptr
// 里的 Gdiplus::Bitmap）被析构，Bitmap::~Bitmap 调进一个已经关掉的
// GDI+——崩在退出路径上，看起来像「打印完就崩」。
//
// 也不能挂在「最后一个窗口销毁时」：窗口关掉之后脚本还要打印、写文件，
// 那时任何一次文本度量都会崩。
//
// 所以干脆**不拆**：GDI+ 的全局状态就是几十 KB，进程退出时由系统回收。
// 少一个收尾函数，换掉一整类只在退出时出现的崩溃。

// ── UTF-8 ⇄ UTF-16 ──
//
// 这里自己有一份而不复用 native_win32.cpp 的：`drawText` 每帧每个文本控件
// 调一次，跨 `.obj` 调用在本项目（关 `/GL`）无法内联。二十行的转换换来
// 绘制路径上没有跨模块调用，值得。
//
// 两份副本的一致性由「都是同一个 Win32 API 调用」保证，而不是靠共享：它们
// 各自只有十几行，分叉风险远小于每帧多一次不可内联的调用。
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

// 图标字体：Win10 的 "Segoe MDL2 Assets"、Win11 的 "Segoe Fluent Icons"。
//
// 为什么不只试一个：Win11 装了 Fluent 也留着 MDL2，而精简版 Win10 可能只有
// MDL2。两个都试，挑第一个装了的。**都不在时返回 nullptr**——那是
// `drawGlyph` 说「画不了」的唯一条件，调用方据此退回手搓矢量。
const wchar_t* pickIconFamily() {
  static const wchar_t* kCandidates[] = {L"Segoe Fluent Icons",
                                          L"Segoe MDL2 Assets"};
  static const wchar_t* chosen = nullptr;
  static bool probed = false;
  if (probed) return chosen;
  probed = true;
  for (const wchar_t* candidate : kCandidates) {
    Gdiplus::FontFamily family(candidate);
    if (family.IsAvailable()) {
      chosen = candidate;
      return chosen;
    }
  }
  return nullptr;
}

// 像素字号 → GDI+ 的磅值。
//
// 这是个经典错位：GDI+ 的 Font 用磅（1/72 英寸），而设计值给的是 96 DPI 下的
// 像素。直接拿像素当磅会让字看着小 25%。
Gdiplus::REAL pointsFor(int pixelSize) {
  return static_cast<Gdiplus::REAL>(pixelSize) * 72.0f / 96.0f;
}

// 我们的 Path → GDI+ 的 GraphicsPath。
//
// ── 为什么要自己跟「当前点」──
//
// GDI+ 的 `AddLine(x1,y1,x2,y2)` 在起点与上一个点不重合时会**开始一个新
// 图形**——那样一条 `M 5 5 L 10 5 L 10 10` 会变成两段互不相连的线，描边时
// 转角处露出缺口。所以这里按 SVG 的语义自己维护当前点，每次都给完整的一笔。
//
// 二次贝塞尔没有对应的 `AddBezier`，按标准公式升成三次：
//   c1 = p0 + 2/3 (c - p0),  c2 = p2 + 2/3 (c - p2)
void toGdiPath(const Path& path, Gdiplus::GraphicsPath* out) {
  if (out == nullptr) return;
  float cx = 0.0f;
  float cy = 0.0f;
  bool started = false;

  for (const Path::Command& command : path.commands) {
    switch (command.kind) {
      case Path::Command::Kind::kMove:
        out->StartFigure();
        cx = command.x1;
        cy = command.y1;
        started = true;
        break;

      case Path::Command::Kind::kLine:
        if (!started) {
          out->StartFigure();
          cx = command.x1 - 1.0f;
          cy = command.y1;
          started = true;
        }
        out->AddLine(cx, cy, command.x1, command.y1);
        cx = command.x1;
        cy = command.y1;
        break;

      case Path::Command::Kind::kQuad: {
        if (!started) {
          out->StartFigure();
          cx = command.x1;
          cy = command.y1;
          started = true;
        }
        const float c1x = cx + (2.0f / 3.0f) * (command.x1 - cx);
        const float c1y = cy + (2.0f / 3.0f) * (command.y1 - cy);
        const float c2x = command.x2 + (2.0f / 3.0f) * (command.x1 - command.x2);
        const float c2y = command.y2 + (2.0f / 3.0f) * (command.y1 - command.y2);
        out->AddBezier(cx, cy, c1x, c1y, c2x, c2y, command.x2, command.y2);
        cx = command.x2;
        cy = command.y2;
        break;
      }

      case Path::Command::Kind::kCubic:
        if (!started) {
          out->StartFigure();
          cx = command.x1;
          cy = command.y1;
          started = true;
        }
        out->AddBezier(cx, cy, command.x1, command.y1, command.x2, command.y2,
                       command.x3, command.y3);
        cx = command.x3;
        cy = command.y3;
        break;

      case Path::Command::Kind::kClose:
        out->CloseFigure();
        break;
    }
  }
}

}  // namespace

}  // namespace native

// ── 位图载荷 ──
//
// 定义在 `aipy::ui`（不是 `native`）：`Canvas::drawImage` 按引用收它，而
// `Canvas` 是 `ui` 的契约。真正的成员必然是后端的类型（`Gdiplus::Bitmap`），
// 所以定义在这里意味着 `icon.cpp` 完全不必知道图形 API 是谁。
struct Image {
  Gdiplus::Bitmap* bitmap = nullptr;
  int width = 0;
  int height = 0;
};

namespace native {

// ── 画布的 GDI+ 实现 ──

class GdiplusCanvas : public Canvas {
 public:
  explicit GdiplusCanvas(Gdiplus::Graphics* graphics) : graphics_(graphics) {}

  void fillRect(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillRectangle(&brush, area.left, area.top, area.width(),
                             area.height());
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
      graphics_->DrawRectangle(&pen, box.left, box.top, box.width(),
                               box.height());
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
        static_cast<Gdiplus::REAL>(box.width()),
        static_cast<Gdiplus::REAL>(box.height()));
    graphics_->DrawString(wide.c_str(), static_cast<INT>(wide.size()), &font,
                          layout, &format, &brush);
  }

  void fillEllipse(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillEllipse(&brush, area.left, area.top, area.width(),
                           area.height());
  }

  // ── 任意路径 ──
  //
  // 用 GDI+ 的默认填充模式（FillModeAlternate，即奇偶规则）：齿轮的中心孔
  // 与外壳同向，奇偶规则才能挖空。非零环绕会让同向子路径互相填满，孔就没了。
  void fillPath(const Path& path, Color color) override {
    if (path.empty() || alphaOf(color) == 0) return;
    Gdiplus::GraphicsPath gdi;
    toGdiPath(path, &gdi);
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillPath(&brush, &gdi);
  }

  void strokePath(const Path& path, int thickness, Color color) override {
    if (path.empty() || alphaOf(color) == 0 || thickness <= 0) return;
    Gdiplus::GraphicsPath gdi;
    toGdiPath(path, &gdi);
    Gdiplus::Pen pen(toGdi(color), static_cast<Gdiplus::REAL>(thickness));
    // 圆头与圆角连接：图标是细线，方头在斜线上会显得被啃掉一格。
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    graphics_->DrawPath(&pen, &gdi);
  }

  // ── 位图 ──
  void drawImage(const Image& image, const Rect& area) override {
    if (area.isEmpty() || image.bitmap == nullptr) return;
    // 高质量双三次插值：图标被缩放时这是唯一能看的模式（最近邻有锯齿，
    // 线性会让细线糊掉）。
    graphics_->SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics_->DrawImage(image.bitmap, area.left, area.top, area.width(),
                         area.height());
  }

  // ── 系统图标字形 ──
  //
  // 返回 false 的两种情况：这台机器没装图标字体、或者 GDI+ 建不出这个字。
  // 两者都该让调用方退回手搓矢量。
  bool drawGlyph(int codepoint, const Rect& box, Color color,
                 int pixelSize) override {
    if (box.isEmpty() || alphaOf(color) == 0) return false;
    const wchar_t* family = pickIconFamily();
    if (family == nullptr) return false;

    Gdiplus::Font font(family, pointsFor(pixelSize),
                       Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    if (!font.IsAvailable()) return false;

    const wchar_t unit[2] = {static_cast<wchar_t>(codepoint), L'\0'};
    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentCenter);
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    const Gdiplus::RectF layout(
        static_cast<Gdiplus::REAL>(box.left), static_cast<Gdiplus::REAL>(box.top),
        static_cast<Gdiplus::REAL>(box.width()),
        static_cast<Gdiplus::REAL>(box.height()));
    graphics_->DrawString(unit, 1, &font, layout, &format, &brush);
    return true;
  }

  void pushClip(const Rect& area) override {
    states_.push_back(graphics_->Save());
    if (area.isEmpty()) {
      // 空裁剪：变成「什么都不画」。GDI+ 里宽高 0 的 SetClip 行为未定义，
      // 所以给一个空的矩形区域（坐标在窗口外）。
      graphics_->SetClip(Gdiplus::Rect(0, 0, 0, 0), Gdiplus::CombineModeIntersect);
      return;
    }
    graphics_->SetClip(
        Gdiplus::Rect(area.left, area.top, area.width(), area.height()),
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
  static void addRoundRect(Gdiplus::GraphicsPath& path, const Rect& area,
                           int arc) {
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

// ── 离屏目标 ──

struct Offscreen {
  HDC memoryDc = nullptr;
  HBITMAP bitmap = nullptr;
  int width = 0;
  int height = 0;
};

Offscreen* createOffscreen(void* windowHandle) {
  HWND window = static_cast<HWND>(windowHandle);
  auto* offscreen = new (std::nothrow) Offscreen();
  if (offscreen == nullptr) return nullptr;
  HDC screen = GetDC(window);
  offscreen->memoryDc = CreateCompatibleDC(screen);
  if (screen != nullptr) ReleaseDC(window, screen);
  return offscreen;
}

void destroyOffscreen(Offscreen* offscreen) {
  if (offscreen == nullptr) return;
  if (offscreen->bitmap != nullptr) {
    if (offscreen->memoryDc != nullptr) SelectObject(offscreen->memoryDc, nullptr);
    DeleteObject(offscreen->bitmap);
  }
  if (offscreen->memoryDc != nullptr) DeleteDC(offscreen->memoryDc);
  delete offscreen;
}

void resizeOffscreen(Offscreen* offscreen, void* windowHandle, int width,
                     int height) {
  if (offscreen == nullptr || width <= 0 || height <= 0) return;
  if (offscreen->width == width && offscreen->height == height &&
      offscreen->bitmap != nullptr) {
    return;
  }
  HWND window = static_cast<HWND>(windowHandle);
  HDC screen = GetDC(window);
  if (offscreen->bitmap != nullptr) {
    if (offscreen->memoryDc != nullptr) SelectObject(offscreen->memoryDc, nullptr);
    DeleteObject(offscreen->bitmap);
    offscreen->bitmap = nullptr;
  }
  offscreen->bitmap = CreateCompatibleBitmap(screen, width, height);
  if (screen != nullptr) ReleaseDC(window, screen);
  if (offscreen->bitmap != nullptr && offscreen->memoryDc != nullptr) {
    SelectObject(offscreen->memoryDc, offscreen->bitmap);
  }
  offscreen->width = width;
  offscreen->height = height;
}

void presentOffscreen(Offscreen* offscreen, void* windowHandle, Window* window) {
  if (offscreen == nullptr || window == nullptr) return;
  if (offscreen->memoryDc == nullptr || offscreen->bitmap == nullptr) return;

  // 双缓冲：先画到内存位图，再一次性 BitBlt。直接画窗口 DC 会在
  // WM_ERASEBKGND 与 WM_PAINT 之间闪一下黑。
  {
    Gdiplus::Graphics graphics(offscreen->memoryDc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    GdiplusCanvas canvas(&graphics);
    window->paintInto(canvas);
  }

  HWND handle = static_cast<HWND>(windowHandle);
  HDC windowDc = GetDC(handle);
  if (windowDc != nullptr) {
    BitBlt(windowDc, 0, 0, offscreen->width, offscreen->height,
           offscreen->memoryDc, 0, 0, SRCCOPY);
    ReleaseDC(handle, windowDc);
  }
}

// ── 文本度量 ──

Size measureText(const std::string& utf8, int pixelSize, bool bold) {
  const int fallback = lineHeight(pixelSize, bold);
  if (utf8.empty()) return Size{0, fallback};
  if (!ensureRuntime()) return Size{0, fallback};

  const std::wstring wide = toWide(utf8);
  if (wide.empty()) return Size{0, fallback};

  // GDI+ 的 MeasureString 需要一个 Graphics；用 1x1 位图当目标，它不画任何
  // 东西，只量。代价是每次建一个 Bitmap，所以 measureText 只在布局里按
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
  graphics.MeasureString(wide.c_str(), static_cast<INT>(wide.size()), &font,
                         box, &format, &measured);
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

// ── 图片 ──

// 用 WIC 解码。为什么不 `Gdiplus::Bitmap::FromFile`：那要一个文件路径，而
// 图标在 exe 的内存里（资源区）。WIC 的 `CreateDecoderFromStream` 吃
// IStream，`SHCreateMemStream` 把一段内存包成 IStream，中间不需要临时文件。
std::shared_ptr<Image> loadImage(const void* bytes, std::size_t size) {
  if (bytes == nullptr || size == 0) return nullptr;
  if (!ensureRuntime()) return nullptr;

  ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
    return nullptr;
  }

  ComPtr<IStream> stream(SHCreateMemStream(
      static_cast<const BYTE*>(bytes), static_cast<UINT>(size)));
  if (!stream) return nullptr;

  ComPtr<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(
          stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder))) {
    return nullptr;
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;

  // 转到 32bppPRGBA：图标必须有 alpha，而源图可能是 24bpp。
  ComPtr<IWICFormatConverter> converter;
  if (FAILED(factory->CreateFormatConverter(&converter))) return nullptr;
  if (FAILED(converter->Initialize(
          frame.Get(), GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone,
          nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
    return nullptr;
  }

  UINT width = 0;
  UINT height = 0;
  if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
    return nullptr;
  }

  // 用 shared_ptr 的构造函数带删除器：`Image` 在这个头里是不完整类型，
  // `delete` 必须发生在这里。`icon.cpp` 手里只有一个 shared_ptr，它不需要
  // 知道 `Image` 里有什么，也不需要知道怎么销毁——那正是这层抽象的意义。
  std::shared_ptr<Image> image(new (std::nothrow) Image(),
                              [](Image* victim) {
                                if (victim == nullptr) return;
                                delete victim->bitmap;
                                delete victim;
                              });
  if (!image) return nullptr;

  // WIC 的 32bppPRGBA 是预乘 alpha，GDI+ 的 PixelFormat32bppPARGB 正是它。
  // 不能用 nothrow 版本的 new：Gdiplus::Bitmap 自带 operator new，而它
  // 没有 nothrow 重载。GdiplusBase 的 new 失败时返回 nullptr（不抛），
  // 所以下面那个判空仍然成立。
  image->bitmap = new Gdiplus::Bitmap(static_cast<INT>(width),
                                     static_cast<INT>(height),
                                     PixelFormat32bppPARGB);
  if (image->bitmap == nullptr ||
      image->bitmap->GetLastStatus() != Gdiplus::Ok) {
    delete image->bitmap;
    image->bitmap = nullptr;
    return nullptr;
  }

  Gdiplus::Rect lock(0, 0, static_cast<INT>(width), static_cast<INT>(height));
  Gdiplus::BitmapData data{};
  if (image->bitmap->LockBits(&lock, Gdiplus::ImageLockModeWrite,
                              PixelFormat32bppPARGB, &data) != Gdiplus::Ok) {
    return nullptr;
  }
  const UINT stride = static_cast<UINT>(data.Stride);
  const HRESULT copied = converter->CopyPixels(
      nullptr, stride, stride * height, static_cast<BYTE*>(data.Scan0));
  image->bitmap->UnlockBits(&data);
  if (FAILED(copied)) return nullptr;

  image->width = static_cast<int>(width);
  image->height = static_cast<int>(height);
  return image;
}

Size imageSize(const Image* image) {
  if (image == nullptr) return Size{};
  return Size{image->width, image->height};
}

void* platformIcon(const Image& image) {
  if (image.bitmap == nullptr) return nullptr;
  HICON icon = nullptr;
  if (image.bitmap->GetHICON(&icon) != Gdiplus::Ok) return nullptr;
  return icon;
}

// 把任意图标渲成 HICON。为什么需要：任务栏图标要一个平台句柄，而 SVG 与
// 字形都只有「画出来」这一条路。渲成 32x32（大图标的标准尺寸），颜色用
// 纯白——任务栏底色是深色，而图标在任务栏上本来就该是浅色的剪影。
void* rasterizeIcon(const Icon& icon) {
  if (!ensureRuntime()) return nullptr;
  constexpr int kSide = 32;
  Gdiplus::Bitmap bitmap(kSide, kSide, PixelFormat32bppPARGB);
  if (bitmap.GetLastStatus() != Gdiplus::Ok) return nullptr;
  {
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    GdiplusCanvas canvas(&graphics);
    icon.drawInto(canvas, Rect{0, 0, kSide, kSide}, 0xFFFFFFFF);
  }
  HICON handle = nullptr;
  if (bitmap.GetHICON(&handle) != Gdiplus::Ok) return nullptr;
  return handle;
}

void destroyPlatformIcon(void* icon) {
  if (icon != nullptr) DestroyIcon(static_cast<HICON>(icon));
}

// GDI+ 的启动入口。为什么放在**绘制**后端而不是窗口后端：GdiplusStartup
// 是图形 API 的事，换一个绘制后端（Cairo / Skia）时它根本不该存在。
bool ensureRuntime() {
  if (g_started) return true;
  Gdiplus::GdiplusStartupInput input;
  if (Gdiplus::GdiplusStartup(&g_token, &input, nullptr) != Gdiplus::Ok) {
    return false;
  }
  // WIC 是 COM 组件，没有 CoInitializeEx 时 CoCreateInstance 返回
  // CO_E_NOTINITIALIZED，而 SHCreateMemStream 也可能失败——症状是
  // 「PNG 图标一造就崩」，没有任何错误消息（异常路径在脚本层外）。
  //
  // 用 RPC_E_CHANGED_MODE 容忍：脚本可能已经在 STA 里（拖放、剪贴板），
  // 那时这里再要 MTA 会失败，但 COM 已经初始化了，WIC 照样能用。
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  g_started = true;
  return true;
}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#else

// 非 Windows：没有绘制后端。所有入口返回失败，调用方报「不支持这个平台」。
#include <cstdlib>

namespace aipy {
namespace ui {

// 非 Windows 上仍然要有一个定义：shared_ptr<Image> 需要一个完整的类型
// 才能销毁，而这里没有位图可言——空结构就够。
struct Image {};

namespace native {

struct Offscreen {};

bool ensureRuntime() { return false; }
Offscreen* createOffscreen(void*) { return nullptr; }
void destroyOffscreen(Offscreen*) {}
void resizeOffscreen(Offscreen*, void*, int, int) {}
void presentOffscreen(Offscreen*, void*, Window*) {}
Size measureText(const std::string&, int pixelSize, bool bold) {
  return Size{0, lineHeight(pixelSize, bold)};
}
int lineHeight(int pixelSize, bool) {
  return static_cast<int>(pixelSize * 1.45f + 0.5f);
}
std::shared_ptr<Image> loadImage(const void*, std::size_t) { return nullptr; }
Size imageSize(const Image*) { return Size{}; }
void* platformIcon(const Image&) { return nullptr; }
void* rasterizeIcon(const Icon&) { return nullptr; }
void destroyPlatformIcon(void*) {}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#endif
