// `StatusBar`：底部一条状态栏，横向排子视图。
#include "aipy/ui/ui.h"

namespace aipy {
namespace ui {

// ── StatusBar ──

StatusBar::StatusBar() {
  orientation = Orientation::kHorizontal;
  crossAlign = Align::kCenter;
  backgroundRole = &Theme::pane;
  paddingLeft = paddingRight = 12;
  paddingTop = paddingBottom = 6;
  fontSize = 12;
}

void StatusBar::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  // 顶上一条分隔线：状态栏是「内容区结束」的记号，没有它那一块与正文
  // 连成一片，看不出边界。
  canvas.fillRect(Rect{all.left, all.top, all.right, all.top + scale(1)},
                  theme().line);
}


}  // namespace ui
}  // namespace aipy
