// `ProgressBar`：一条进度槽 + 一段进度条，只读显示。
#include "aipy/ui/ui.h"

#include <algorithm>
#include <cmath>

namespace aipy {
namespace ui {

namespace {

// 把 0..1 的进度映射成像素，夹住两端。`value` 允许脚本给任何数（拖动的
// 瞬时值可能略微越界），越界时既不画到控件外面、也不留一条反色的缝。
int progressPixel(double value, int width) {
  if (width <= 0) return 0;
  if (!(value > 0.0)) return 0;
  if (value >= 1.0) return width;
  return static_cast<int>(value * static_cast<double>(width) + 0.5);
}

}  // namespace

// ── ProgressBar ──
//
// 布局约定：`rowGap` 不是它的字段——RadioGroup 继承了 GroupView，两者
// 命名空间是分开的，不会互相影响。

ProgressBar::ProgressBar() {
  trackHeight = 6;
  minHeight = 6;
}

Size ProgressBar::measureSelf(const Size& available) {
  return Size{available.width > 0 ? available.width : 120, scale(trackHeight)};
}

void ProgressBar::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const Theme& t = theme();
  const int radius = scale(trackHeight / 2);

  canvas.fillRoundRect(all, radius, trackColor != 0 ? trackColor : t.lineSoft);

  if (indeterminate) {
    // 来回跑的一条色带：宽度取控件的一半，相位 0..1 决定它的左端位置。
    // 为什么不做「模糊光带」：GDI+ 的路径渐变在这条细条上会糊成一片灰，
    // 而一条实色带在任何缩放下都看得出「它在动」。
    const int band = std::max(scale(24), all.width() / 3);
    const int travel = all.width() + band;
    const int left = all.left - band + static_cast<int>(phase * travel);
    const Rect region{std::max(all.left, left), all.top,
                      std::min(all.right, left + band), all.bottom};
    if (!region.isEmpty()) {
      canvas.fillRoundRect(region, radius, fillColor != 0 ? fillColor : t.accent);
    }
    return;
  }

  const int filled = progressPixel(value, all.width());
  if (filled <= 0) return;
  const Rect region{all.left, all.top, all.left + filled, all.bottom};
  canvas.fillRoundRect(region, radius, fillColor != 0 ? fillColor : t.accent);
}

bool ProgressBar::setProperty(const std::string& name, const Value& input) {
  if (name == "value") {
    const double next = input.toFloat();
    value = next < 0.0 ? 0.0 : (next > 1.0 ? 1.0 : next);
    invalidate();
    return true;
  }
  if (name == "indeterminate") {
    indeterminate = input.toBool();
    invalidate();
    return true;
  }
  if (name == "track_height") {
    trackHeight = std::max(1, static_cast<int>(input.toInt()));
    requestLayout();
    return true;
  }
  if (name == "track_color") {
    trackColor = colorFromValue(input);
    invalidate();
    return true;
  }
  if (name == "fill_color") {
    fillColor = colorFromValue(input);
    invalidate();
    return true;
  }
  if (name == "phase") {
    // 相位必须可由脚本推进：库自己不开定时器（全库只有一个消息循环，动画
    // 归脚本），而不暴露它就等于 `indeterminate` 永远停在起点——一条色带
    // 贴在左边不动，看起来和「进度 0%」没有区别。
    const double next = input.toFloat();
    phase = next < 0.0 ? 0.0 : (next >= 1.0 ? next - std::floor(next) : next);
    invalidate();
    return true;
  }
  return View::setProperty(name, input);
}

Value ProgressBar::getProperty(const std::string& name) const {
  if (name == "value") return Value(value);
  if (name == "indeterminate") return Value(indeterminate);
  if (name == "phase") return Value(phase);
  if (name == "track_height") return Value(static_cast<long long>(trackHeight));
  return View::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
