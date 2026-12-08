// WIC 解码：bytes → RGBA 像素矩阵。
//
// ── 为什么用 WIC 而不是 GDI+ ──
//
// `ui` 的 `loadImage` 也已经走 WIC 了，两条路必须选中**同一帧**：`.ico` 是
// 多尺寸容器，第 0 帧是最小的那个。按第 0 帧算出来的尺寸会导致「适应窗口」
// 把图缩小到 16px 那档再放大回来——画面上是一团糊，而脚本侧的宽高看着正常。
// 所以这里按「面积最大的那一帧」取，与 `native_gdiplus.cpp::loadImage`
// 是同一条判据。
//
// ── 输出为什么是非预乘 ARGB ──
//
// WIC 的 32bppPBGRA 是预乘、字节序 B,G,R,A。而脚本里的颜色整数是
// `0xAARRGGBB`（与 `Painter`、`Color` 同一个约定）。转换放在这里做一次：
// 让脚本看见的永远是「A,R,G,B」那套，它读一个像素、改一个通道、再存回去
// 才不会因为预乘而失真。
#include "aipy/image/image.h"

#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)

#include <objidl.h>
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>

// `SHCreateMemStream` 声明在 shlwapi.h（不是 shellapi.h）。
#include <shlwapi.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace aipy {
namespace image {
namespace {

using Microsoft::WRL::ComPtr;

// COM 在本进程里只初始化一次。`RPC_E_CHANGED_MODE` 要容忍：脚本可能已经
// 在 STA 里跑（`ui` 的 `ensureRuntime` 也初始化过一次 COM），重复初始化是
// 无害的，但返回值不是 S_OK，照 S_OK 判会失败。
bool ensureCom() {
  static bool ready = [] {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
  }();
  return ready;
}

}  // namespace

bool decode(const std::uint8_t* bytes, std::size_t size, Image* out,
            std::string* error) {
  if (out == nullptr) return false;
  *out = Image{};
  if (bytes == nullptr || size == 0) {
    if (error != nullptr) *error = "空字节串";
    return false;
  }
  if (!ensureCom()) {
    if (error != nullptr) *error = "COM 初始化失败";
    return false;
  }

  ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
    if (error != nullptr) *error = "WIC 工厂创建失败";
    return false;
  }

  ComPtr<IStream> stream(SHCreateMemStream(
      reinterpret_cast<const BYTE*>(bytes), static_cast<UINT>(size)));
  if (!stream) {
    if (error != nullptr) *error = "无法把字节包装成内存流";
    return false;
  }

  ComPtr<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(
          stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder))) {
    if (error != nullptr) *error = "不是能识别的图片格式（WIC 解码器拒绝）";
    return false;
  }

  // 取面积最大的那一帧（见文件头）。
  UINT frameCount = 1;
  decoder->GetFrameCount(&frameCount);
  UINT bestIndex = 0;
  UINT bestArea = 0;
  for (UINT i = 0; i < frameCount; ++i) {
    ComPtr<IWICBitmapFrameDecode> candidate;
    if (FAILED(decoder->GetFrame(i, &candidate))) continue;
    UINT w = 0;
    UINT h = 0;
    if (FAILED(candidate->GetSize(&w, &h))) continue;
    const UINT area = w * h;
    if (area > bestArea) {
      bestArea = area;
      bestIndex = i;
    }
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(bestIndex, &frame))) {
    if (error != nullptr) *error = "取不到图片帧";
    return false;
  }

  // 转成 32bppPBGRA（预乘、内存里 B,G,R,A）。先拿到预乘是 WIC 的最短路径，
  // 下面再逐像素还原成非预乘 —— 只多一遍循环，换来脚本侧一套简单的颜色编码。
  ComPtr<IWICFormatConverter> converter;
  if (FAILED(factory->CreateFormatConverter(&converter))) {
    if (error != nullptr) *error = "格式转换器创建失败";
    return false;
  }
  if (FAILED(converter->Initialize(
          frame.Get(), GUID_WICPixelFormat32bppPBGRA,
          WICBitmapDitherTypeNone, nullptr, 0.0,
          WICBitmapPaletteTypeCustom))) {
    if (error != nullptr) *error = "像素格式转换失败";
    return false;
  }

  UINT width = 0;
  UINT height = 0;
  if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
    if (error != nullptr) *error = "图片尺寸为 0";
    return false;
  }

  const UINT stride = width * 4;
  std::vector<std::uint8_t> raw(static_cast<std::size_t>(stride) * height);
  if (FAILED(converter->CopyPixels(nullptr, stride,
                                   static_cast<UINT>(raw.size()),
                                   raw.data()))) {
    if (error != nullptr) *error = "读取像素失败";
    return false;
  }

  out->width = static_cast<int>(width);
  out->height = static_cast<int>(height);
  out->pixels.resize(static_cast<std::size_t>(width) * height);
  // 内存布局是 B,G,R,A（预乘）。还原成非预乘再说：a == 0 时颜色无意义，
  // 取 0；否则按 255/a 放大回 0..255。
  for (std::size_t i = 0; i < out->pixels.size(); ++i) {
    const std::uint8_t b = raw[i * 4 + 0];
    const std::uint8_t g = raw[i * 4 + 1];
    const std::uint8_t r = raw[i * 4 + 2];
    const std::uint8_t a = raw[i * 4 + 3];
    std::uint32_t rr = r;
    std::uint32_t gg = g;
    std::uint32_t bb = b;
    if (a != 0 && a != 255) {
      // 预乘逆运算：c = c_premultiplied * 255 / a，夹到 255。
      rr = (static_cast<std::uint32_t>(r) * 255u + a / 2u) / a;
      gg = (static_cast<std::uint32_t>(g) * 255u + a / 2u) / a;
      bb = (static_cast<std::uint32_t>(b) * 255u + a / 2u) / a;
      if (rr > 255) rr = 255;
      if (gg > 255) gg = 255;
      if (bb > 255) bb = 255;
    }
    out->pixels[i] = (static_cast<std::uint32_t>(a) << 24) |
                     (rr << 16) | (gg << 8) | bb;
  }
  return true;
}

}  // namespace image
}  // namespace aipy

#else

namespace aipy {
namespace image {

bool decode(const std::uint8_t*, std::size_t, Image* out, std::string* error) {
  if (out != nullptr) *out = Image{};
  if (error != nullptr) *error = "这个平台还没有图片解码器";
  return false;
}

}  // namespace image
}  // namespace aipy

#endif
