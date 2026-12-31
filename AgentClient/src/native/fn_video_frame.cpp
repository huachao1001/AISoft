// 视频封面帧：通过 Windows Shell 缩略图处理器取一帧并编码成 24 位 BMP 字节，
// 供脚本用 ui.picture 解码后在编辑区展示。
#include "aipy/pylib.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uuid.lib")

namespace {

std::wstring toWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int count = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                        static_cast<int>(utf8.size()), nullptr, 0);
  if (count <= 0) return std::wstring();
  std::wstring out(static_cast<std::size_t>(count), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                      out.data(), count);
  return out;
}

void append16(std::string* out, std::uint16_t value) {
  out->push_back(static_cast<char>(value & 0xFF));
  out->push_back(static_cast<char>((value >> 8) & 0xFF));
}

void append32(std::string* out, std::uint32_t value) {
  out->push_back(static_cast<char>(value & 0xFF));
  out->push_back(static_cast<char>((value >> 8) & 0xFF));
  out->push_back(static_cast<char>((value >> 16) & 0xFF));
  out->push_back(static_cast<char>((value >> 24) & 0xFF));
}

aipy::Value videoFrameImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value();
  const std::wstring path = toWide(args[0].toString());
  if (path.empty()) return aipy::Value();

  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool uninit = SUCCEEDED(init);
  IShellItemImageFactory* factory = nullptr;
  HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr,
                                           IID_PPV_ARGS(&factory));
  if (FAILED(hr) || factory == nullptr) {
    if (uninit) CoUninitialize();
    return aipy::Value();
  }

  HBITMAP bitmap = nullptr;
  SIZE requested{640, 640};
  hr = factory->GetImage(requested,
                         SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK,
                         &bitmap);
  factory->Release();
  if (FAILED(hr) || bitmap == nullptr) {
    if (uninit) CoUninitialize();
    return aipy::Value();
  }

  BITMAP bm{};
  if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 ||
      bm.bmHeight == 0) {
    DeleteObject(bitmap);
    if (uninit) CoUninitialize();
    return aipy::Value();
  }
  const int width = bm.bmWidth;
  const int height = std::abs(bm.bmHeight);

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // 顶行优先，便于下面翻转成 BMP 行序。
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> pixels(static_cast<std::size_t>(width) *
                                    static_cast<std::size_t>(height) * 4u);
  HDC dc = GetDC(nullptr);
  const int lines = GetDIBits(dc, bitmap, 0, static_cast<UINT>(height),
                              pixels.data(), &info, DIB_RGB_COLORS);
  ReleaseDC(nullptr, dc);
  DeleteObject(bitmap);
  if (lines != height) {
    if (uninit) CoUninitialize();
    return aipy::Value();
  }

  const int stride = ((width * 3 + 3) / 4) * 4;
  const std::uint32_t imageBytes =
      static_cast<std::uint32_t>(stride) * static_cast<std::uint32_t>(height);
  std::string out;
  out.reserve(14 + 40 + imageBytes);
  // BITMAPFILEHEADER
  append16(&out, 0x4D42);
  append32(&out, 14 + 40 + imageBytes);
  append16(&out, 0);
  append16(&out, 0);
  append32(&out, 14 + 40);
  // BITMAPINFOHEADER（正高度 = 自底向上）
  append32(&out, 40);
  append32(&out, static_cast<std::uint32_t>(width));
  append32(&out, static_cast<std::uint32_t>(height));
  append16(&out, 1);
  append16(&out, 24);
  append32(&out, 0);
  append32(&out, imageBytes);
  append32(&out, 2835);
  append32(&out, 2835);
  append32(&out, 0);
  append32(&out, 0);
  std::vector<unsigned char> row(static_cast<std::size_t>(stride), 0);
  for (int y = height - 1; y >= 0; --y) {
    std::fill(row.begin(), row.end(), 0);
    const unsigned char* src =
        pixels.data() + static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(width) * 4u;
    for (int x = 0; x < width; ++x) {
      row[static_cast<std::size_t>(x) * 3u + 0u] = src[x * 4 + 0];
      row[static_cast<std::size_t>(x) * 3u + 1u] = src[x * 4 + 1];
      row[static_cast<std::size_t>(x) * 3u + 2u] = src[x * 4 + 2];
    }
    out.append(reinterpret_cast<const char*>(row.data()), row.size());
  }
  if (uninit) CoUninitialize();
  return aipy::Value::bytes(std::move(out));
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, video_frame, videoFrameImpl);
