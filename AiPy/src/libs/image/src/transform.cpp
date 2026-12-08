// 像素级的 90° 旋转。
//
// ── 与绘制层的旋转是两件事 ──
//
// 绘制层把坐标系转过去画，像素矩阵一个字节都不动——那是「看图时转过来看」，
// 来回转几次不掉画质。而这里是真的换序，用于「另存为」：存下来的文件必须
// 自带那个方向，否则别的软件打开它还是躺着的。
//
// 90° 在「y 轴向下」的屏幕坐标里就是整数换序，不需要三角函数。用了反而
// 有浮点误差，边缘会差一个像素。
#include "aipy/image/image.h"

namespace aipy {
namespace image {

Image rotate(const Image& source, int turns) {
  const int t = ((turns % 4) + 4) % 4;
  if (source.empty() || t == 0) return source;

  Image out;
  // 奇数次旋转宽高互换。
  const bool swap = (t % 2) != 0;
  out.width = swap ? source.height : source.width;
  out.height = swap ? source.width : source.height;
  out.pixels.resize(static_cast<std::size_t>(out.width) * out.height);

  const int sw = source.width;
  const int sh = source.height;
  for (int y = 0; y < out.height; ++y) {
    for (int x = 0; x < out.width; ++x) {
      int sx = 0;
      int sy = 0;
      switch (t) {
        case 1:  // 顺时针 90°：目标 (x,y) 来自源 (y, h-1-x)
          sx = y;
          sy = sh - 1 - x;
          break;
        case 2:  // 180°
          sx = sw - 1 - x;
          sy = sh - 1 - y;
          break;
        default:  // 3：逆时针 90°（= 顺时针 270°）
          sx = sw - 1 - y;
          sy = x;
          break;
      }
      out.pixels[static_cast<std::size_t>(y) * out.width + x] =
          source.pixels[static_cast<std::size_t>(sy) * sw + sx];
    }
  }
  return out;
}

}  // namespace image
}  // namespace aipy
