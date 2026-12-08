// `image` pylib：图片的**像素与编码**，不含任何界面概念。
//
// ── 它为什么存在 ──
//
// `ui` 里的图片只能「画出来给人看」：它解码到平台位图就停在那一步，脚本拿
// 不到一个像素，也存不回文件。而看图工具要的是另外两件事：
//
//   1. 打开时要知道「这是多大的一张图」（决定适应窗口的缩放）
//   2. 旋转之后要能存回磁盘（按当前角度重排像素，而不是把绘制变换一并存下）
//
// 两者都是「像素 / 编码」问题，与「窗口」无关。放进 `ui` 会让只想画个图标
// 的程序也带上解码器与编码器；独立成库之后，一个 `import image` 就把它们
// 带进来，不 import 的产物一个字节都不多。
//
// ── 与 ui 的分工 ──
//
//   image:  bytes → 元信息 / 像素矩阵 / 旋转 / 重新编码成 bytes
//   ui:     像素 → 屏幕（`ui.picture(bytes)` + `Painter.draw_image`）
//
// 边界只有一句：**`image` 不 include 任何 `ui/*` 头，`ui` 不 include 任何
// `image/*` 头。** 两者靠「bytes」这一种公共表示对接，所以谁也不会因为对方
// 改了界面模型而重编译。
//
// ── 失败一律返回 None ──
//
// 与 fs / os / archive 同一条约定：用户可能选到一个改了后缀的文本文件，
// 那时要的是「提示这个文件打不开」，不是把消息循环带走。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace image {

// 一张解码后的 RGBA 图。像素是**非预乘**的 ARGB（与脚本里的颜色整数同一
// 套编码：`0xAARRGGBB`），因为脚本可能读出来改写再存回去——预乘之后再
// 还原会丢精度。
struct Image {
  int width = 0;
  int height = 0;
  std::vector<std::uint32_t> pixels;

  bool empty() const { return width <= 0 || height <= 0; }
};

// 解码一段图片字节。失败返回 false 并写 `error`。
//
// 用 WIC 而不是 GDI+：WIC 能拿到「最大那一帧」（`.ico` 是多尺寸容器），
// 也正是 `ui` 的 `loadImage` 选中同一帧的那条路——两处解码出来的尺寸必须
// 一致，否则「适应窗口」按一个尺寸算、画按另一个尺寸画。
bool decode(const std::uint8_t* bytes, std::size_t size, Image* out,
            std::string* error);

// 把一张图编码成字节。`format` 取 "png" / "jpeg" / "jpg" / "bmp"，
// 不认识的格式返回 false。
//
// JPEG 没有 alpha：编码时把 alpha 丢弃，按白底合成？——不。看图工具另存
// JPEG 时用户要的是原色，压到白底会让透明区变成白块，看上去像「存坏了」。
// 所以这里按 **RGB 直接写**，透明区变成黑色；调用方（另存对话框）明确只在
// 用户选了 jpeg 时才走这条路。见 save.cpp 文件头。
bool encode(const Image& image, const std::string& format,
            std::vector<std::uint8_t>* out, std::string* error);

// 按顺时针 90° 的整数倍重排像素。`turns` 取 0..3（模 4 归一化）。
//
// ── 为什么不复用绘制层的旋转 ──
//
// 绘制层转的是**坐标系**，像素原封不动。那样来回转几次不掉画质，正是看图的
// 行为。而「另存」要的是一个真的转过的新矩阵：存下来的文件若还带着原方向，
// 打开它的别的软件看不出我们转过。两件事必须分开做。
Image rotate(const Image& source, int turns);

}  // namespace image
}  // namespace aipy