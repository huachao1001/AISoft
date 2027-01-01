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
#include "platform/native.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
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
// SHGetImageList / IImageList：jumbo（256×256）外壳图标只能从这里取。
// 只靠 SHGFI_LARGEICON 拿到的永远是 32×32，放大到 96 就是糊的。
//
// 必须先有 `commctrl.h`：`commoncontrols.h` 里的 `IImageList` 依赖它定义的
// `IMAGELISTDRAWPARAMS`，而 `WIN32_LEAN_AND_MEAN` 不会自动带进来。少了它
// 的症状是一串「语法错误: 标识符 IMAGELISTDRAWPARAMS」——报错指向 SDK 头，
// 与真正的原因隔了一层。
#include <commctrl.h>
#include <commoncontrols.h>
// SHGetFileInfoW 与 SHFILEINFOW：系统外壳图标（黄色文件夹、按扩展名关联的
// 文件图标）。它们在 shellapi.h 里；shlobj.h 不带它们（`WIN32_LEAN_AND_MEAN`
// 下尤其如此）。
#include <shellapi.h>
// 彩色 emoji：GDI+ 只能画 COLR 字体的单色轮廓，彩色字形必须走 Direct2D。
#include <d2d1.h>
#include <dwrite.h>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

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

// 字体族：全局只保留一套按操作系统选择的界面字体栈，所有未显式指定
// font_family 的控件（标签、输入框、列表、文件树、Markdown 正文）统一
// 走这里，中英文共享同一字体，避免每个平台/控件各挑一套导致字形与度量漂移。
//
// Windows 中英文统一用微软雅黑 UI：它在 12~14px 下有完整的微调（hinting）
// 与均匀的字重，接近网页渲染的观感；等线（DengXian）笔画更圆但小字号偏细，
// 只作为兜底候选保留。macOS / Linux 使用各自系统自带的中文界面字体。
const wchar_t* pickFamily() {
#if defined(_WIN32)
  static const wchar_t* kCandidates[] = {L"Microsoft YaHei UI",
                                         L"Microsoft YaHei", L"Segoe UI",
                                         L"DengXian", L"SimSun"};
  static const wchar_t* kFallback = L"Segoe UI";
#elif defined(__APPLE__)
  static const wchar_t* kCandidates[] = {L"PingFang SC", L"Hiragino Sans GB",
                                         L"Helvetica Neue", L"Arial"};
  static const wchar_t* kFallback = L"PingFang SC";
#elif defined(__linux__)
  static const wchar_t* kCandidates[] = {L"Noto Sans CJK SC",
                                         L"Noto Sans SC",
                                         L"Source Han Sans SC",
                                         L"WenQuanYi Micro Hei",
                                         L"DejaVu Sans", L"Liberation Sans"};
  static const wchar_t* kFallback = L"DejaVu Sans";
#else
  static const wchar_t* kCandidates[] = {L"Microsoft YaHei UI",
                                         L"Segoe UI", L"Arial"};
  static const wchar_t* kFallback = L"Segoe UI";
#endif
  static const wchar_t* chosen = nullptr;
  if (chosen != nullptr) return chosen;
  for (const wchar_t* candidate : kCandidates) {
    Gdiplus::FontFamily family(candidate);
    if (family.IsAvailable()) {
      chosen = candidate;
      return chosen;
    }
  }
  chosen = kFallback;
  return chosen;
}

// 等宽字体族：代码编辑器、行内代码等使用，按操作系统给默认字体栈；
// 最后兜底界面字体，保证不会画不出字。
const wchar_t* pickMonoFamily() {
#if defined(_WIN32)
  static const wchar_t* kCandidates[] = {
      L"Consolas",      L"Cascadia Mono", L"Cascadia Code",
      L"JetBrains Mono", L"Fira Code",    L"Source Code Pro",
      L"Courier New"};
#elif defined(__APPLE__)
  static const wchar_t* kCandidates[] = {
      L"SF Mono",     L"Menlo",           L"Monaco",
      L"JetBrains Mono", L"Fira Code",    L"Courier New"};
#elif defined(__linux__)
  static const wchar_t* kCandidates[] = {
      L"JetBrains Mono", L"Fira Code",     L"Source Code Pro",
      L"Noto Sans Mono", L"DejaVu Sans Mono", L"Liberation Mono"};
#else
  static const wchar_t* kCandidates[] = {L"Consolas", L"Courier New"};
#endif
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
  chosen = pickFamily();
  return chosen;
}

// 图标字体：Win10 的 "Segoe MDL2 Assets"、Win11 的 "Segoe Fluent Icons"。
//
// 为什么不只试一个：Win11 装了 Fluent 也留着 MDL2，而精简版 Win10 可能只有
// MDL2。两个都试，挑第一个装了的。**都不在时返回 nullptr**——那是
// `drawGlyph` 说「画不了」的唯一条件，调用方据此退回手搓矢量。
const wchar_t* pickIconFamily() {
#if defined(_WIN32)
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
#endif
  return nullptr;
}

// Emoji 字体：正文/等宽字体里没有彩色表情字形，遇到 emoji 码点回退到它。
// 按操作系统选择系统彩色 emoji 字体；不放单色符号字体，观感不对。
const wchar_t* pickEmojiFamily() {
#if defined(_WIN32)
  static const wchar_t* kCandidates[] = {L"Segoe UI Emoji"};
#elif defined(__APPLE__)
  static const wchar_t* kCandidates[] = {L"Apple Color Emoji"};
#elif defined(__linux__)
  static const wchar_t* kCandidates[] = {L"Noto Color Emoji", L"Noto Emoji",
                                         L"Twemoji Mozilla"};
#else
  static const wchar_t* kCandidates[] = {L"Segoe UI Emoji"};
#endif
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
  chosen = pickFamily();
  return chosen;
}

bool isEmojiCodepoint(unsigned int cp) {
  if (cp >= 0x1F000 && cp <= 0x1FAFF) return true;
  if (cp >= 0x1F1E6 && cp <= 0x1F1FF) return true;
  if (cp >= 0x2600 && cp <= 0x27BF) return true;
  if (cp >= 0x2B00 && cp <= 0x2BFF) return true;
  if (cp >= 0x231A && cp <= 0x231B) return true;
  if (cp >= 0x23E9 && cp <= 0x23F3) return true;
  if (cp >= 0x23F8 && cp <= 0x23FA) return true;
  if (cp >= 0x25AA && cp <= 0x25AB) return true;
  if (cp >= 0x25FB && cp <= 0x25FE) return true;
  if (cp >= 0x2934 && cp <= 0x2935) return true;
  if (cp == 0x3030 || cp == 0x303D || cp == 0x3297 || cp == 0x3299) {
    return true;
  }
  if (cp == 0xFE0F || cp == 0x200D || cp == 0x20E3) return true;
  return false;
}

struct WideCp {
  std::size_t at = 0;
  std::size_t len = 1;
  unsigned int cp = 0;
};

std::vector<WideCp> decodeWide(const std::wstring& wide) {
  std::vector<WideCp> out;
  out.reserve(wide.size());
  for (std::size_t at = 0; at < wide.size();) {
    WideCp item;
    item.at = at;
    item.len = 1;
    const unsigned int unit = static_cast<unsigned int>(wide[at]);
    if (unit >= 0xD800 && unit <= 0xDBFF && at + 1 < wide.size()) {
      const unsigned int low = static_cast<unsigned int>(wide[at + 1]);
      if (low >= 0xDC00 && low <= 0xDFFF) {
        item.len = 2;
        item.cp = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
      } else {
        item.cp = unit;
      }
    } else {
      item.cp = unit;
    }
    out.push_back(item);
    at += item.len;
  }
  return out;
}

bool cpIsEmoji(const std::vector<WideCp>& cps, std::size_t index) {
  if (index >= cps.size()) return false;
  const unsigned int cp = cps[index].cp;
  if (isEmojiCodepoint(cp)) return true;
  // ZWJ 连接序列：前后两侧都按 emoji 走同一个字体，避免中间断成两段。
  if (index > 0 && cps[index - 1].cp == 0x200D) return true;
  if (index + 1 < cps.size() && cps[index + 1].cp == 0x200D) return true;
  // keycap / 强制 emoji 样式：X + U+FE0F
  if (index + 1 < cps.size() && cps[index + 1].cp == 0xFE0F) return true;
  return false;
}

struct TextRun {
  std::wstring text;
  bool emoji = false;
};

std::vector<TextRun> splitEmojiRuns(const std::wstring& wide) {
  std::vector<TextRun> runs;
  const std::vector<WideCp> cps = decodeWide(wide);
  for (std::size_t i = 0; i < cps.size(); ++i) {
    const bool emoji = cpIsEmoji(cps, i);
    if (runs.empty() || runs.back().emoji != emoji) {
      TextRun run;
      run.emoji = emoji;
      runs.push_back(std::move(run));
    }
    runs.back().text.append(wide, cps[i].at, cps[i].len);
  }
  return runs;
}

bool hasEmoji(const std::wstring& wide) {
  const std::vector<WideCp> cps = decodeWide(wide);
  for (std::size_t i = 0; i < cps.size(); ++i) {
    if (cpIsEmoji(cps, i)) return true;
  }
  return false;
}

// ── 彩色 emoji（Direct2D + DirectWrite）──
//
// GDI+ 的 DrawString 遇到 COLR 彩色字体只取轮廓，画出来是单色线条。
// 彩色字形必须由 Direct2D 的 `ENABLE_COLOR_FONT` 路径渲染。这里把 emoji
// 片段画进一块预乘 alpha 的 DIB，再用 GDI+ 画到主画布，避免和 GDI+ 的
// 绘制状态互相干扰。位图按 (文本, 字号, 颜色) 缓存，emoji 在界面里重复
// 出现时不会每帧重新栅格化。

// 变体选择符、肤色修饰、keycap、标签字符：属于前一个 emoji 的组成部分。
bool isEmojiModifier(unsigned int cp) {
  if (cp == 0xFE0E || cp == 0xFE0F || cp == 0x20E3) return true;
  if (cp >= 0x1F3FB && cp <= 0x1F3FF) return true;
  if (cp >= 0xE0020 && cp <= 0xE007F) return true;
  return false;
}

// 返回 [start, end) 区间：独立 emoji 各自成簇，ZWJ 序列、肤色/变体修饰、
// 国旗两枚区域指示符合成一簇，避免把独立表情错误合并成一个宽度单位。
std::size_t emojiClusterEnd(const std::vector<WideCp>& cps, std::size_t start) {
  std::size_t j = start + 1;
  const bool riStart =
      cps[start].cp >= 0x1F1E6 && cps[start].cp <= 0x1F1FF;
  while (j < cps.size()) {
    const unsigned int cp = cps[j].cp;
    if (isEmojiModifier(cp) || cp == 0x200D || cps[j - 1].cp == 0x200D) {
      ++j;
      continue;
    }
    if (riStart && j == start + 1 && cp >= 0x1F1E6 && cp <= 0x1F1FF) {
      ++j;
      continue;
    }
    break;
  }
  return j;
}

std::wstring clusterText(const std::wstring& wide,
                         const std::vector<WideCp>& cps, std::size_t start,
                         std::size_t end) {
  if (start >= end || end > cps.size()) return std::wstring();
  const std::size_t at = cps[start].at;
  const std::size_t stop = cps[end - 1].at + cps[end - 1].len;
  if (stop <= at || stop > wide.size()) return std::wstring();
  return wide.substr(at, stop - at);
}

struct EmojiMetrics {
  int width = 0;
  int height = 0;
};

struct D2DContext {
  ComPtr<ID2D1Factory> factory;
  ComPtr<ID2D1DCRenderTarget> target;
  ComPtr<IDWriteFactory> dwrite;
  std::map<int, ComPtr<IDWriteTextFormat>> formats;
  bool ready = false;
  bool tried = false;
};

D2DContext& d2dContext() {
  static D2DContext ctx;
  if (ctx.tried) return ctx;
  ctx.tried = true;
  if (FAILED(D2D1CreateFactory(
          D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
          reinterpret_cast<void**>(ctx.factory.GetAddressOf()))) ||
      !ctx.factory) {
    return ctx;
  }
  if (FAILED(DWriteCreateFactory(
          DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
          reinterpret_cast<IUnknown**>(ctx.dwrite.GetAddressOf()))) ||
      !ctx.dwrite) {
    return ctx;
  }
  const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                        D2D1_ALPHA_MODE_PREMULTIPLIED),
      96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_NONE,
      D2D1_FEATURE_LEVEL_DEFAULT);
  if (FAILED(ctx.factory->CreateDCRenderTarget(&props, &ctx.target)) ||
      !ctx.target) {
    return ctx;
  }
  ctx.ready = true;
  return ctx;
}

IDWriteTextFormat* emojiTextFormat(int fontSize) {
  D2DContext& ctx = d2dContext();
  if (!ctx.ready) return nullptr;
  const auto it = ctx.formats.find(fontSize);
  if (it != ctx.formats.end()) return it->second.Get();
  ComPtr<IDWriteTextFormat> format;
  if (FAILED(ctx.dwrite->CreateTextFormat(
          pickEmojiFamily(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
          static_cast<float>(fontSize), L"", &format)) ||
      !format) {
    return nullptr;
  }
  format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
  format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
  format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  IDWriteTextFormat* raw = format.Get();
  ctx.formats.emplace(fontSize, std::move(format));
  return raw;
}

EmojiMetrics emojiMetrics(const std::wstring& text, int fontSize) {
  static std::map<std::wstring, EmojiMetrics> cache;
  std::wstring key = text;
  key.push_back(L'\x1f');
  key += std::to_wstring(fontSize);
  const auto found = cache.find(key);
  if (found != cache.end()) return found->second;

  EmojiMetrics result;
  result.width = fontSize;
  result.height = static_cast<int>(fontSize * 1.33f + 0.5f);
  IDWriteTextFormat* format = emojiTextFormat(fontSize);
  D2DContext& ctx = d2dContext();
  if (format != nullptr && ctx.ready) {
    ComPtr<IDWriteTextLayout> layout;
    if (SUCCEEDED(ctx.dwrite->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()), format, 4096.0f,
            4096.0f, &layout)) &&
        layout) {
      DWRITE_TEXT_METRICS metrics = {};
      if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        const int w = static_cast<int>(
            metrics.widthIncludingTrailingWhitespace + 0.5f);
        const int h = static_cast<int>(metrics.height + 0.5f);
        if (w > 0) result.width = w;
        if (h > 0) result.height = h;
      }
    }
  }
  if (cache.size() >= 512) cache.clear();
  cache[key] = result;
  return result;
}

struct EmojiBitmap {
  std::vector<unsigned char> pixels;
  Gdiplus::Bitmap* bitmap = nullptr;
  int width = 0;
  int height = 0;
  ~EmojiBitmap() { delete bitmap; }
};

EmojiBitmap* emojiBitmap(const std::wstring& text, int fontSize, Color color) {
  static std::map<std::wstring, std::unique_ptr<EmojiBitmap>> cache;
  std::wstring key = text;
  key.push_back(L'\x1f');
  key += std::to_wstring(fontSize);
  key.push_back(L'\x1f');
  key += std::to_wstring(color);
  const auto found = cache.find(key);
  if (found != cache.end()) return found->second.get();

  D2DContext& ctx = d2dContext();
  if (!ctx.ready) return nullptr;
  IDWriteTextFormat* format = emojiTextFormat(fontSize);
  if (format == nullptr) return nullptr;
  const EmojiMetrics metrics = emojiMetrics(text, fontSize);
  const int width = metrics.width > 0 ? metrics.width : fontSize;
  const int height = metrics.height > 0 ? metrics.height : fontSize;

  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return nullptr;
  HDC dc = CreateCompatibleDC(screen);
  if (dc == nullptr) {
    ReleaseDC(nullptr, screen);
    return nullptr;
  }
  BITMAPINFO bmi = {};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = width;
  bmi.bmiHeader.biHeight = -height;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP hbm = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = hbm != nullptr ? SelectObject(dc, hbm) : nullptr;
  RECT rc = {0, 0, width, height};
  bool ok = hbm != nullptr && bits != nullptr && SUCCEEDED(ctx.target->BindDC(dc, &rc));
  if (ok) {
    ComPtr<ID2D1SolidColorBrush> brush;
    ctx.target->CreateSolidColorBrush(
        D2D1::ColorF(static_cast<float>((color >> 16) & 0xFF) / 255.0f,
                     static_cast<float>((color >> 8) & 0xFF) / 255.0f,
                     static_cast<float>(color & 0xFF) / 255.0f,
                     static_cast<float>(alphaOf(color)) / 255.0f),
        &brush);
    ctx.target->BeginDraw();
    ctx.target->Clear(D2D1::ColorF(0, 0.0f));
    ctx.target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    ctx.target->DrawText(
        text.c_str(), static_cast<UINT32>(text.size()), format,
        D2D1::RectF(0, 0, static_cast<float>(width), static_cast<float>(height)),
        brush.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    ok = SUCCEEDED(ctx.target->EndDraw());
    GdiFlush();
  }
  auto entry = std::make_unique<EmojiBitmap>();
  entry->width = width;
  entry->height = height;
  if (ok) {
    entry->pixels.resize(static_cast<std::size_t>(width) *
                         static_cast<std::size_t>(height) * 4u);
    std::memcpy(entry->pixels.data(), bits, entry->pixels.size());
    // Bitmap 不复制像素，pixels 必须和 Bitmap 同寿命（下面一起存进缓存节点）。
    entry->bitmap = new Gdiplus::Bitmap(
        width, height, width * 4, PixelFormat32bppPARGB, entry->pixels.data());
    if (entry->bitmap->GetLastStatus() != Gdiplus::Ok) {
      delete entry->bitmap;
      entry->bitmap = nullptr;
    }
  }
  if (old != nullptr) SelectObject(dc, old);
  if (hbm != nullptr) DeleteObject(hbm);
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
  if (entry->bitmap == nullptr) return nullptr;
  if (cache.size() >= 256) cache.clear();
  EmojiBitmap* raw = entry.get();
  cache.emplace(key, std::move(entry));
  return raw;
}

// 图标字形的**墨迹**尺寸（相对于字号）。
//
// ── 为什么需要量它 ──
//
// `DrawString` 把一个字形画在「字号的方格」里，而墨迹只是那格子里的一块：
// 齿轮的墨迹可能是 0.86×0.86 格，减号只有 0.50×0.10，叉是 0.82×0.82。
// 于是「图标框一样大」不等于「看起来一样大」——同一个 `icon_size`，减号画
// 出来明显比齿轮小一圈。
//
// AiUI 的做法（`icon_windows.cpp::measureInk`）是**先量墨迹，再把字号放大到
// 让墨迹刚好填满框**。这样 `icon_size` 就是「你看到的那块墨迹的边长」，
// 与是哪个字形无关。这里照做：用 `GraphicsPath::AddString` 取精确包围盒
// （比 `MeasureString` 靠谱——后者含排版留白）。
struct InkBox {
  float ratioW = 0.8f;   // 墨迹宽 / 字号
  float ratioH = 0.8f;   // 墨迹高 / 字号
  float originX = 0.0f;  // 墨迹左边 / 字号（相对绘制原点）
  float originY = 0.0f;  // 墨迹上边 / 字号
};

InkBox measureInk(wchar_t glyph) {
  static std::map<wchar_t, InkBox> cache;
  const auto it = cache.find(glyph);
  if (it != cache.end()) return it->second;

  // 参考字号取 64：够大，比例算出来不受取整影响。
  constexpr int kReference = 64;
  InkBox box;
  const wchar_t* family = pickIconFamily();
  if (family != nullptr) {
    Gdiplus::GraphicsPath path;
    Gdiplus::FontFamily fontFamily(family);
    if (path.AddString(&glyph, 1, &fontFamily, Gdiplus::FontStyleRegular,
                       static_cast<Gdiplus::REAL>(kReference),
                       Gdiplus::PointF(0.0f, 0.0f), nullptr) == Gdiplus::Ok) {
      Gdiplus::RectF bounds;
      if (path.GetBounds(&bounds) == Gdiplus::Ok && bounds.Width > 0.0f &&
          bounds.Height > 0.0f) {
        box.ratioW = bounds.Width / kReference;
        box.ratioH = bounds.Height / kReference;
        box.originX = bounds.X / kReference;
        box.originY = bounds.Y / kReference;
      }
    }
  }
  cache[glyph] = box;
  return box;
}

// 字号：所有入口收到的是**物理像素**，直接按 `UnitPixel` 建字体。
//
// ── 为什么不能换算成磅再用 `UnitPoint` ──
//
// 早先这里是 `pixelSize * 72 / 96` + `UnitPoint`，理由是「GDI+ 用磅」。那个
// 写法在 DPI 不感知（或 96 DPI）的进程里正确：GDI+ 拿设备 96 DPI 把磅换回
// 像素，正好还原。
//
// 声明 DPI 感知之后它就不成立了：`UnitPoint` 是按**设备 DPI** 换算的，144
// DPI 的屏幕上同样一个磅值被放大 1.5 倍。而上游 `View::scale` 已经把设计值
// 乘过 `dpi/96`——两层缩放叠在一起，14px 的字被画成 21px。
//
// 症状极具欺骗性：插入点表是 144 比例（0/12/29/41），而 `win.dpi()` 读回来
// 是 96，于是看起来像「DPI 没生效」，实际是字号自己多放大了一次。
//
// `UnitPixel` 把「字号」直接定义成像素高，与 DPI 无关——那正是我们要的语义:
// 上游传的是物理像素，这里不该再乘任何系数。

// ── 编辑类文本的排版格式 ──
//
// ── 为什么单开一套，而不是复用 drawText 那份 ──
//
// `DrawString` 默认的 `StringFormat()` 在文字左右各留 em/6 的排版留白。
// 对「一段居中/右对齐的文字」那点留白是无害的，对**输入框**却是致命的：
// 字形实际从 box.left + 2 开始，而插入点按前缀测量算，于是光标永远比字
// 靠左两三个像素——用户看到的就是「输入框里的光标位置不对」。
//
// `GenericTypographic()` 去掉那层留白，再把 flags 补齐：不折行、不裁字、
// 不量成黑框、保留尾部空格。绘制（drawRun）、推进量（measureRunWidth）、
// 每码点边界（runLayoutOffsets）三处**必须**用同一份格式，否则它们算出来
// 的坐标互相对不上，而「差两像素」在界面上就是光标压着字。
void applyRunFormat(Gdiplus::StringFormat& format) {
  format.SetFormatFlags(static_cast<Gdiplus::StringFormatFlags>(
      Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsNoClip |
      Gdiplus::StringFormatFlagsNoFitBlackBox |
      Gdiplus::StringFormatFlagsMeasureTrailingSpaces));
  format.SetAlignment(Gdiplus::StringAlignmentNear);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  format.SetTrimming(Gdiplus::StringTrimmingNone);
  format.SetHotkeyPrefix(Gdiplus::HotkeyPrefixNone);
}

// 量字用的 1x1 画布。GDI+ 的 MeasureString 需要一个 Graphics，而它不画东西，
// 所以进程内复用一个像素的位图——每次建一张 Bitmap 是纯浪费。
Gdiplus::Graphics* measureGraphics() {
  static Gdiplus::Bitmap* bitmap = nullptr;
  static Gdiplus::Graphics* graphics = nullptr;
  if (graphics != nullptr) return graphics;
  if (!ensureRuntime()) return nullptr;
  bitmap = new Gdiplus::Bitmap(1, 1, PixelFormat32bppARGB);
  if (bitmap == nullptr || bitmap->GetLastStatus() != Gdiplus::Ok) {
    delete bitmap;
    bitmap = nullptr;
    return nullptr;
  }
  graphics = new Gdiplus::Graphics(bitmap);
  return graphics;
}

// ── Font 必须按（字体族, 字号, 粗体）缓存 ──
//
// ── 为什么不能每次绘制新建一个 ──
//
// 单次 `DrawString` 在 960x720 的 DIB 上只要约 20µs，但**新建 Font 之后的
// 第一次**要 180~300µs——两者差 4~7 倍。原因是 GDI+ 把栅格化好的字形位图
// 缓存在 Font 所引用的字体对象里：换一个 Font 实例，缓存就重新建立一遍。
//
// 早先 `drawText` / `drawRun` / `drawRunAt` 三个入口各写一句
// `Gdiplus::Font font(pickFamily(), pointsFor(fontSize), ...)`，于是整窗重画
// （dashboard 一帧有上千次文本绘制）里几乎每一次都是「新建 Font + 首次绘制」，
// 960x720 的一帧要 14.5ms，其中 6ms 是这一个原因。
//
// 实测（同一个字符串、同一块 DIB、连画两次）：
//
//   新建 Font 后第一次 195us，紧接着第二次 47us
//
// 缓存之后同一帧的文本总成本从 6.2ms 降到 1.1ms。
//
// ── 为什么不缓存 Graphics ──
//
// 那个不能缓存：它绑在具体的离屏目标上，尺寸变化时要重建（见 Offscreen）。
// Font 没有这个约束，它只依赖字体族与字号，与目标无关。
//
// 缓存上限：字号是脚本可以随便设的数，无上限地缓存会泄漏。16 档足够覆盖
// 一个界面里所有字号（实测 dashboard 只用到 12/13/14/16 四档），超出就退回
// 每次新建——那时只是慢一点，不会错。
constexpr std::size_t kFontCacheLimit = 16;

Gdiplus::Font* cachedFont(int pixelSize, bool bold, bool mono = false,
                          bool emoji = false, bool italic = false,
                          const std::string& family = std::string()) {
  struct Entry {
    int pixelSize = 0;
    bool bold = false;
    bool mono = false;
    bool emoji = false;
    bool italic = false;
    std::string family;
    Gdiplus::Font* font = nullptr;
  };
  static Entry entries[kFontCacheLimit];
  static std::size_t count = 0;
  static std::size_t nextVictim = 0;

  for (std::size_t i = 0; i < count; ++i) {
    if (entries[i].pixelSize == pixelSize && entries[i].bold == bold &&
        entries[i].mono == mono && entries[i].emoji == emoji &&
        entries[i].italic == italic && entries[i].family == family) {
      return entries[i].font;
    }
  }

  const wchar_t* chosen = emoji ? pickEmojiFamily()
                                : (mono ? pickMonoFamily() : pickFamily());
  std::wstring customFamily;
  if (!emoji && !family.empty()) {
    customFamily = toWide(family);
    if (!customFamily.empty()) {
      Gdiplus::FontFamily probe(customFamily.c_str());
      if (probe.IsAvailable()) chosen = customFamily.c_str();
    }
  }
  // 彩色 emoji 字体通常没有粗体/斜体字重，强行加样式会让 GDI+ 建字体失败。
  int styleBits = 0;
  if (!emoji) {
    if (bold) styleBits |= Gdiplus::FontStyleBold;
    if (italic) styleBits |= Gdiplus::FontStyleItalic;
  }
  const Gdiplus::FontStyle style =
      static_cast<Gdiplus::FontStyle>(styleBits == 0 ? Gdiplus::FontStyleRegular
                                                     : styleBits);
  auto* font = new Gdiplus::Font(chosen,
                                 static_cast<Gdiplus::REAL>(pixelSize),
                                 style, Gdiplus::UnitPixel);
  if (font == nullptr) return nullptr;
  if (!font->IsAvailable()) {
    delete font;
    return nullptr;
  }

  if (count < kFontCacheLimit) {
    entries[count].pixelSize = pixelSize;
    entries[count].bold = bold;
    entries[count].mono = mono;
    entries[count].emoji = emoji;
    entries[count].italic = italic;
    entries[count].family = family;
    entries[count].font = font;
    ++count;
  } else {
    // 满了就顶掉一个：轮转比「不缓存」好，也比无界增长安全。
    delete entries[nextVictim].font;
    entries[nextVictim].pixelSize = pixelSize;
    entries[nextVictim].bold = bold;
    entries[nextVictim].mono = mono;
    entries[nextVictim].emoji = emoji;
    entries[nextVictim].italic = italic;
    entries[nextVictim].family = family;
    entries[nextVictim].font = font;
    nextVictim = (nextVictim + 1) % kFontCacheLimit;
  }
  // 故意不释放：进程退出时由系统回收，与 GDI+ 本身的做法一致
  // （见 `ensureRuntime`：GdiplusShutdown 一律不调，那会与静态析构抢顺序）。
  return font;
}

int measureRunWidth(Gdiplus::Graphics* graphics, const std::wstring& text,
                    Gdiplus::Font* font, Gdiplus::StringFormat& format) {
  if (graphics == nullptr || font == nullptr || text.empty()) return 0;
  const INT count = static_cast<INT>(text.size());
  const Gdiplus::RectF box(0, 0, static_cast<Gdiplus::REAL>(count + 1) * 4096.0f,
                           4096.0f);
  Gdiplus::RectF bounds;
  if (graphics->MeasureString(text.c_str(), count, font, box, &format, &bounds) !=
      Gdiplus::Ok) {
    return 0;
  }
  const int width = static_cast<int>(bounds.Width + 0.5f);
  return width < 0 ? 0 : width;
}

// 画一段 emoji：优先用 Direct2D 渲染的彩色位图，取不到时退回 GDI+ 单色字形。
void drawEmojiRun(Gdiplus::Graphics* graphics, const std::wstring& text, int x,
                  const Rect& box, Color color, int fontSize, bool bold,
                  Gdiplus::StringFormat& format) {
  if (graphics == nullptr || text.empty()) return;
  EmojiBitmap* bmp = emojiBitmap(text, fontSize, color);
  if (bmp != nullptr && bmp->bitmap != nullptr) {
    const int y = box.top + (box.height() - bmp->height) / 2;
    graphics->SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    graphics->DrawImage(bmp->bitmap, x, y, bmp->width, bmp->height);
    return;
  }
  Gdiplus::Font* font = cachedFont(fontSize, bold, false, true);
  if (font == nullptr) return;
  Gdiplus::SolidBrush brush(toGdi(color));
  const Gdiplus::RectF layout(
      static_cast<Gdiplus::REAL>(x), static_cast<Gdiplus::REAL>(box.top),
      static_cast<Gdiplus::REAL>(std::max(box.width(), fontSize * 4)),
      static_cast<Gdiplus::REAL>(box.height()));
  graphics->DrawString(text.c_str(), static_cast<INT>(text.size()), font,
                       layout, &format, &brush);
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

// ── 棋盘格纹理：跨帧缓存 ──
//
// `Canvas` 是每次呈现时栈上新建的，所以缓存不能挂在它身上。格宽与两种配色
// 在一段缩放动画里一个字都不变，而每帧重建要 `new Bitmap` 再起一个
// `Graphics` 往里填两次——那是纯重复。
//
// 不加锁：所有绘制都在窗口线程，`Canvas` 从来不被跨线程使用。
namespace {

struct CheckerTile {
  Gdiplus::Bitmap* bitmap = nullptr;
  int cell = 0;
  Color light = 0;
  Color dark = 0;
};

CheckerTile g_checkerTile;

Gdiplus::Bitmap* checkerTileFor(int cell, Color light, Color dark) {
  if (g_checkerTile.bitmap != nullptr && g_checkerTile.cell == cell &&
      g_checkerTile.light == light && g_checkerTile.dark == dark) {
    return g_checkerTile.bitmap;
  }
  delete g_checkerTile.bitmap;
  const int tile = cell * 2;
  Gdiplus::Bitmap* bitmap = new Gdiplus::Bitmap(tile, tile, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics g(bitmap);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    Gdiplus::SolidBrush transparent(Gdiplus::Color(0, 0, 0, 0));
    g.FillRectangle(&transparent, 0, 0, tile, tile);
    Gdiplus::SolidBrush ink(toGdi(dark));
    g.FillRectangle(&ink, 0, 0, cell, cell);
    g.FillRectangle(&ink, cell, cell, cell, cell);
  }
  g_checkerTile.bitmap = bitmap;
  g_checkerTile.cell = cell;
  g_checkerTile.light = light;
  g_checkerTile.dark = dark;
  return bitmap;
}

}  // namespace

// ── 画布的 GDI+ 实现 ──

class GdiplusCanvas : public Canvas {
 public:
  // `trackOpaque` 用于透明窗口的 alpha 合成：整窗都画在带 alpha 的位图上，
  // 文字默认灰度抗锯齿。只铺过不透明底色的区域（面板、编辑器、聊天区）才切回
  // ClearType；透明/半透明区域仍用灰度抗锯齿，避免亚像素彩边在亚克力模糊
  // 背景上变成颗粒。但纯透明区域（例如标题栏）直接走灰度 GridFit 仍会比
  // ClearType 发虚：那里用 `backdrop` 估算亚克力模糊后的底色，把 ClearType
  // 的按通道覆盖率编码成预乘 alpha 位图再合成回去，见 `drawTransparentClearType`。
  explicit GdiplusCanvas(Gdiplus::Graphics* graphics, bool trackOpaque = false,
                         Color backdrop = 0xFFC0C0C0)
      : graphics_(graphics),
        trackOpaque_(trackOpaque),
        backdrop_(backdrop),
        clip_{INT_MIN / 2, INT_MIN / 2, INT_MAX / 2, INT_MAX / 2} {}

  void fillRect(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillRectangle(&brush, area.left, area.top, area.width(),
                             area.height());
    recordFill(area, color);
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
    recordFill(area, color);
  }

  void strokeRoundRect(const Rect& area, int radius, int thickness,
                       Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0 || thickness <= 0) return;
    Gdiplus::Pen pen(toGdi(color), static_cast<Gdiplus::REAL>(thickness));
    // ── 描边必须整条落在矩形内部 ──
    //
    // 描边是以路径为中线向两侧各铺 half 的。若路径就取 area 的边，外侧那一半
    // 会画到控件外面——父容器把子视图裁在自己的矩形里，那一半就没了。
    // 表现是「边框有地方像被切掉」，且只在 1px 线、非整数 DPI 下明显。
    //
    // 所以先把路径内收半个线宽，线宽整条都落在 area 内。半径同步减去 half
    // （内收之后拐角的曲率中心也往里走了），否则圆角处的半径会比直边大一号，
    // 四个角看起来「鼓出去」。
    const Gdiplus::REAL half = static_cast<Gdiplus::REAL>(thickness) * 0.5f;
    const Gdiplus::RectF inner(static_cast<Gdiplus::REAL>(area.left) + half,
                               static_cast<Gdiplus::REAL>(area.top) + half,
                               static_cast<Gdiplus::REAL>(area.width()) - half * 2.0f,
                               static_cast<Gdiplus::REAL>(area.height()) - half * 2.0f);
    if (inner.Width <= 0.0f || inner.Height <= 0.0f) return;

    Gdiplus::GraphicsPath path;
    addRoundRectF(path, inner, static_cast<Gdiplus::REAL>(radius) - half);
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
    prepareTextHint(box);

    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    // 不裁字：超出 box 的文本仍要画出来（调用方已用 pushClip 控范围）。
    // 让 GDI+ 自己截断会把「最后一行只差一个像素」变成「整个字没了」。
    format.SetTrimming(Gdiplus::StringTrimmingNone);

    if (!hasEmoji(wide)) {
      Gdiplus::Font* font = cachedFont(fontSize, bold);
      if (font == nullptr) return;
      format.SetAlignment(align == 1 ? Gdiplus::StringAlignmentCenter
                                     : (align == 2 ? Gdiplus::StringAlignmentFar
                                                   : Gdiplus::StringAlignmentNear));
      if (drawTransparentClearType(wide, box, color, fontSize, align, font,
                                   format)) {
        return;
      }
      const Gdiplus::RectF layout(
          static_cast<Gdiplus::REAL>(box.left),
          static_cast<Gdiplus::REAL>(box.top),
          static_cast<Gdiplus::REAL>(box.width()),
          static_cast<Gdiplus::REAL>(box.height()));
      graphics_->DrawString(wide.c_str(), static_cast<INT>(wide.size()), font,
                            layout, &format, &brush);
      return;
    }

    // 混排 emoji：普通文字继续走 GDI+，表情走 Direct2D 彩色位图。
    // 先量总宽再按 align 计算起点，避免整段交给 GDI+ 时把 emoji 画成方块。
    format.SetAlignment(Gdiplus::StringAlignmentNear);
    const std::vector<TextRun> runs = splitEmojiRuns(wide);
    int total = 0;
    for (const TextRun& run : runs) {
      if (run.emoji) {
        total += emojiMetrics(run.text, fontSize).width;
        continue;
      }
      Gdiplus::Font* font = cachedFont(fontSize, bold, false, false);
      if (font == nullptr) continue;
      total += measureRunWidth(graphics_, run.text, font, format);
    }
    int x = box.left;
    if (align == 1) {
      x = box.left + (box.width() - total) / 2;
    } else if (align == 2) {
      x = box.right - total;
    }
    for (const TextRun& run : runs) {
      if (run.emoji) {
        const int width = emojiMetrics(run.text, fontSize).width;
        drawEmojiRun(graphics_, run.text, x, box, color, fontSize, bold,
                     format);
        x += width;
        continue;
      }
      Gdiplus::Font* font = cachedFont(fontSize, bold, false, false);
      if (font == nullptr) continue;
      const int width = measureRunWidth(graphics_, run.text, font, format);
      const Gdiplus::RectF layout(
          static_cast<Gdiplus::REAL>(x), static_cast<Gdiplus::REAL>(box.top),
          static_cast<Gdiplus::REAL>(std::max(box.width(),
                                              width + fontSize * 4)),
          static_cast<Gdiplus::REAL>(box.height()));
      graphics_->DrawString(run.text.c_str(),
                            static_cast<INT>(run.text.size()), font, layout,
                            &format, &brush);
      x += width;
    }
  }

  void drawTextStyled(const std::string& utf8, const Rect& box, Color color,
                      int fontSize, bool bold, int align,
                      const std::string& family) override {
    if (family.empty() || hasEmoji(toWide(utf8))) {
      drawText(utf8, box, color, fontSize, bold, align);
      return;
    }
    if (utf8.empty() || box.isEmpty() || alphaOf(color) == 0) return;
    const std::wstring wide = toWide(utf8);
    if (wide.empty()) return;
    prepareTextHint(box);
    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingNone);
    format.SetAlignment(align == 1 ? Gdiplus::StringAlignmentCenter
                                   : (align == 2 ? Gdiplus::StringAlignmentFar
                                                 : Gdiplus::StringAlignmentNear));
    Gdiplus::Font* font = cachedFont(fontSize, bold, false, false, false, family);
    if (font == nullptr) return;
    if (drawTransparentClearType(wide, box, color, fontSize, align, font,
                                 format)) {
      return;
    }
    const Gdiplus::RectF layout(
        static_cast<Gdiplus::REAL>(box.left),
        static_cast<Gdiplus::REAL>(box.top),
        static_cast<Gdiplus::REAL>(box.width()),
        static_cast<Gdiplus::REAL>(box.height()));
    graphics_->DrawString(wide.c_str(), static_cast<INT>(wide.size()), font,
                          layout, &format, &brush);
  }

  void fillEllipse(const Rect& area, Color color) override {
    if (area.isEmpty() || alphaOf(color) == 0) return;
    Gdiplus::SolidBrush brush(toGdi(color));
    graphics_->FillEllipse(&brush, area.left, area.top, area.width(),
                           area.height());
  }

  // ── 编辑类文本：一次排版，多处共用 ──
  // 格式与 native::advanceText / native::runOffsets 同源，见 applyRunFormat 的注释。
  void drawRunWith(const std::string& utf8, const Rect& box, Color color,
                   int fontSize, bool bold, bool mono,
                   bool italic = false,
                   const std::string& family = std::string()) {
    if (utf8.empty() || box.isEmpty() || alphaOf(color) == 0) return;
    const std::wstring wide = toWide(utf8);
    if (wide.empty()) return;
    prepareTextHint(box);

    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    applyRunFormat(format);

    // GenericTypographic 按含降部的字体行框居中，拉丁小写在框里视觉上偏低；
    // 与中文一起看也像是贴着下沿。整行上移一点光学补偿（见 textOpticalBias）。
    const int bias = textOpticalBias(fontSize);
    const Rect textBox{box.left, box.top - bias, box.right, box.bottom - bias};

    if (!hasEmoji(wide)) {
      Gdiplus::Font* font =
          cachedFont(fontSize, bold, mono, false, italic, family);
      if (font == nullptr) return;
      // 透明窗口上 ClearType 的亚像素覆盖需要逐通道反解（与 drawText 同一
      // 条路径）；否则使用 drawRun 的控件在亚克力标题栏上反而退回灰度。
      if (!mono && drawTransparentClearType(wide, textBox, color, fontSize, 0,
                                            font, format)) {
        return;
      }
      // 不裁字：溢出由调用方的 pushClip 管。让 GDI+ 自己截断会把
      // 「最后一行只差一个像素」变成「整个字没了」。
      const Gdiplus::RectF layout(
          static_cast<Gdiplus::REAL>(textBox.left),
          static_cast<Gdiplus::REAL>(textBox.top),
          static_cast<Gdiplus::REAL>(textBox.width()),
          static_cast<Gdiplus::REAL>(textBox.height()));
      graphics_->DrawString(wide.c_str(), static_cast<INT>(wide.size()), font,
                            layout, &format, &brush);
      return;
    }
    const std::vector<TextRun> runs = splitEmojiRuns(wide);
    int x = textBox.left;
    for (const TextRun& run : runs) {
      if (run.emoji) {
        const int width = emojiMetrics(run.text, fontSize).width;
        drawEmojiRun(graphics_, run.text, x, textBox, color, fontSize, bold,
                     format);
        x += width;
        continue;
      }
      Gdiplus::Font* font =
          cachedFont(fontSize, bold, mono, false, italic, family);
      if (font == nullptr) continue;
      const int width = measureRunWidth(graphics_, run.text, font, format);
      const Gdiplus::RectF layout(
          static_cast<Gdiplus::REAL>(x),
          static_cast<Gdiplus::REAL>(textBox.top),
          static_cast<Gdiplus::REAL>(std::max(textBox.width(),
                                              width + fontSize * 4)),
          static_cast<Gdiplus::REAL>(textBox.height()));
      graphics_->DrawString(run.text.c_str(),
                            static_cast<INT>(run.text.size()), font, layout,
                            &format, &brush);
      x += width;
    }
  }

  void drawRun(const std::string& utf8, const Rect& box, Color color,
               int fontSize, bool bold) override {
    drawRunWith(utf8, box, color, fontSize, bold, false);
  }

  void drawRunMono(const std::string& utf8, const Rect& box, Color color,
                   int fontSize, bool bold) override {
    drawRunWith(utf8, box, color, fontSize, bold, true);
  }

  void drawRunStyled(const std::string& utf8, const Rect& box, Color color,
                     int fontSize, bool bold, bool italic,
                     const std::string& family) override {
    drawRunWith(utf8, box, color, fontSize, bold, false, italic, family);
  }

  void drawRunMonoStyled(const std::string& utf8, const Rect& box,
                         Color color, int fontSize, bool bold, bool italic,
                         const std::string& family) override {
    drawRunWith(utf8, box, color, fontSize, bold, true, italic, family);
  }

  // 逐字形绘制。每个码点画在自己的整数原点上，所以串长变化不会让前面的字
  // 重新分摊亚像素推进量（见 Canvas::drawRunAt 的注释）。
  //
  // 为什么每个字形仍用同一份 `StringFormat`：`GenericTypographic` 的排版
  // 原点就是 box.left，与 `runOffsets` 的前缀推进量是同一套度量。换成普通
  // `DrawString` 的话每个字会自带 em/6 留白，插入点立刻错位。
  void drawRunAtWith(const std::string& utf8,
                     const std::vector<int>& offsets, int originX,
                     const Rect& box, Color color, int fontSize, bool bold,
                     bool mono) {
    if (utf8.empty() || box.isEmpty() || alphaOf(color) == 0) return;
    const std::wstring wide = toWide(utf8);
    if (wide.empty()) return;
    prepareTextHint(box);

    Gdiplus::SolidBrush brush(toGdi(color));
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    applyRunFormat(format);

    const int bias = textOpticalBias(fontSize);
    const Rect textBox{box.left, box.top - bias, box.right, box.bottom - bias};

    // 逐码点走；代理对合成一个字符（一次画两个码元）。
    // emoji 按簇画整张彩色位图（ZWJ 序列/肤色修饰不能被拆开），普通字符仍逐字。
    const std::vector<WideCp> cps = decodeWide(wide);
    std::size_t index = 0;
    while (index < cps.size()) {
      const int x = originX + (index < offsets.size() ? offsets[index] : 0);
      if (cpIsEmoji(cps, index)) {
        const std::size_t end = emojiClusterEnd(cps, index);
        const std::wstring part = clusterText(wide, cps, index, end);
        drawEmojiRun(graphics_, part, x, textBox, color, fontSize, bold,
                     format);
        index = end;
        continue;
      }
      const WideCp& item = cps[index];
      Gdiplus::Font* font = cachedFont(fontSize, bold, mono, false);
      if (font != nullptr) {
        // 矩形给足宽度：DrawString 按传入矩形排版，窄了尾部字形直接不画。
        // 可视范围由调用方的 pushClip 控制。
        const Gdiplus::RectF layout(
            static_cast<Gdiplus::REAL>(x),
            static_cast<Gdiplus::REAL>(textBox.top),
            static_cast<Gdiplus::REAL>(std::max(textBox.width(),
                                                fontSize * 4)),
            static_cast<Gdiplus::REAL>(textBox.height()));
        graphics_->DrawString(wide.c_str() + item.at,
                              static_cast<INT>(item.len), font, layout,
                              &format, &brush);
      }
      ++index;
    }
  }

  void drawRunAt(const std::string& utf8, const std::vector<int>& offsets,
                 int originX, const Rect& box, Color color, int fontSize,
                 bool bold) override {
    drawRunAtWith(utf8, offsets, originX, box, color, fontSize, bold, false);
  }

  void drawRunAtMono(const std::string& utf8,
                     const std::vector<int>& offsets, int originX,
                     const Rect& box, Color color, int fontSize,
                     bool bold) override {
    drawRunAtWith(utf8, offsets, originX, box, color, fontSize, bold, true);
  }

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
    strokePathF(path, static_cast<float>(thickness), color);
  }

  void strokePathF(const Path& path, float thickness, Color color) override {
    if (path.empty() || alphaOf(color) == 0 || thickness <= 0.0f) return;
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

  // 带角度与采样方式的位图。两件事互不相干，只是都只在这一层能表达：
  //
  //   * `nearest` 关掉插值：看图放大到 3 倍以上时，用户要看的是像素格，
  //     而不是被双三次抹开的糊块。
  //   * `quarterTurns` 绕 area 中心旋转。**必须先转再画**，并且把绘制原点
  //     平移到中心——`RotateTransform` 绕的是坐标系原点 (0,0)，直接转会把
  //     图甩到窗口左上角外面去。
  void drawImageRotated(const Image& image, const Rect& area, int quarterTurns,
                        bool nearest) override {
    if (area.isEmpty() || image.bitmap == nullptr) return;

    const int turns = ((quarterTurns % 4) + 4) % 4;

    // 插值模式按开关二选一。`NearestNeighbor` 与 `HighQualityBicubic` 是
    // 两个极端：前者原样取最近的源像素，后者做完整重采样。中间几档在这里
    // 没有意义——看图要的是「像素格」或「平滑」二选一。
    if (nearest) {
      graphics_->SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
      // 最近邻必须关掉像素对齐：默认的 `PixelOffsetModeDefault` 会把坐标当
      // 像素左上角，放大后每个源像素的边界落在屏幕像素中间，边缘于是出现
      // 半格错位——看着像「像素格大小不一」。`Half` 把坐标当像素中心。
      graphics_->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    } else {
      graphics_->SetInterpolationMode(
          Gdiplus::InterpolationModeHighQualityBicubic);
    }

    if (turns == 0) {
      graphics_->DrawImage(image.bitmap, area.left, area.top, area.width(),
                           area.height());
      return;
    }

    // 绕 area 中心转。坐标系在 area 中心平移之后再打旋，那时 area 自己
    // 应当是「以中心为原点」的矩形——所以先把它挪成 (-w/2, -h/2, w, h)，
    // 转完再让 DrawImage 把它画回原位。
    const Gdiplus::GraphicsState state = graphics_->Save();
    const Gdiplus::REAL cx =
        static_cast<Gdiplus::REAL>(area.left) +
        static_cast<Gdiplus::REAL>(area.width()) * 0.5f;
    const Gdiplus::REAL cy =
        static_cast<Gdiplus::REAL>(area.top) +
        static_cast<Gdiplus::REAL>(area.height()) * 0.5f;
    graphics_->TranslateTransform(cx, cy);
    graphics_->RotateTransform(static_cast<Gdiplus::REAL>(turns) * 90.0f);
    // 奇数圈之后宽高互换：绕中心转 90° 的图要按「高 × 宽」摆放才对得上
    // 原始比例，否则会被拉成新的宽高比。
    const Gdiplus::REAL w = static_cast<Gdiplus::REAL>(
        turns % 2 == 0 ? area.width() : area.height());
    const Gdiplus::REAL h = static_cast<Gdiplus::REAL>(
        turns % 2 == 0 ? area.height() : area.width());
    graphics_->DrawImage(image.bitmap, -w * 0.5f, -h * 0.5f, w, h);
    graphics_->Restore(state);
  }

  // 任意角度 + 源子矩形 + alpha 的位图绘制。三者的理由见头文件。
  //
  // ── 为什么要按 destination 中心转，而不是把变换留在画布上 ──
  //
  // 画布上已有的 `translate` 只平移；旋转若也做到画布状态里，那么「图转
  // 一半、画网格、再画浮层」这几步都要各自把角度抵消掉，任何一处忘了就是
  // 整层错位。这里把旋转收进这一个调用、画完立刻 Restore，调用方看到的
  // 画布永远是不带旋针的那一份。
  void drawImageRegion(const Image& image, const Rect& source,
                       const Rect& destination, float degrees, bool nearest,
                       float alpha) override {
    if (image.bitmap == nullptr || source.isEmpty() || destination.isEmpty()) {
      return;
    }
    if (alpha <= 0.0f) return;

    if (nearest) {
      graphics_->SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
      // 与 `drawImageRotated` 同一条：最近邻下像素边界必须落在整数上，
      // 否则放大后每个源像素的格子大小不一。
      graphics_->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    } else {
      graphics_->SetInterpolationMode(
          Gdiplus::InterpolationModeHighQualityBicubic);
    }

    // 源矩形裁到图内：调用方按可见区域算出来的框常会超出边界半格，
    // GDI+ 收到超出源尺寸的矩形会静默画错（错位或整块不画）。
    const Rect clip{0, 0, image.width, image.height};
    const Rect src = source.intersect(clip);
    if (src.isEmpty()) return;

    const Gdiplus::REAL dx = static_cast<Gdiplus::REAL>(destination.left);
    const Gdiplus::REAL dy = static_cast<Gdiplus::REAL>(destination.top);
    const Gdiplus::REAL dw = static_cast<Gdiplus::REAL>(destination.width());
    const Gdiplus::REAL dh = static_cast<Gdiplus::REAL>(destination.height());

    // alpha < 1 用 ColorMatrix 调，不走 `ImageAttributes::SetColorKey`：
    // 后者只能二值剔除，而交叉淡化要的是连续权重。
    Gdiplus::ImageAttributes attributes;
    if (alpha < 0.999f) {
      Gdiplus::ColorMatrix matrix = {};
      // 单位矩阵 + 第 4 行第 4 列换成 alpha：GDI+ 的 ColorMatrix 是行主序，
      // [3][3] 是整体的 alpha 比例。
      matrix.m[0][0] = 1.0f;
      matrix.m[1][1] = 1.0f;
      matrix.m[2][2] = 1.0f;
      matrix.m[3][3] = alpha;
      attributes.SetColorMatrix(&matrix, Gdiplus::ColorMatrixFlagsDefault,
                                Gdiplus::ColorAdjustTypeBitmap);
    }

    const Gdiplus::GraphicsState state = graphics_->Save();
    const bool rotated = degrees > -0.001f && degrees < 0.001f ? false : true;
    if (rotated) {
      // 绕 destination 中心旋转：先把原点挪到那里，再把矩形摆成以中心为
      // 原点（-w/2, -h/2）。
      const Gdiplus::REAL cx = dx + dw * 0.5f;
      const Gdiplus::REAL cy = dy + dh * 0.5f;
      graphics_->TranslateTransform(cx, cy);
      graphics_->RotateTransform(degrees);
      graphics_->DrawImage(
          image.bitmap,
          Gdiplus::RectF(-dw * 0.5f, -dh * 0.5f, dw, dh),
          static_cast<Gdiplus::REAL>(src.left),
          static_cast<Gdiplus::REAL>(src.top),
          static_cast<Gdiplus::REAL>(src.width()),
          static_cast<Gdiplus::REAL>(src.height()), Gdiplus::UnitPixel,
          alpha < 0.999f ? &attributes : nullptr);
    } else {
      graphics_->DrawImage(
          image.bitmap,
          Gdiplus::RectF(dx, dy, dw, dh),
          static_cast<Gdiplus::REAL>(src.left),
          static_cast<Gdiplus::REAL>(src.top),
          static_cast<Gdiplus::REAL>(src.width()),
          static_cast<Gdiplus::REAL>(src.height()), Gdiplus::UnitPixel,
          alpha < 0.999f ? &attributes : nullptr);
    }
    graphics_->Restore(state);
  }

  // 棋盘格：一次 TextureBrush 铺满，而不是几万次 fillRect。
  //
  // 做法与常见实现一致：先铺满浅色，再把「深色那一半」画成一张 2×2 格的
  // 小位图当纹理。用模式本身当纹理比逐格循环快两个数量级，而且格子相位
  // 由 Brush 的变换矩阵给（`phaseX/phaseY`）。
  void fillCheckerboard(const Rect& area, Color light, Color dark, int cell,
                        int phaseX, int phaseY) override {
    if (area.isEmpty() || cell <= 0) return;
    if (alphaOf(light) == 0 && alphaOf(dark) == 0) return;

    if (alphaOf(light) != 0) {
      Gdiplus::SolidBrush base(toGdi(light));
      graphics_->FillRectangle(&base, area.left, area.top, area.width(),
                               area.height());
    }
    if (alphaOf(dark) == 0) return;

    // 2×2 格的小图：左上与右下是深色，其余透明。铺成纹理后就是棋盘格。
    // 位图按（格宽, 配色）跨帧缓存，见 `checkerTileFor`。
    const int tile = cell * 2;
    Gdiplus::TextureBrush brush(checkerTileFor(cell, light, dark),
                                Gdiplus::WrapModeTile);
    // ── 相位锚在**视图原点**，不是 `area` 左上角 ──
    //
    // 早先这里是 `TranslateTransform(area.left - ox, area.top - oy)`，而
    // `area` 是调用方给的「图片框 ∩ 视图」——它每帧都随缩放和拖动画变。
    // 于是格子相位跟着图片框一起动：缩放时整片棋盘格看起来在闪。
    //
    // 正确的锚点是视图原点（`phaseX/phaseY`，AiPic 传 0,0）：图片在格子
    // 固定的「纸面」上移动，那才是棋盘格的语义。所以偏移量直接取
    // `-ox, -oy`，与 `area` 无关。
    const int ox = phaseX >= 0 ? phaseX % tile : (tile + phaseX % tile) % tile;
    const int oy = phaseY >= 0 ? phaseY % tile : (tile + phaseY % tile) % tile;
    brush.TranslateTransform(static_cast<Gdiplus::REAL>(-ox),
                             static_cast<Gdiplus::REAL>(-oy));
    graphics_->FillRectangle(&brush, area.left, area.top, area.width(),
                             area.height());
  }

  // ── 系统图标字形：按**墨迹**填满框 ──
  //
  // 返回 false 的两种情况：这台机器没装图标字体、或者 GDI+ 建不出这个字。
  // 两者都该让调用方退回手搓矢量。
  //
  // ── 为什么不直接把 `DrawString` 居中进框 ──
  //
  // 那样画出来的大小取决于「这个字形在它自己的字号格里占多少」：齿轮约
  // 0.86 格、减号只有 0.10 格高。同一个 `icon_size` 下减号会缩成一条几乎
  // 看不见的短线，而用户设的是「图标框的边长」——他要的是看得见的那块墨迹。
  //
  // 所以先量墨迹（`measureInk`），把字号放大到「墨迹的最长边 = 框的边长」，
  // 再按墨迹包围盒把绘制原点挪到框中心。这与 AiUI 的 `drawIconGlyph` 完全
  // 同构，也是「框 14 → 墨迹 10」这个比例能成立的原因（叉的墨迹约 0.72 格）。
  bool drawGlyph(int codepoint, const Rect& box, Color color) override {
    if (box.isEmpty() || alphaOf(color) == 0) return false;
    const wchar_t* family = pickIconFamily();
    if (family == nullptr) return false;

    const wchar_t unit[2] = {static_cast<wchar_t>(codepoint), L'\0'};
    const InkBox ink = measureInk(unit[0]);
    const int side = std::min(box.width(), box.height());
    if (side <= 0) return false;
    // 墨迹的最长边要等于 side，所以字号 = side / 那个比例。
    const float ratio = std::max(1.0f, std::max(ink.ratioW, ink.ratioH));
    const int fontSize =
        std::max(1, static_cast<int>(static_cast<float>(side) / ratio + 0.5f));

    Gdiplus::Font font(family, static_cast<Gdiplus::REAL>(fontSize),
                       Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    if (!font.IsAvailable()) return false;

    Gdiplus::SolidBrush brush(toGdi(color));
    // ── 按墨迹包围盒定位，不用 StringFormat 居中 ──
    //
    // `StringAlignmentCenter` 居中的是「字号的方格」，而方格四周的留白因字形
    // 而异（减号上下各空一大截），所以它居中的不是用户看到的那块墨迹。
    //
    // 这里直接算：墨迹中心要落在框中心，而绘制原点 = 墨迹原点 - 墨迹尺寸/2。
    const float inkWidth = ink.ratioW * static_cast<float>(fontSize);
    const float inkHeight = ink.ratioH * static_cast<float>(fontSize);
    const float centerX = static_cast<float>(box.left) +
                          static_cast<float>(box.width()) / 2.0f;
    const float centerY = static_cast<float>(box.top) +
                          static_cast<float>(box.height()) / 2.0f;
    const Gdiplus::REAL x = static_cast<Gdiplus::REAL>(std::lround(
        centerX - inkWidth / 2.0f - ink.originX * static_cast<float>(fontSize)));
    const Gdiplus::REAL y = static_cast<Gdiplus::REAL>(std::lround(
        centerY - inkHeight / 2.0f - ink.originY * static_cast<float>(fontSize)));

    graphics_->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    graphics_->DrawString(unit, 1, &font, Gdiplus::PointF(x, y), &brush);
    return true;
  }

  void pushClip(const Rect& area) override {
    states_.push_back(graphics_->Save());
    clipStack_.push_back(clip_);
    if (area.isEmpty()) {
      // 空裁剪：变成「什么都不画」。GDI+ 里宽高 0 的 SetClip 行为未定义，
      // 所以给一个空的矩形区域（坐标在窗口外）。
      graphics_->SetClip(Gdiplus::Rect(0, 0, 0, 0), Gdiplus::CombineModeIntersect);
      clip_ = Rect{};
      return;
    }
    graphics_->SetClip(
        Gdiplus::RectF(static_cast<Gdiplus::REAL>(area.left),
                       static_cast<Gdiplus::REAL>(area.top),
                       static_cast<Gdiplus::REAL>(area.width()),
                       static_cast<Gdiplus::REAL>(area.height())),
        Gdiplus::CombineModeIntersect);
    clip_ = clip_.intersect(area.moved(offsetX_, offsetY_));
  }

  void pushClipRound(const Rect& area, int radius) override {
    states_.push_back(graphics_->Save());
    clipStack_.push_back(clip_);
    if (area.isEmpty() || radius <= 0) {
      if (area.isEmpty()) {
        graphics_->SetClip(Gdiplus::Rect(0, 0, 0, 0), Gdiplus::CombineModeIntersect);
        clip_ = Rect{};
      } else {
        graphics_->SetClip(
            Gdiplus::RectF(static_cast<Gdiplus::REAL>(area.left),
                           static_cast<Gdiplus::REAL>(area.top),
                           static_cast<Gdiplus::REAL>(area.width()),
                           static_cast<Gdiplus::REAL>(area.height())),
            Gdiplus::CombineModeIntersect);
        clip_ = clip_.intersect(area.moved(offsetX_, offsetY_));
      }
      return;
    }
    Gdiplus::GraphicsPath path;
    addRoundRectF(path,
                  Gdiplus::RectF(static_cast<Gdiplus::REAL>(area.left),
                                 static_cast<Gdiplus::REAL>(area.top),
                                 static_cast<Gdiplus::REAL>(area.width()),
                                 static_cast<Gdiplus::REAL>(area.height())),
                  static_cast<Gdiplus::REAL>(radius));
    graphics_->SetClip(&path, Gdiplus::CombineModeIntersect);
    clip_ = clip_.intersect(area.moved(offsetX_, offsetY_));
  }

  void popClip() override {
    if (states_.empty()) return;
    graphics_->Restore(states_.back());
    states_.pop_back();
    if (!clipStack_.empty()) {
      clip_ = clipStack_.back();
      clipStack_.pop_back();
    }
  }

  void translate(int dx, int dy) override {
    graphics_->TranslateTransform(static_cast<Gdiplus::REAL>(dx),
                                  static_cast<Gdiplus::REAL>(dy));
    offsetX_ += dx;
    offsetY_ += dy;
  }

 private:
  // 透明窗口里文字改回 ClearType 的前提是背后有一块不透明底色。只有真的
  // 铺过 alpha=255 的填充才算数；记下来后，文本绘制时按命中与否切渲染提示。
  // 坐标存窗口坐标（把 translate 的累积偏移算进去，再裁到当前 clip）。
  //
  // 半透明填充也记下来：纯透明区域可以用下面的 alpha 编码路径近似 ClearType，
  // 但半透明浮层（例如深色提示条）背后的实际底色不是亚克力，估算的 backdrop
  // 会错位，所以那里仍退回普通灰度 AA。
  void recordFill(const Rect& area, Color color) {
    if (!trackOpaque_) return;
    const BYTE alpha = alphaOf(color);
    if (alpha == 0) return;
    const Rect box = area.moved(offsetX_, offsetY_).intersect(clip_);
    if (box.isEmpty()) return;
    if (alpha == 255) {
      opaqueRects_.push_back(box);
    } else {
      translucentRects_.push_back(box);
    }
  }

  bool coversOpaque(const Rect& box) const {
    // 只判**这一帧真的会落笔**的那部分：viewport / 脏区会把首行或末行裁掉
    // 一截，而裁掉的部分不需要底色。早先拿完整 box 去比，部分重绘时被裁到
    // 视口外的首行会从 ClearType 掉成灰度 AA，而下一次整窗重绘又变回来——
    // 选中文字时第一行看起来像在模糊动画。
    const Rect target = box.moved(offsetX_, offsetY_).intersect(clip_);
    if (target.isEmpty()) return false;
    for (auto it = opaqueRects_.rbegin(); it != opaqueRects_.rend(); ++it) {
      if (it->left <= target.left && it->top <= target.top &&
          it->right >= target.right && it->bottom >= target.bottom) {
        return true;
      }
    }
    return false;
  }

  bool touchesTranslucent(const Rect& box) const {
    const Rect target = box.moved(offsetX_, offsetY_).intersect(clip_);
    if (target.isEmpty()) return false;
    for (auto it = translucentRects_.rbegin(); it != translucentRects_.rend();
         ++it) {
      if (it->left < target.right && it->right > target.left &&
          it->top < target.bottom && it->bottom > target.top) {
        return true;
      }
    }
    return false;
  }

  // ── 纯透明区域里的 ClearType ──
  //
  // 透明窗口的位图是逐像素 alpha 的，GDI+ 的 ClearType 直接画上去会把每个
  // 像素写成 alpha=255 的亚像素彩边（还按黑底混合），所以以前只能退回灰度
  // GridFit，12~14px 文字在标题栏上明显比面板里虚。
  //
  // 做法：先在临时不透明位图上用 ClearType 画出同样的文字，颜色 T 画在每通道
  // 取反的已知底色 B 上；逐通道反解出亚像素覆盖率 cov_c = (B - C)/(B - T)。
  // 再把覆盖率编码成一张预乘 ARGB 位图：
  //   A = max(cov_R, cov_G, cov_B)
  //   S_c = T_c * cov_c + D_c * (A - cov_c)
  // 其中 D 是按 Window::background 叠在中灰上估算的亚克力底色。这样画回
  // 主画布时，相对真实底色近似得到 ClearType 的覆盖率，又只改像素 alpha，
  // 不会把透明区域变成不透明块。覆盖率向灰度混 20%，降低模糊底色与估算值
  // 不完全一致时的彩边敏感度。
  bool drawTransparentClearType(const std::wstring& text, const Rect& box,
                                Color color, int fontSize, int align,
                                Gdiplus::Font* font,
                                const Gdiplus::StringFormat& format) {
    if (!trackOpaque_ || alphaOf(color) != 255) return false;
    if (font == nullptr || text.empty()) return false;
    if (coversOpaque(box) || touchesTranslucent(box)) return false;

    // 量出自然文本宽度（不换行、不裁剪），用于决定临时位图范围；文本比
    // box 宽时会溢出 box，不能只按 box 大小建临时位图，否则会被硬裁。
    Gdiplus::RectF measured;
    const Gdiplus::RectF measureLayout(
        0.0f, 0.0f, 1000000.0f,
        static_cast<Gdiplus::REAL>(std::max(1, box.height())));
    const bool measuredOk =
        graphics_->MeasureString(text.c_str(), static_cast<INT>(text.size()),
                                 font, measureLayout, &format,
                                 &measured) == Gdiplus::Ok;
    const float textW =
        measuredOk ? measured.Width : static_cast<float>(box.width());
    const float textH =
        measuredOk ? measured.Height : static_cast<float>(box.height());
    const float pad = static_cast<float>(std::max(4, fontSize + 4));

    float left = static_cast<float>(box.left);
    float right = static_cast<float>(box.right);
    if (align == 1) {
      const float center = (left + right) * 0.5f;
      left = std::min(left, center - textW * 0.5f);
      right = std::max(right, center + textW * 0.5f);
    } else if (align == 2) {
      left = std::min(left, right - textW);
    } else {
      right = std::max(right, left + textW);
    }
    float top = static_cast<float>(box.top);
    float bottom = static_cast<float>(box.bottom);
    if (textH > static_cast<float>(box.height())) {
      const float center = (top + bottom) * 0.5f;
      top = std::min(top, center - textH * 0.5f);
      bottom = std::max(bottom, center + textH * 0.5f);
    }
    Rect region{
        static_cast<int>(std::floor(left - pad)),
        static_cast<int>(std::floor(top - pad)),
        static_cast<int>(std::ceil(right + pad)),
        static_cast<int>(std::ceil(bottom + pad))};
    region = region.intersect(clip_.moved(-offsetX_, -offsetY_));
    if (region.isEmpty()) return true;
    const int width = region.width();
    const int height = region.height();
    if (width <= 0 || height <= 0) return true;
    // 异常长的文本/极端裁剪下宁可退回灰度，也不分配过大的临时位图。
    if (static_cast<long long>(width) * static_cast<long long>(height) >
        4000000LL) {
      return false;
    }

    const int tR = colorRed(color);
    const int tG = colorGreen(color);
    const int tB = colorBlue(color);
    // 每个通道都选离前景色最远的端点做底：既保证反解时除数足够大，也避免
    // 浅色/白色文字在纯白底上算不出覆盖率。
    const int bgR = tR > 127 ? 0 : 255;
    const int bgG = tG > 127 ? 0 : 255;
    const int bgB = tB > 127 ? 0 : 255;

    Gdiplus::Bitmap temp(width, height, PixelFormat32bppARGB);
    if (temp.GetLastStatus() != Gdiplus::Ok) return false;
    {
      Gdiplus::Graphics tempGraphics(&temp);
      tempGraphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      tempGraphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
      tempGraphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
      tempGraphics.Clear(Gdiplus::Color(255, static_cast<BYTE>(bgR),
                                        static_cast<BYTE>(bgG),
                                        static_cast<BYTE>(bgB)));
      tempGraphics.SetTextRenderingHint(
          Gdiplus::TextRenderingHintClearTypeGridFit);
      Gdiplus::SolidBrush brush(toGdi(color));
      const Gdiplus::RectF layout(
          static_cast<Gdiplus::REAL>(box.left - region.left),
          static_cast<Gdiplus::REAL>(box.top - region.top),
          static_cast<Gdiplus::REAL>(box.width()),
          static_cast<Gdiplus::REAL>(box.height()));
      if (tempGraphics.DrawString(text.c_str(),
                                  static_cast<INT>(text.size()), font, layout,
                                  &format, &brush) != Gdiplus::Ok) {
        return false;
      }
    }

    Gdiplus::BitmapData source{};
    const Gdiplus::Rect lockRect(0, 0, width, height);
    if (temp.LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                      PixelFormat32bppARGB,
                      &source) != Gdiplus::Ok) {
      return false;
    }

    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) *
                                      static_cast<std::size_t>(height));
    const double invR = 1.0 / static_cast<double>(bgR - tR);
    const double invG = 1.0 / static_cast<double>(bgG - tG);
    const double invB = 1.0 / static_cast<double>(bgB - tB);
    const double backdropR = static_cast<double>(colorRed(backdrop_));
    const double backdropG = static_cast<double>(colorGreen(backdrop_));
    const double backdropB = static_cast<double>(colorBlue(backdrop_));
    constexpr double kFringeKeep = 0.8;
    auto clamp01 = [](double value) {
      return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
    };
    auto toByte = [](double value) {
      return static_cast<int>(value + 0.5);
    };
    const auto* sourcePixels = static_cast<const std::uint8_t*>(source.Scan0);
    for (int y = 0; y < height; ++y) {
      const auto* row =
          sourcePixels + static_cast<std::ptrdiff_t>(y) * source.Stride;
      auto* destination =
          pixels.data() + static_cast<std::size_t>(y) * width;
      for (int x = 0; x < width; ++x) {
        const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
        // LockBits(PixelFormat32bppARGB) 在小端上按 B,G,R,A 排列。
        double covR = clamp01((bgR - static_cast<double>(p[2])) * invR);
        double covG = clamp01((bgG - static_cast<double>(p[1])) * invG);
        double covB = clamp01((bgB - static_cast<double>(p[0])) * invB);
        const double mean = (covR + covG + covB) / 3.0;
        covR = mean + (covR - mean) * kFringeKeep;
        covG = mean + (covG - mean) * kFringeKeep;
        covB = mean + (covB - mean) * kFringeKeep;
        const double alpha = std::max(covR, std::max(covG, covB));
        const int a = toByte(alpha * 255.0);
        if (a <= 0) {
          destination[x] = 0;
          continue;
        }
        int r = toByte(static_cast<double>(tR) * covR +
                       backdropR * (alpha - covR));
        int g = toByte(static_cast<double>(tG) * covG +
                       backdropG * (alpha - covG));
        int b = toByte(static_cast<double>(tB) * covB +
                       backdropB * (alpha - covB));
        r = std::min(a, std::min(255, std::max(0, r)));
        g = std::min(a, std::min(255, std::max(0, g)));
        b = std::min(a, std::min(255, std::max(0, b)));
        destination[x] = (static_cast<std::uint32_t>(a) << 24) |
                         (static_cast<std::uint32_t>(r) << 16) |
                         (static_cast<std::uint32_t>(g) << 8) |
                         static_cast<std::uint32_t>(b);
      }
    }
    temp.UnlockBits(&source);

    Gdiplus::Bitmap result(width, height, width * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(pixels.data()));
    if (result.GetLastStatus() != Gdiplus::Ok) return false;
    const Gdiplus::GraphicsState state = graphics_->Save();
    graphics_->SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    graphics_->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics_->SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    graphics_->DrawImage(&result, region.left, region.top, width, height);
    graphics_->Restore(state);
    return true;
  }

  void prepareTextHint(const Rect& box) {
    if (!trackOpaque_) {
      // 不透明窗口整窗有底：图标（drawGlyph）会把提示临时改成灰度 AA，
      // 每段文本重新声明一次，避免图标之后的文字一路跟着变虚。
      graphics_->SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
      return;
    }
    graphics_->SetTextRenderingHint(
        coversOpaque(box) ? Gdiplus::TextRenderingHintClearTypeGridFit
                          : Gdiplus::TextRenderingHintAntiAliasGridFit);
  }

  // 圆角矩形路径。用浮点坐标：整数半径在 150% DPI 下会落到半像素上，
  // 弧与直线的接缝处于是露一条 1px 的浅缝——那正是「圆角做得不行」的
  // 常见来源。半径夹到短边的一半，否则两个圆角会互相吃掉。
  static void addRoundRectF(Gdiplus::GraphicsPath& path,
                            const Gdiplus::RectF& box, Gdiplus::REAL radius) {
    const Gdiplus::REAL limit =
        (std::min)(box.Width, box.Height) * 0.5f;
    if (radius > limit) radius = limit;
    if (radius <= 0.0f) {
      path.AddRectangle(box);
      return;
    }
    const Gdiplus::REAL d = radius * 2.0f;
    path.AddArc(box.X, box.Y, d, d, 180.0f, 90.0f);
    path.AddArc(box.X + box.Width - d, box.Y, d, d, 270.0f, 90.0f);
    path.AddArc(box.X + box.Width - d, box.Y + box.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(box.X, box.Y + box.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
  }

  static void addRoundRect(Gdiplus::GraphicsPath& path, const Rect& area,
                           int arc) {
    addRoundRectF(path,
                  Gdiplus::RectF(static_cast<Gdiplus::REAL>(area.left),
                                 static_cast<Gdiplus::REAL>(area.top),
                                 static_cast<Gdiplus::REAL>(area.width()),
                                 static_cast<Gdiplus::REAL>(area.height())),
                  static_cast<Gdiplus::REAL>(arc) * 0.5f);
  }

  Gdiplus::Graphics* graphics_;
  bool trackOpaque_ = false;
  Color backdrop_ = 0xFFC0C0C0;
  int offsetX_ = 0;
  int offsetY_ = 0;
  Rect clip_;
  std::vector<Gdiplus::GraphicsState> states_;
  std::vector<Rect> clipStack_;
  std::vector<Rect> opaqueRects_;
  std::vector<Rect> translucentRects_;
};

// ── 离屏目标 ──

struct Offscreen {
  HDC memoryDc = nullptr;
  HBITMAP bitmap = nullptr;
  // DIB 段的内存。用 `CreateDIBSection` 而不是 `CreateCompatibleBitmap`：后者
  // 建的是**设备相关位图**（DDB），GDI+ 拿它当绘制目标时每画一条路径都要
  // 先在 DIB 与 DDB 之间转换一次，整窗重画的代价因此高一个数量级（实测
  // 960x720 上一帧 22.8ms，其中文本一次 `DrawString` 就要 0.33ms）。
  // DIB 段是 GDI+ 的原生目标，绘制直接落在内存上。
  //
  // 下面 `bits` 只用于断言「段真的建出来了」与调试，绘制路径不碰它。
  void* bits = nullptr;
  int width = 0;
  int height = 0;
  // 透明窗口专用：先画到 GDI+ 的预乘 ARGB 位图，再把原始字节拷进 DIB。
  // 未绘制区域 alpha=0 才能让 DWM Acrylic 透出来；直接往 HDC 画会把
  // alpha 写成 255，DWM 就把纯黑当成不透明内容。
  Gdiplus::Bitmap* transparentBitmap = nullptr;
  int transparentWidth = 0;
  int transparentHeight = 0;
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
  delete offscreen->transparentBitmap;
  offscreen->transparentBitmap = nullptr;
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
  delete offscreen->transparentBitmap;
  offscreen->transparentBitmap = nullptr;
  offscreen->transparentWidth = 0;
  offscreen->transparentHeight = 0;
  HWND window = static_cast<HWND>(windowHandle);
  HDC screen = GetDC(window);
  if (offscreen->bitmap != nullptr) {
    if (offscreen->memoryDc != nullptr) SelectObject(offscreen->memoryDc, nullptr);
    DeleteObject(offscreen->bitmap);
    offscreen->bitmap = nullptr;
    offscreen->bits = nullptr;
  }

  // 32bpp、自上而下（`biHeight` 为负）。为什么必须是 DIB 而不是
  // `CreateCompatibleBitmap`：见 `Offscreen::bits` 的注释。
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  offscreen->bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS,
                                       &offscreen->bits, nullptr, 0);
  if (screen != nullptr) ReleaseDC(window, screen);
  if (offscreen->bitmap != nullptr && offscreen->memoryDc != nullptr) {
    SelectObject(offscreen->memoryDc, offscreen->bitmap);
  }
  offscreen->width = width;
  offscreen->height = height;
}

namespace {

Gdiplus::Bitmap* ensureTransparentBitmap(Offscreen* offscreen) {
  if (offscreen->transparentBitmap != nullptr &&
      offscreen->transparentWidth == offscreen->width &&
      offscreen->transparentHeight == offscreen->height) {
    return offscreen->transparentBitmap;
  }
  delete offscreen->transparentBitmap;
  offscreen->transparentBitmap = nullptr;
  offscreen->transparentWidth = 0;
  offscreen->transparentHeight = 0;
  if (offscreen->width <= 0 || offscreen->height <= 0) return nullptr;
  auto* bitmap = new Gdiplus::Bitmap(offscreen->width, offscreen->height,
                                     PixelFormat32bppPARGB);
  if (bitmap == nullptr || bitmap->GetLastStatus() != Gdiplus::Ok) {
    delete bitmap;
    return nullptr;
  }
  offscreen->transparentBitmap = bitmap;
  offscreen->transparentWidth = offscreen->width;
  offscreen->transparentHeight = offscreen->height;
  return bitmap;
}

// 透明窗口未铺底色的区域由 DWM Acrylic 呈现：Window::background 作为着色
// 色叠在模糊后的桌面背景上。亚克力实际透出的亮度取决于桌面，这里用中灰作
// 中性估计，只用于把文字覆盖率编码成预乘 alpha 时估算边缘底色。
Color acrylicBackdrop(Color tint) {
  const int alpha = colorAlpha(tint);
  const int inverse = 255 - alpha;
  auto mix = [alpha, inverse](int channel) {
    return (channel * alpha + 128 * inverse + 127) / 255;
  };
  return makeColor(mix(colorRed(tint)), mix(colorGreen(tint)),
                   mix(colorBlue(tint)));
}

}  // namespace

void presentOffscreen(Offscreen* offscreen, void* windowHandle, Window* window) {
  if (offscreen == nullptr || window == nullptr) return;
  if (offscreen->memoryDc == nullptr || offscreen->bitmap == nullptr) return;

  // 双缓冲：先画到内存位图，再一次性 BitBlt。直接画窗口 DC 会在
  // WM_ERASEBKGND 与 WM_PAINT 之间闪一下黑。
  //
  // ── 局部重绘 ──
  // `dirty` 非空时只画那一块、也只贴那一块。内存位图里其余部分是**上一帧
  // 留下的内容**，而屏幕上那块本来就没变过——两者一致，所以不必重画。
  //
  // 为什么整棵树仍然走一遍：每个视图自己 `pushClip`，落在脏区外的图元被
  // 窗口层那一刀切掉。代价是遍历，收益是「不必逐块拆绘制逻辑」。
  const Rect bounds{0, 0, offscreen->width, offscreen->height};
  const Rect dirty = window->dirtyAreaForPresent();
  const Rect box = dirty.isEmpty() ? bounds : dirty.intersect(bounds);
  if (box.isEmpty()) {
    window->clearDirtyArea();
    return;
  }

  if (window->transparent) {
    Gdiplus::Bitmap* alpha = ensureTransparentBitmap(offscreen);
    if (alpha != nullptr) {
      {
        Gdiplus::Graphics graphics(alpha);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        // 透明层做 alpha 合成：未铺底色的区域保持透明，ClearType 在透明位图上
        // 会写入不透明的亚像素彩边，只能走灰度抗锯齿；但必须带 GridFit，
        // 否则 12~14px 中文没有字形对齐，笔画发虚（ClearType 交给画布按
        // 是否铺过不透明底色逐段决定）。
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        if (dirty.isEmpty()) {
          graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
        } else {
          graphics.SetClip(Gdiplus::Rect(box.left, box.top, box.width(),
                                         box.height()));
          graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
          Gdiplus::SolidBrush clear(Gdiplus::Color(0, 0, 0, 0));
          graphics.FillRectangle(&clear, box.left, box.top, box.width(),
                                 box.height());
          graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
          graphics.ResetClip();
        }
        GdiplusCanvas canvas(&graphics, true,
                              acrylicBackdrop(window->background));
        window->paintInto(canvas);
      }
      Gdiplus::BitmapData data{};
      const Gdiplus::Rect lockRect(box.left, box.top, box.width(),
                                   box.height());
      if (alpha->LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                          PixelFormat32bppPARGB,
                          &data) == Gdiplus::Ok) {
        const auto* source = static_cast<const std::uint8_t*>(data.Scan0);
        auto* destination = static_cast<std::uint8_t*>(offscreen->bits);
        const std::size_t rowBytes =
            static_cast<std::size_t>(box.width()) * 4u;
        for (int row = 0; row < box.height(); ++row) {
          const auto* sourceRow =
              source + static_cast<std::ptrdiff_t>(row) * data.Stride;
          auto* destinationRow =
              destination +
              (static_cast<std::size_t>(box.top + row) *
                   static_cast<std::size_t>(offscreen->width) +
               static_cast<std::size_t>(box.left)) *
                  4u;
          std::memcpy(destinationRow, sourceRow, rowBytes);
        }
        alpha->UnlockBits(&data);
      }
    }
  } else {
    Gdiplus::Graphics graphics(offscreen->memoryDc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    // ── 像素偏移必须设成 Half，否则 1px 线一律糊成两行 ──
    //
    // GDI+ 默认（PixelOffsetModeDefault）把坐标当成像素的**左上角**：一条
    // 1px 描边圆角矩形，路径又是按「内收半个线宽」算的（见 strokeRoundRect），
    // 于是路径落在 X.5 上，跨在两行像素之间各占一半覆盖率——画面上是一条
    // 两行宽的浅灰，而不是一行实色。
    //
    // 实测（同一个圆角矩形，1px、#D0D5DD、底色 #F7F7F7）：
    //   Default + 内收半个线宽 → 两行都是 E7EAEE（各 ~46% 覆盖）
    //   Half    + 内收半个线宽 → 一行 208,213,221（100% 覆盖，就是原色）
    //
    // Half 把坐标当像素**中心**，正好抵消那半个线宽的内收。填充也一起变实：
    // `fillRoundRect` 在整数坐标上不再有半格抗锯齿边。
    //
    // AiUI 的绘制后端一直是这么设的（painter_windows.cpp），这里漏了，症状
    // 就是用户报的「灰色边框线条看起来很模糊」——线本身没错，是它被劈成了
    // 两行。
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    GdiplusCanvas canvas(&graphics);
    window->paintInto(canvas);
  }

  HWND handle = static_cast<HWND>(windowHandle);
  HDC windowDc = GetDC(handle);
  if (windowDc != nullptr) {
    BitBlt(windowDc, box.left, box.top, box.width(), box.height(),
           offscreen->memoryDc, box.left, box.top, SRCCOPY);
    ReleaseDC(handle, windowDc);
  }
  window->clearDirtyArea();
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
  Gdiplus::StringFormat format;
  format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::RectF box;

  if (hasEmoji(wide)) {
    const std::vector<TextRun> runs = splitEmojiRuns(wide);
    float totalWidth = 0.0f;
    float maxHeight = 0.0f;
    for (const TextRun& run : runs) {
      if (run.emoji) {
        const EmojiMetrics metrics = emojiMetrics(run.text, pixelSize);
        totalWidth += static_cast<float>(metrics.width);
        maxHeight = std::max(maxHeight, static_cast<float>(metrics.height));
        continue;
      }
      Gdiplus::Font* font = cachedFont(pixelSize, bold, false, false);
      if (font == nullptr) continue;
      Gdiplus::RectF measured;
      const Gdiplus::RectF layout(0, 0,
                                  static_cast<Gdiplus::REAL>(run.text.size() + 1) *
                                      4096.0f,
                                  4096.0f);
      if (graphics.MeasureString(run.text.c_str(),
                                 static_cast<INT>(run.text.size()), font, layout,
                                 &format, &measured) == Gdiplus::Ok) {
        totalWidth += measured.Width;
        maxHeight = std::max(maxHeight, measured.Height);
      }
    }
    return Size{static_cast<int>(totalWidth + 0.999f),
                static_cast<int>(maxHeight + 0.999f)};
  }

  Gdiplus::Font* font = cachedFont(pixelSize, bold);
  if (font == nullptr) return Size{0, fallback};
  Gdiplus::RectF measured;
  graphics.MeasureString(wide.c_str(), static_cast<INT>(wide.size()), font,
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

int textOpticalBias(int pixelSize) {
  // 微软雅黑的拉丁小写比中文重心低约 0.1em：按字体行框居中时，纯小写文件名、
  // 英文字段看起来低于行中心，中文也略贴下沿。取约 0.075em（13/14px 时
  // 为 1px）上移做光学补偿，让中英文混排与行内图标/复选框的视觉中心对齐。
  if (pixelSize <= 0) return 0;
  return (pixelSize * 3 + 20) / 40;
}

// ── 编辑类文本的排版辅助 ──
//
// 与 Canvas::drawRun / Canvas::runOffsets 用同一套 StringFormat（见
// applyRunFormat）。这条同源是「光标落在字与字之间」的唯一保证。

int advanceTextStyled(const std::string& utf8, int pixelSize, bool bold,
                      bool mono, bool italic, const std::string& family) {
  if (utf8.empty()) return 0;
  Gdiplus::Graphics* graphics = measureGraphics();
  if (graphics == nullptr) return 0;
  const std::wstring wide = toWide(utf8);
  if (wide.empty()) return 0;

  Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
  applyRunFormat(format);
  if (hasEmoji(wide)) {
    const std::vector<TextRun> runs = splitEmojiRuns(wide);
    int total = 0;
    for (const TextRun& run : runs) {
      if (run.emoji) {
        total += emojiMetrics(run.text, pixelSize).width;
        continue;
      }
      Gdiplus::Font* font =
          cachedFont(pixelSize, bold, mono, false, italic, family);
      if (font == nullptr) continue;
      const INT count = static_cast<INT>(run.text.size());
      const Gdiplus::RectF box(0, 0,
                               static_cast<Gdiplus::REAL>(count + 1) * 4096.0f,
                               4096.0f);
      Gdiplus::RectF bounds;
      if (graphics->MeasureString(run.text.c_str(), count, font, box, &format,
                                  &bounds) == Gdiplus::Ok) {
        total += static_cast<int>(bounds.Width + 0.5f);
      }
    }
    return total < 0 ? 0 : total;
  }
  Gdiplus::Font* font =
      cachedFont(pixelSize, bold, mono, false, italic, family);
  if (font == nullptr) return 0;

  const INT count = static_cast<INT>(wide.size());
  const Gdiplus::RectF box(0, 0, static_cast<Gdiplus::REAL>(count + 1) * 4096.0f,
                           4096.0f);
  Gdiplus::RectF bounds;
  if (graphics->MeasureString(wide.c_str(), count, font, box, &format, &bounds) !=
      Gdiplus::Ok) {
    return 0;
  }
  // 与 `runOffsets` 同一个取整规则：四舍五入。两条路径各用一个规则的话，
  // 内容宽与末位插入点会差 1px，滚动量就会多滚一格。
  const int width = static_cast<int>(bounds.Width + 0.5f);
  return width < 0 ? 0 : width;
}

int advanceText(const std::string& utf8, int pixelSize, bool bold,
                bool mono) {
  return advanceTextStyled(utf8, pixelSize, bold, mono, false,
                           std::string());
}

// 插入点的唯一来源：逐字的**推进量**（advance）累加，不是字形盒的右缘，也
// 不是「前缀宽度取整」。
//
// ── 为什么必须是推进量，而不是 MeasureCharacterRanges 的字形框 ──
//
// 字形框的右缘是「墨迹到哪为止」，它比推进量小一点（每个字少 0~1px）。
// 用字形框当插入点有两个后果，而且都只在**字符串变长时**才显现：
//
//   1. 插入点系统性地落后于真实排版位置，越靠后错得越多（实测 40 个 'w'
//      落后 3px）。滚动量从插入点算，于是每加一个字，整串就跟着挪一点。
//   2. `ClearTypeGridFit` 会按**整串**重新分摊亚像素推进量（把整数化舍入
//      摊到每个字形上）。字符串一变长，分摊结果就变，前面每个字都可能
//      移动 1px —— 这正是用户报的「还没满时，输入新的字，前面的字会轻微
//      往后挪」。
//
// 所以这里按「每个字的推进量取整后累加」建表：一个字符的位置只取决于它
// 前面那些**整数字宽**，与它后面还有多少字无关，也不会像前缀取整那样让
// 舍入误差逐个累积（见下面的注释）。
//
// 代价是每个码点一次 MeasureString（与早先的逐前缀回退路径同代价）。缓存在
// `Input::caretOffsets()` 里，只在文本/字号变化时重算一次。
std::vector<int> runOffsets(const std::string& utf8, int pixelSize, bool bold,
                            bool mono) {
  std::vector<int> out;
  if (utf8.empty()) {
    out.push_back(0);
    return out;
  }
  Gdiplus::Graphics* graphics = measureGraphics();
  if (graphics == nullptr) return out;
  const std::wstring wide = toWide(utf8);
  if (wide.empty()) return out;

  Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
  applyRunFormat(format);

  if (mono || hasEmoji(wide)) {
    // 等宽编辑器逐字定位绘制，直接累加单字推进量。按字号和字重缓存，
    // 避免每行重新测量相同字符，且不再对越来越长的前缀调用 GDI+。
    struct WidthCache {
      int size = -1;
      bool bold = false;
      std::array<int, 65536> widths{};
    };
    static thread_local WidthCache cache;
    if (mono && (cache.size != pixelSize || cache.bold != bold)) {
      cache.size = pixelSize;
      cache.bold = bold;
      cache.widths.fill(-1);
    }
    Gdiplus::Font* font = cachedFont(pixelSize, bold, mono, false);
    const std::vector<WideCp> cps = decodeWide(wide);
    std::vector<int> offsets;
    offsets.reserve(cps.size() + 1);
    offsets.push_back(0);
    std::size_t i = 0;
    while (i < cps.size()) {
      if (cpIsEmoji(cps, i)) {
        const std::size_t end = emojiClusterEnd(cps, i);
        const std::wstring part = clusterText(wide, cps, i, end);
        int step = emojiMetrics(part, pixelSize).width;
        if (step < 0) step = 0;
        const int start = offsets.back();
        // 簇内除最后一个码点外没有推进量：光标不会插进 ZWJ/修饰序列内部。
        std::size_t k = i;
        while (k + 1 < end) {
          offsets.push_back(start);
          ++k;
        }
        offsets.push_back(start + step);
        i = end;
        continue;
      }
      const WideCp& item = cps[i];
      int* cached = mono && item.cp < cache.widths.size()
                        ? &cache.widths[item.cp] : nullptr;
      int step = cached ? *cached : -1;
      if (step < 0) {
        step = 0;
        const Gdiplus::RectF box(0, 0, 4096.0f, 4096.0f);
        Gdiplus::RectF bounds;
        if (font && graphics->MeasureString(wide.data() + item.at,
                                            static_cast<INT>(item.len),
                                            font, box, &format, &bounds) ==
                        Gdiplus::Ok) {
          step = std::max(0, static_cast<int>(bounds.Width + 0.5f));
          if (cached) *cached = step;
        }
      }
      offsets.push_back(offsets.back() + step);
      ++i;
    }
    return offsets;
  }

  Gdiplus::Font* font = cachedFont(pixelSize, bold, mono);
  if (font == nullptr) return out;

  const int units = static_cast<int>(wide.size());
  out.reserve(static_cast<size_t>(units) + 1);
  out.push_back(0);
  // 每个字的**推进量**各自取整后累加，而不是「前缀宽度取整」。
  //
  // ── 为什么不是前缀取整（虽然它看起来更直接） ──
  //
  // 前缀宽度是浮点（20px 的 'a' 是 11.0547、'aw' 是 26.8457）。对前缀取整
  // 会让误差**逐个累积**：25 个字母的串里，第 7 个插入点前缀取整给 61 而
  // 系统给 62，第 19 个给 157 而系统给 159——每几个字就差 1px，越往后越偏。
  //
  // GDI 的做法是「每个字的推进量取整，然后整数累加」，实测 `EM_POSFROMCHAR`
  // 与这条规则在 14px/20px、拉丁/CJK、3~26 字上全部逐位吻合（只有末位差 1px，
  // 那是系统单行编辑控件末尾的已知行为）。所以这里跟着它走。
  //
  // 向上取整（+0.999）是更早的做法，它把 11.0547 抬成 12，每个字整体右移
  // 约 1px，逐字绘制时相邻字的墨迹还会粘连——用户报的「光标偏右」就是它。
  float previous = 0.0f;
  for (int i = 1; i <= units; ++i) {
    // 前缀测量：矩形给足宽高，否则 GDI+ 会折行或裁掉后面的字符。
    const Gdiplus::RectF box(0, 0, static_cast<Gdiplus::REAL>(i + 1) * 4096.0f,
                             4096.0f);
    Gdiplus::RectF bounds;
    if (graphics->MeasureString(wide.c_str(), i, font, box, &format, &bounds) !=
        Gdiplus::Ok) {
      return std::vector<int>();
    }
    const float advance = bounds.Width - previous;
    previous = bounds.Width;
    int step = static_cast<int>(advance + 0.5f);
    if (step < 0) step = 0;
    out.push_back(out.back() + step);
  }

  // 合成码点风格（代理对两个码元合一）：只保留每个码点的最后一个插入点，
  // 免得代理对中间那个「半个字符」的位置出现在表里。
  std::vector<int> merged;
  merged.reserve(out.size());
  merged.push_back(out[0]);
  for (int i = 0; i < units; ++i) {
    const unsigned int unit = static_cast<unsigned int>(wide[static_cast<size_t>(i)]);
    if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < units) {
      merged.push_back(out[static_cast<size_t>(i) + 2]);
      ++i;
      continue;
    }
    merged.push_back(out[static_cast<size_t>(i) + 1]);
  }

  // 单调不减：负 bearing 或舍入会让后一个插入点比前一个还小，光标于是往回跳。
  for (std::size_t i = 1; i < merged.size(); ++i) {
    if (merged[i] < merged[i - 1]) merged[i] = merged[i - 1];
  }
  return merged;
}

// ── 图片 ──

// 用 WIC 解码。为什么不 `Gdiplus::Bitmap::FromFile`：那要一个文件路径，而
// 图标在 exe 的内存里（资源区）。WIC 的 `CreateDecoderFromStream` 吃
// IStream，`SHCreateMemStream` 把一段内存包成 IStream，中间不需要临时文件。
std::shared_ptr<Image> loadImage(const void* bytes, std::size_t size, int maxEdge) {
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

  // ── 取**最大**的那一帧，不是第 0 帧 ──
  //
  // `.ico` 是多尺寸容器：一个文件里同时有 16×16、32×32 … 256×256。WIC 的
  // 第 0 帧恰好是**最小的**那个（尺寸升序），于是「窗口图标 / 任务栏图标」
  // 拿到 16×16 再放大到 32 或 48——画面上就是一团糊。
  //
  // 正确方向是相反的：取最大的那张，让系统在需要小尺寸时**缩小**。缩小
  // 是有信息损失的合理方向，放大则是凭空猜像素。
  UINT frameCount = 1;
  decoder->GetFrameCount(&frameCount);
  UINT bestIndex = 0;
  UINT bestArea = 0;
  for (UINT i = 0; i < frameCount; ++i) {
    ComPtr<IWICBitmapFrameDecode> candidate;
    if (FAILED(decoder->GetFrame(i, &candidate))) continue;
    UINT width = 0;
    UINT height = 0;
    if (FAILED(candidate->GetSize(&width, &height))) continue;
    const UINT area = width * height;
    if (area > bestArea) {
      bestArea = area;
      bestIndex = i;
    }
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(bestIndex, &frame))) return nullptr;

  // 缩略图在 WIC 管道内缩小，避免为每个预览保留整张原图的像素。
  ComPtr<IWICBitmapScaler> scaler;
  IWICBitmapSource* source = frame.Get();
  if (maxEdge > 0) {
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h ||
        static_cast<unsigned long long>(w) * h > 100000000) return nullptr;
    const UINT edge = std::max(w, h);
    if (edge > static_cast<UINT>(maxEdge)) {
      const double scale = static_cast<double>(maxEdge) / edge;
      w = std::max(1u, static_cast<UINT>(w * scale + 0.5));
      h = std::max(1u, static_cast<UINT>(h * scale + 0.5));
      if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
          FAILED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant))) {
        return nullptr;
      }
      source = scaler.Get();
    }
  }

  // 转到 32bppPBGRA：图标必须有 alpha，而源图可能是 24bpp。
  //
  // ── 必须是 PBGRA 而不是 PRGBA ──
  //
  // 两个名字只差一个字母，字节序却相反：
  //
  //   WIC 32bppPRGBA  内存里是 R,G,B,A
  //   WIC 32bppPBGRA  内存里是 B,G,R,A
  //
  // 而下面目标位图是 GDI+ 的 `PixelFormat32bppPARGB`，在小端机器上的内存
  // 布局正是 **B,G,R,A**。用 PRGBA 抄进去等于把红蓝对调——画面上的症状是
  // 整张图标偏蓝、肤色发青，而 alpha、尺寸、透明区全部正确，所以脚本侧
  // （`icon.source` / `icon.transparent`）完全看不出问题。
  //
  // 这个错误踩过一次：名字里的 "P" 是 premultiplied，字母顺序才是通道
  // 顺序；两个方言（WIC 与 GDI+）对同一个布局用了两套写法。
  ComPtr<IWICFormatConverter> converter;
  if (FAILED(factory->CreateFormatConverter(&converter))) return nullptr;
  if (FAILED(converter->Initialize(
          source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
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

  // WIC 的 32bppPBGRA 是预乘 alpha、字节序 B,G,R,A，GDI+ 的
  // `PixelFormat32bppPARGB` 在同一台小端机器上正是这个布局——所以下面可以
  // 原样 memset 式拷贝。换成 PRGBA 就会红蓝互换（见上面 converter 的注释）。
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

bool imageHasTransparency(const Image* image) {
  if (image == nullptr || image->bitmap == nullptr) return false;
  const int width = image->width;
  const int height = image->height;
  if (width <= 0 || height <= 0) return false;
  Gdiplus::Rect lockRect(0, 0, width, height);
  Gdiplus::BitmapData data{};
  if (image->bitmap->LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                              PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
    return false;
  }
  bool found = false;
  for (int y = 0; y < height && !found; ++y) {
    const auto* row = static_cast<const std::uint8_t*>(data.Scan0) +
                      static_cast<std::ptrdiff_t>(y) * data.Stride;
    for (int x = 0; x < width; ++x) {
      // BGRA 布局：第 4 个字节是 alpha。
      if (row[static_cast<std::size_t>(x) * 4 + 3] != 255) {
        found = true;
        break;
      }
    }
  }
  image->bitmap->UnlockBits(&data);
  return found;
}

bool imagePixel(const Image* image, int x, int y, std::uint32_t* color) {
  if (image == nullptr || image->bitmap == nullptr || color == nullptr) {
    return false;
  }
  if (x < 0 || y < 0 || x >= image->width || y >= image->height) return false;

  // 一次只读一个像素也要走 LockBits：`GetPixel` 在这条路径上慢一个量级，
  // 而它的 `Color` 分量顺序要再转一次——一次转换就是一次出错机会。
  Gdiplus::Rect lockRect(x, y, 1, 1);
  Gdiplus::BitmapData data{};
  if (image->bitmap->LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                              PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
    return false;
  }
  const auto* row = static_cast<const std::uint8_t*>(data.Scan0);
  // 内存布局是 B,G,R,A（小端上的 32bppARGB），转回脚本用的 0xAARRGGBB。
  const std::uint32_t blue = row[0];
  const std::uint32_t green = row[1];
  const std::uint32_t red = row[2];
  const std::uint32_t alpha = row[3];
  image->bitmap->UnlockBits(&data);
  *color = (alpha << 24) | (red << 16) | (green << 8) | blue;
  return true;
}

bool imagePixels(const Image* image, int x, int y, int width, int height,
                 std::vector<std::uint32_t>* out) {
  if (out == nullptr) return false;
  out->clear();
  if (image == nullptr || image->bitmap == nullptr) return false;
  if (width <= 0 || height <= 0) return false;

  // 调用方给的框可能有一部分在图外（可见区域是浮点反解再取整出来的，边上
  // 常多出半格）。先裁到图内，再按**裁完的尺寸**填 out——调用方若按原宽高
  // 建的下标，裁过之后会越界，所以宽高由 out 自己的 size 反推。
  const int left = (std::max)(0, x);
  const int top = (std::max)(0, y);
  const int right = (std::min)(image->width, x + width);
  const int bottom = (std::min)(image->height, y + height);
  if (right <= left || bottom <= top) return false;

  const int w = right - left;
  const int h = bottom - top;
  Gdiplus::Rect lockRect(left, top, w, h);
  Gdiplus::BitmapData data{};
  if (image->bitmap->LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                              PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
    return false;
  }

  out->resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
  // 逐行拷而不是整块 memcpy：GDI+ 的 stride 可能带对齐填充，负值还表示
  // 自下而上（位图原点在左下）。按行用 stride 走，两种方向都对。
  const auto* base = static_cast<const std::uint8_t*>(data.Scan0);
  for (int row = 0; row < h; ++row) {
    const auto* line = base + static_cast<std::ptrdiff_t>(row) * data.Stride;
    for (int col = 0; col < w; ++col) {
      const std::uint8_t* px = line + col * 4;
      const std::uint32_t blue = px[0];
      const std::uint32_t green = px[1];
      const std::uint32_t red = px[2];
      const std::uint32_t alpha = px[3];
      (*out)[static_cast<std::size_t>(row) * w + col] =
          (alpha << 24) | (red << 16) | (green << 8) | blue;
    }
  }
  image->bitmap->UnlockBits(&data);
  return true;
}

// HICON → Image。
// ── 为什么不能直接 `Gdiplus::Bitmap(icon)` ──
//
// 那个构造走的是 `FromHICON`，它只读 color 位图、**不读 AND mask**。而 shell
// 给的大部分图标是「24bpp color + 1bpp mask」的旧式位图，color 里透明区的
// 像素是纯黑（0x000000）——于是透明区被画成一块黑的，整个图标看着像贴了张
// 黑底。症状是「文件夹图标有一个黑色方块底」，而图标本身完全正确。
//
// 所以手工来：取 color 与 mask 两张位图，自己合成 alpha。
//
//   * color 里已经有非零 alpha（32bpp 图标）：直接用它；
//   * 否则用 mask：白色位（非零）= 透明，其余补成不透明。
std::shared_ptr<Image> imageFromIcon(HICON icon) {
  if (icon == nullptr) return nullptr;

  ICONINFO info{};
  if (!::GetIconInfo(icon, &info)) {
    ::DestroyIcon(icon);
    return nullptr;
  }
  auto releaseBitmaps = [&info] {
    if (info.hbmColor != nullptr) ::DeleteObject(info.hbmColor);
    if (info.hbmMask != nullptr) ::DeleteObject(info.hbmMask);
  };

  BITMAP header{};
  if (info.hbmColor == nullptr ||
      ::GetObject(info.hbmColor, sizeof(header), &header) == 0 ||
      header.bmWidth <= 0 || header.bmHeight <= 0) {
    releaseBitmaps();
    ::DestroyIcon(icon);
    return nullptr;
  }

  const int width = header.bmWidth;
  const int height = header.bmHeight;
  const std::size_t count = static_cast<std::size_t>(width) *
                            static_cast<std::size_t>(height);

  BITMAPINFO bitmapInfo{};
  bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bitmapInfo.bmiHeader.biWidth = width;
  bitmapInfo.bmiHeader.biHeight = -height;  // 负高度 = 自上而下
  bitmapInfo.bmiHeader.biPlanes = 1;
  bitmapInfo.bmiHeader.biBitCount = 32;
  bitmapInfo.bmiHeader.biCompression = BI_RGB;

  std::vector<std::uint32_t> pixels(count, 0);
  HDC screen = ::GetDC(nullptr);
  const int got = ::GetDIBits(screen, info.hbmColor, 0, height, pixels.data(),
                              &bitmapInfo, DIB_RGB_COLORS);

  std::vector<std::uint32_t> mask;
  if (info.hbmMask != nullptr) {
    mask.assign(count, 0);
    ::GetDIBits(screen, info.hbmMask, 0, height, mask.data(), &bitmapInfo,
                DIB_RGB_COLORS);
  }
  ::ReleaseDC(nullptr, screen);
  releaseBitmaps();
  ::DestroyIcon(icon);

  if (got != height) return nullptr;

  // 有非零 alpha 说明图标自带透明信息；否则靠 mask 判断。
  bool hasAlpha = false;
  for (std::uint32_t pixel : pixels) {
    if ((pixel >> 24) != 0) {
      hasAlpha = true;
      break;
    }
  }
  if (!hasAlpha) {
    for (std::size_t i = 0; i < count; ++i) {
      const bool transparent = i < mask.size() && mask[i] != 0;
      pixels[i] = transparent ? 0u : (pixels[i] | 0xFF000000u);
    }
  }

  std::shared_ptr<Image> image(new (std::nothrow) Image(),
                              [](Image* victim) {
                                if (victim == nullptr) return;
                                delete victim->bitmap;
                                delete victim;
                              });
  if (!image) return nullptr;

  // 用 `PixelFormat32bppARGB`（非预乘）：上面的像素是直通 alpha，
  // 用 PARGB 会让 GDI+ 按「已预乘」去解释，半透明区偏亮。
  image->bitmap = new Gdiplus::Bitmap(width, height, PixelFormat32bppARGB);
  if (image->bitmap == nullptr ||
      image->bitmap->GetLastStatus() != Gdiplus::Ok) {
    delete image->bitmap;
    image->bitmap = nullptr;
    return nullptr;
  }

  Gdiplus::Rect lockRect(0, 0, width, height);
  Gdiplus::BitmapData data{};
  if (image->bitmap->LockBits(&lockRect, Gdiplus::ImageLockModeWrite,
                              PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
    return nullptr;
  }
  for (int y = 0; y < height; ++y) {
    auto* destination = static_cast<std::uint8_t*>(data.Scan0) +
                        static_cast<std::ptrdiff_t>(y) * data.Stride;
    std::memcpy(destination,
                pixels.data() + static_cast<std::size_t>(y) * width,
                static_cast<std::size_t>(width) * sizeof(std::uint32_t));
  }
  image->bitmap->UnlockBits(&data);

  image->width = width;
  image->height = height;
  return image;
}

// ── 系统外壳图标 ──
//
// 为什么必须问 shell 而不是画字形：资源管理器那个黄色文件夹是**多色的**，
// 而图标字体里只有单色字形。用户一眼认出「这是文件夹」靠的正是那个形状
// 与颜色，换成灰色线条反而更难分辨。
//
// `kind` 只有三种形态：
//   "folder"        目录（黄色文件夹）
//   "file"          泛化的文件
//   "file:.py"      按扩展名关联的图标（`.py` 与 `.svg` 长得不一样）
//
// 用 `SHGFI_USEFILEATTRIBUTES` 是因为这里**没有真实文件**：示例里的树是
// 虚拟结构（`源码/main.py` 并不在磁盘上）。不加这个标志时 shell 找不到路径、
// 返回一个默认的空白图标。
//
// ── 为什么不能用 `SHGFI_LARGEICON` ──
//
// 那条路只给 **32×32**。首页那个 96×96 的图标把它放大三倍，画面上就是
// 一团糊——而 `SHGFI_LARGEICON` 这个名字很容易让人以为它是「大图」。
// 真正的 256×256 在 **jumbo** 图像列表里（Vista 起）：`SHGetImageList`
// 拿到列表再按 jumbo 尺寸取，取不到才退回 32px 大图标。
//
// 方向必须是「取大的、缩小到需要的大小」：缩小有信息损失但每个像素都有
// 依据，放大是凭空猜。这条对列表里 18px 的行图标同样成立（系统会替我们
// 缩小，而不是我们自己拉大）。
std::shared_ptr<Image> loadShellIcon(const std::string& kind, int size) {
  if (!ensureRuntime()) return nullptr;
  const int side = size > 0 ? size : 16;

  // 解析出要问的那条路径。三种 kind 各自拼一个「代表项」，因为 shell 只
  // 按路径/属性查表，它不认识我们这边的 `folder` / `file:.py` 这种说法。
  std::wstring path;
  DWORD attributes = FILE_ATTRIBUTE_NORMAL;
  if (kind == "folder") {
    path = L"dir";
    attributes = FILE_ATTRIBUTE_DIRECTORY;
  } else if (kind == "file") {
    path = L"x";
  } else if (kind.size() > 5 && kind.compare(0, 5, "file:") == 0) {
    // 扩展名前面要有一个占位文件名：shell 只看后缀。
    path = L"x" + toWide(kind.substr(5));
  } else {
    // 不认识的 kind 明确失败，不退回「普通文件」：退回时画面上是一个空白
    // 文档图标，看起来与「文件」完全一样，而真正的错误（kind 拼错）被吞掉。
    return nullptr;
  }

  const UINT basicFlags = SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX;

  // ── 先试 jumbo（256×256）──
  //
  // `SHIL_JUMBO` 是 Vista 起的「超大图标」列表。要它的前提是先拿到系统
  // 图像列表句柄（`SHIL_EXTRALARGE` 是 48×48，`SHIL_JUMBO` 是 256×256）。
  // 请求的尺寸不超过 48 时用 extralarge 就够，能少一次大图解码。
  if (side > 32) {
    SHFILEINFOW probe{};
    if (::SHGetFileInfoW(path.c_str(), attributes, &probe, sizeof(probe),
                         basicFlags) != 0 &&
        probe.iIcon >= 0) {
      const int listKind = side > 48 ? SHIL_JUMBO : SHIL_EXTRALARGE;
      IImageList* list = nullptr;
      if (SUCCEEDED(::SHGetImageList(listKind, IID_IImageList,
                                     reinterpret_cast<void**>(&list))) &&
          list != nullptr) {
        HICON icon = nullptr;
        const HRESULT got = list->GetIcon(probe.iIcon, ILD_TRANSPARENT, &icon);
        list->Release();
        if (SUCCEEDED(got) && icon != nullptr) {
          // `imageFromIcon` 会接管并销毁这个 HICON。
          if (std::shared_ptr<Image> image = imageFromIcon(icon)) {
            return image;
          }
        }
      }
    }
  }

  // ── 退回 32×32 / 16×16 ──
  //
  // 精简系统（没有 `SHGetImageList` 的 jumbo 列表）或请求本来就不大时走
  // 这里。这也是 Vista 之前唯一的一条路。
  const UINT flags =
      SHGFI_ICON | SHGFI_USEFILEATTRIBUTES |
      (side > 16 ? SHGFI_LARGEICON : SHGFI_SMALLICON);
  SHFILEINFOW info{};
  if (::SHGetFileInfoW(path.c_str(), attributes, &info, sizeof(info), flags) == 0) {
    return nullptr;
  }
  if (info.hIcon == nullptr) return nullptr;
  return imageFromIcon(info.hIcon);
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
int advanceText(const std::string&, int, bool, bool) { return 0; }
int advanceTextStyled(const std::string&, int, bool, bool, bool,
                      const std::string&) {
  return 0;
}
std::vector<int> runOffsets(const std::string&, int, bool, bool) {
  return std::vector<int>();
}
std::shared_ptr<Image> loadImage(const void*, std::size_t, int) { return nullptr; }
std::shared_ptr<Image> loadShellIcon(const std::string&, int) { return nullptr; }
Size imageSize(const Image*) { return Size{}; }
bool imageHasTransparency(const Image*) { return false; }
bool imagePixel(const Image*, int, int, std::uint32_t*) { return false; }
void* platformIcon(const Image&) { return nullptr; }
void* rasterizeIcon(const Icon&) { return nullptr; }
void destroyPlatformIcon(void*) {}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#endif
