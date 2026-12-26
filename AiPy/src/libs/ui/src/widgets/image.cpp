// `ImageView`：按 `fit` 摆放一张图（cover / contain / fill）。
//
// 没有图时占 0 高：占位会留下一块谁都不认识的空白，而脚本里
// `img.icon = ...` 常常是异步补上的。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── ImageView ──

ImageView::ImageView() { minWidth = 0; }

Size ImageView::measureSelf(const Size& available) {
  // ── 显式宽高优先 ──
  //
  // 早先这里无条件返回图片原始尺寸，脚本设的 `width` / `height` 被完全
  // 忽略：一张 400×300 的缩略图会按原样量成 400×300，把卡片撑开、内容
  // 溢出到相邻卡片上。而 `fit="contain"` 的语义正是「装进我给的那个框」，
  // 框由脚本给，不该反过来由图片决定。
  //
  // 只在**没设**的时候才回退到原始尺寸（`kWrapSize`）。
  if (width > 0 || height > 0) {
    return View::measureSelf(available);
  }
  if (icon != nullptr) {
    const Size intrinsic = icon->intrinsicSize();
    if (intrinsic.width > 0 && intrinsic.height > 0) {
      return Size{intrinsic.width, intrinsic.height};
    }
  }
  // 没有图片时**不占位**：一个空图片控件若按可用空间撑开，会在竖排里吃掉
  // 整整一屏高度（图片还没加载时的表现就是「下面所有东西都被挤没了」）。
  // 要占位的场景显式写 width/height 或 placeholder，那是刻意的。
  (void)available;
  return Size{0, 0};
}

void ImageView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  if (placeholder != kNoColor) canvas.fillRect(all, placeholder);
  if (icon == nullptr) return;

  // 矢量的描边色取自 `foreground`（`fill="none"` 的图标就是这么上色的）。
  //
  // 早先这里传的是 `kNoColor`，而 `Icon::drawInto` 的第一句是
  // `if ((tint >> 24) == 0) return;`——于是**矢量图标一个像素都不画**，画面上
  // 只剩那块 `placeholder` 底色。症状是「图片控件是一块空白矩形」，而
  // `logo.icon` 读回来不是 None、`fit` 也对，从脚本侧完全看不出是绘制被
  // 提前返回挡掉了。
  //
  // 位图路径同样被这条挡（`drawInto` 先检查 tint 再分支），所以改在这里而不
  // 是改 `drawInto`：那个提前返回对「完全不画」是有意义的语义，不该为了
  // 一个调用方放宽。
  const Color ink = effectiveForeground();

  const Size intrinsic = icon->intrinsicSize();
  if (fit == 2 || intrinsic.width <= 0 || intrinsic.height <= 0) {
    icon->drawInto(canvas, all, ink);
    return;
  }

  // contain：整张塞进去；cover：按长边比例铺满（超出由 View 的裁剪兜住）。
  const double sx = static_cast<double>(all.width()) / intrinsic.width;
  const double sy = static_cast<double>(all.height()) / intrinsic.height;
  const double factor = fit == 1 ? std::max(sx, sy) : std::min(sx, sy);
  const int inkWidth = static_cast<int>(intrinsic.width * factor + 0.5);
  const int inkHeight = static_cast<int>(intrinsic.height * factor + 0.5);
  const int left = all.left + (all.width() - inkWidth) / 2;
  const int top = all.top + (all.height() - inkHeight) / 2;
  icon->drawInto(canvas, Rect{left, top, left + inkWidth, top + inkHeight}, ink);
}

bool ImageView::setProperty(const std::string& name, const Value& value) {
  if (name == "fit") {
    const std::string mode = value.toString();
    if (mode == "cover") {
      fit = 1;
    } else if (mode == "stretch" || mode == "fill") {
      fit = 2;
    } else {
      fit = 0;
    }
    invalidate();
    return true;
  }
  if (name == "placeholder") {
    placeholder = colorFromValue(value);
    invalidate();
    return true;
  }
  return View::setProperty(name, value);
}

Value ImageView::getProperty(const std::string& name) const {
  if (name == "fit") {
    if (fit == 1) return Value(std::string("cover"));
    if (fit == 2) return Value(std::string("stretch"));
    return Value(std::string("contain"));
  }
  if (name == "placeholder") return Value(formatColor(placeholder));
  return View::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
