// `Divider`：一条分隔线。默认横向——「内容块之间的横线」是最常见的用法。
#include "aipy/ui/ui.h"

namespace aipy {
namespace ui {

// ── Divider ──

Divider::Divider() {
  // 默认横向：分隔线绝大多数时候是「内容块之间的横线」，竖线要显式声明。
  orientation = Orientation::kHorizontal;
  minHeight = 1;
}

Size Divider::measureSelf(const Size& available) {
  if (orientation == Orientation::kHorizontal) {
    return Size{available.width > 0 ? available.width : 1, scale(1)};
  }
  return Size{scale(1), available.height > 0 ? available.height : 1};
}

void Divider::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const Theme& t = theme();
  const Color line = borderColor != kNoColor
                         ? borderColor
                         : (background != kNoColor ? background : t.line);
  canvas.fillRect(all, line);
}


}  // namespace ui
}  // namespace aipy
