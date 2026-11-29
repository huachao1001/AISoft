// `SidePanel`：可收起的侧栏。高度交给内容，宽度是固定值。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── SidePanel ──

SidePanel::SidePanel() {
  orientation = Orientation::kVertical;
  expandedWidth = 230;
}

Size SidePanel::measureSelf(const Size& available) {
  // 收起时宽度收到 0：内容不隐藏，只是被裁掉——「一下消失」会让画面
  // 空一阵，反而更跳。
  //
  // 宽度是**固定值**，高度交给内容（GroupView 的算法）：侧栏是「一列里
  // 的一条」，高度该由它自己和 `height="match"` 决定。早先这里直接返回
  // `available.height`，等于把「高度铺满」设成了默认——放进竖排容器时它
  // 会吃掉整屏，后面的兄弟全被压在它下面（画面看着像「控件消失了」）。
  const int panelWidth = collapsed ? 0 : scale(expandedWidth);
  const Size content = GroupView::measureSelf(available);
  return Size{panelWidth, content.height};
}

bool SidePanel::setProperty(const std::string& name, const Value& value) {
  if (name == "collapsed") {
    collapsed = value.toBool();
    requestLayout();
    return true;
  }
  if (name == "expanded_width") {
    expandedWidth = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return GroupView::setProperty(name, value);
}

Value SidePanel::getProperty(const std::string& name) const {
  if (name == "collapsed") return Value(collapsed);
  if (name == "expanded_width") {
    return Value(static_cast<long long>(expandedWidth));
  }
  return GroupView::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
