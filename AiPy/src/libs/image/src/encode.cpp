// WIC 编码：RGBA 像素矩阵 → bytes（PNG / JPEG / BMP）。
//
// ── JPEG 的透明区为什么要显式处理 ──
//
// JPEG 没有 alpha 通道。WIC 遇到带 alpha 的输入、目标是 24bppBGR 时会**丢弃**
// alpha——透明区的 RGB 常常是 0，于是另存出来的 JPEG 上那些地方是黑的。
// 用户看到的是「我另存了一遍，图变黑了」，而这条只在「原图有透明区」时出现。
//
// 所以转成 24bpp 之前，先按**白底**合成一次：透明 = 白。白底是绝大多数
// 图片查看器与网页的默认背景，也是「看不出被改过」的那个选择。
// PNG / BMP 保留 alpha，不做这一步。
#include "aipy/image/image.h"

#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)

#include <objidl.h>
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace aipy {
namespace image {
namespace {

using Microsoft::WRL::ComPtr;

bool ensureCom() {
  static bool ready = [] {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
  }();
  return ready;
}

// 小写化，便于 "JPEG" / "Jpg" 都认。
std::string lowered(const std::string& text) {
  std::string out = text;
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

}  // namespace

bool encode(const Image& source, const std::string& format,
            std::vector<std::uint8_t>* out, std::string* error) {
  if (out == nullptr) return false;
  out->clear();
  if (source.empty()) {
    if (error != nullptr) *error = "没有像素可存";
    return false;
  }
  if (!ensureCom()) {
    if (error != nullptr) *error = "COM 初始化失败";
    return false;
  }

  const std::string name = lowered(format);
  const bool jpeg = (name == "jpeg" || name == "jpg");
  const bool png = (name == "png");
  const bool bmp = (name == "bmp");
  if (!jpeg && !png && !bmp) {
    if (error != nullptr) *error = "不支持的图片格式 '" + format + "'（png/jpeg/bmp）";
    return false;
  }

  ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
    if (error != nullptr) *error = "WIC 工厂创建失败";
    return false;
  }

  // 源位图：32bppBGR 会丢 alpha，所以先做成 **PBGRA**（预乘）交给编码器，
  // PNG 就能原样保住透明区。JPEG 那条在下面单独合成白底。
  const UINT width = static_cast<UINT>(source.width);
  const UINT height = static_cast<UINT>(source.height);

  std::vector<std::uint8_t> raw(static_cast<std::size_t>(width) * height * 4);
  const bool keepAlpha = !jpeg;
  for (std::size_t i = 0; i < source.pixels.size(); ++i) {
    const std::uint32_t argb = source.pixels[i];
    const std::uint8_t a = static_cast<std::uint8_t>((argb >> 24) & 0xFF);
    std::uint8_t r = static_cast<std::uint8_t>((argb >> 16) & 0xFF);
    std::uint8_t g = static_cast<std::uint8_t>((argb >> 8) & 0xFF);
    std::uint8_t b = static_cast<std::uint8_t>(argb & 0xFF);
    if (!keepAlpha) {
      // 白底合成：c' = c * a/255 + 255 * (1 - a/255)。
      const std::uint32_t alpha = a;
      r = static_cast<std::uint8_t>((static_cast<std::uint32_t>(r) * alpha +
                                     255u * (255u - alpha) + 127u) / 255u);
      g = static_cast<std::uint8_t>((static_cast<std::uint32_t>(g) * alpha +
                                     255u * (255u - alpha) + 127u) / 255u);
      b = static_cast<std::uint8_t>((static_cast<std::uint32_t>(b) * alpha +
                                     255u * (255u - alpha) + 127u) / 255u);
    }
    // PBGRA 在内存里是 B,G,R,A，且**预乘**。预乘到这里做，编码器就拿到它
    // 期待的那一种布局——直接写非预乘会让 PNG 的半透明区偏亮。
    const std::uint32_t alpha = keepAlpha ? a : 255u;
    const std::uint8_t pb = static_cast<std::uint8_t>(
        (static_cast<std::uint32_t>(b) * alpha + 127u) / 255u);
    const std::uint8_t pg = static_cast<std::uint8_t>(
        (static_cast<std::uint32_t>(g) * alpha + 127u) / 255u);
    const std::uint8_t pr = static_cast<std::uint8_t>(
        (static_cast<std::uint32_t>(r) * alpha + 127u) / 255u);
    raw[i * 4 + 0] = pb;
    raw[i * 4 + 1] = pg;
    raw[i * 4 + 2] = pr;
    raw[i * 4 + 3] = static_cast<std::uint8_t>(alpha);
  }

  const WICPixelFormatGUID pixelFormat =
      keepAlpha ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat32bppBGR;
  // JPEG 必须转成 24bppBGR：把它交给 32bpp 编码器时，WIC 自己会不会丢 alpha
  // 取决于实现，交给它猜不可靠。所以 JPEG 单独走一条转格式的路。
  ComPtr<IWICBitmap> bitmap;
  {
    const UINT stride = width * 4;
    ComPtr<IWICBitmap> provisional;
    if (FAILED(factory->CreateBitmapFromMemory(
            width, height, GUID_WICPixelFormat32bppPBGRA, stride,
            static_cast<UINT>(raw.size()), raw.data(), &provisional))) {
      if (error != nullptr) *error = "建位图失败";
      return false;
    }
    if (keepAlpha) {
      bitmap = provisional;
    } else {
      ComPtr<IWICFormatConverter> conv;
      if (FAILED(factory->CreateFormatConverter(&conv)) ||
          FAILED(conv->Initialize(provisional.Get(), pixelFormat,
                                  WICBitmapDitherTypeNone, nullptr, 0.0,
                                  WICBitmapPaletteTypeCustom))) {
        if (error != nullptr) *error = "转换为 24bpp 失败";
        return false;
      }
      ComPtr<IWICBitmap> asBgr;
      if (FAILED(conv->QueryInterface(IID_PPV_ARGS(&asBgr)))) {
        // 转换器不是位图：直接用它做帧源也成立，只是这里要 IWICBitmap。
        // 退回「原样用 PBGRA，让编码器自己处理 alpha」——比失败好。
        bitmap = provisional;
      } else {
        bitmap = asBgr;
      }
    }
  }

  // 编码容器：PNG / JPEG / BMP 各一个 CLSID。
  const GUID* container = png ? &GUID_ContainerFormatPng
                              : (jpeg ? &GUID_ContainerFormatJpeg
                                      : &GUID_ContainerFormatBmp);

  ComPtr<IStream> stream;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) {
    if (error != nullptr) *error = "建内存流失败";
    return false;
  }

  ComPtr<IWICBitmapEncoder> encoder;
  if (FAILED(factory->CreateEncoder(*container, nullptr, &encoder)) ||
      FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
    if (error != nullptr) *error = "编码器初始化失败";
    return false;
  }

  ComPtr<IWICBitmapFrameEncode> frame;
  ComPtr<IPropertyBag2> properties;
  if (FAILED(encoder->CreateNewFrame(&frame, &properties)) ||
      FAILED(frame->Initialize(properties.Get()))) {
    if (error != nullptr) *error = "编码帧初始化失败";
    return false;
  }
  frame->SetSize(width, height);

  WICPixelFormatGUID wanted =
      keepAlpha ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat24bppBGR;
  if (FAILED(frame->SetPixelFormat(&wanted))) {
    if (error != nullptr) *error = "编码器不接受这个像素格式";
    return false;
  }

  // SetPixelFormat 之后 `wanted` 会被改成编码器真正要的格式。按它转一次：
  // BMP 与 JPEG 通常都落到 24bppBGR，PNG 保持 32bppPBGRA。
  ComPtr<IWICFormatConverter> finalConv;
  if (FAILED(factory->CreateFormatConverter(&finalConv)) ||
      FAILED(finalConv->Initialize(bitmap.Get(), wanted,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom))) {
    if (error != nullptr) *error = "最终像素格式转换失败";
    return false;
  }

  const UINT finalStride = (IsEqualGUID(wanted, GUID_WICPixelFormat24bppBGR) ||
                            IsEqualGUID(wanted, GUID_WICPixelFormat24bppRGB))
                               ? width * 3
                               : width * 4;
  std::vector<std::uint8_t> finalBytes(
      static_cast<std::size_t>(finalStride) * height);
  if (FAILED(finalConv->CopyPixels(nullptr, finalStride,
                                   static_cast<UINT>(finalBytes.size()),
                                   finalBytes.data()))) {
    if (error != nullptr) *error = "取最终像素失败";
    return false;
  }
  if (FAILED(frame->WritePixels(height, finalStride,
                                static_cast<UINT>(finalBytes.size()),
                                finalBytes.data()))) {
    if (error != nullptr) *error = "写入编码帧失败";
    return false;
  }

  if (FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
    if (error != nullptr) *error = "提交编码帧失败";
    return false;
  }

  // 把内存流里的字节取出来。`CreateStreamOnHGlobal` 用 `TRUE` 表示「流自己
  // 拥有这块内存」，所以这里只读不释放。
  HGLOBAL handle = nullptr;
  if (FAILED(GetHGlobalFromStream(stream.Get(), &handle)) || handle == nullptr) {
    if (error != nullptr) *error = "取编码结果失败";
    return false;
  }
  const std::size_t total = GlobalSize(handle);
  const void* data = GlobalLock(handle);
  if (data == nullptr) {
    if (error != nullptr) *error = "锁定编码结果失败";
    return false;
  }
  // 尾部的零填充不属于文件内容：BMP / PNG 的长度由文件头自己说。GlobalSize
  // 按分配粒度取整，直接抄会把一串 0 追在文件后面——多数解码器能容忍，但
  // 比对的「逐字节相同」判据会红。
  //
  // 怎么知道真实长度：Commit 之后用 `Seek` 问流的当前位置。
  LARGE_INTEGER zero{{0, 0}};
  ULARGE_INTEGER position{{0, 0}};
  if (SUCCEEDED(stream->Seek(zero, STREAM_SEEK_END, &position))) {
    const std::size_t real = static_cast<std::size_t>(position.QuadPart);
    if (real > 0 && real <= total) {
      out->assign(static_cast<const std::uint8_t*>(data),
                  static_cast<const std::uint8_t*>(data) + real);
    } else {
      out->assign(static_cast<const std::uint8_t*>(data),
                  static_cast<const std::uint8_t*>(data) + total);
    }
  } else {
    out->assign(static_cast<const std::uint8_t*>(data),
                static_cast<const std::uint8_t*>(data) + total);
  }
  GlobalUnlock(handle);
  return !out->empty();
}

}  // namespace image
}  // namespace aipy

#else

namespace aipy {
namespace image {

bool encode(const Image&, const std::string&, std::vector<std::uint8_t>* out,
            std::string* error) {
  if (out != nullptr) out->clear();
  if (error != nullptr) *error = "这个平台还没有图片编码器";
  return false;
}

}  // namespace image
}  // namespace aipy

#endif
