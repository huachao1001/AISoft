// `ButtonBar`：底部按钮条，两种形态——从左往右排，或整组居中。
//
// 自带 `measureSelf` / `layoutChildren`：`GroupView` 的线性布局固定「从左边
// 开始排」，而这个控件要在排之前先留两端空白，`centered` 时还要把起点右移。
//
// **没有「靠右」这一种。** AiUI 的 `ButtonBar` 也只有这两种；多一种就让
// 「这条按钮停在哪」多一个要记的开关，而靠右在 XML 里用一层容器就能表达。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── ButtonBar ──

ButtonBar::ButtonBar() {
  orientation = Orientation::kHorizontal;
  crossAlign = Align::kCenter;
  gap = 8;
  edgePad = 12;
}

Size ButtonBar::measureSelf(const Size& available) {
  const Size inner = GroupView::measureSelf(available);
  // 两端留白算进期望尺寸：不写这一句时按钮条会比内容窄 `edgePad * 2`，
  // 在「wrap 宽度 + 居中」的父容器里会显得整体偏左。
  return Size{inner.width + scale(edgePad) * 2, inner.height};
}

void ButtonBar::layoutChildren(const Rect& content) {
  // 两端内缩交给这里，而不是 padding：padding 会同时缩掉背景与边框，
  // 而按钮条有底色时那圈底色应当铺满整条（分开才像一条栏）。
  const int pad = scale(edgePad);
  const Rect inner =
      content.inset(pad, 0, pad, 0);
  if (!centered) {
    GroupView::layoutChildren(inner);
    return;
  }
  // 居中：先按内容量一次总宽，再把起点右移半个剩余量。
  const Size want = GroupView::measureSelf(Size{inner.width(), inner.height()});
  const int shift = std::max(0, (inner.width() - want.width) / 2);
  GroupView::layoutChildren(
      Rect{inner.left + shift, inner.top, inner.right, inner.bottom});
}

bool ButtonBar::setProperty(const std::string& name, const Value& value) {
  if (name == "edge_pad") {
    edgePad = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "centered") {
    centered = value.toBool();
    requestLayout();
    return true;
  }
  return GroupView::setProperty(name, value);
}

Value ButtonBar::getProperty(const std::string& name) const {
  if (name == "edge_pad") return Value(static_cast<long long>(edgePad));
  if (name == "centered") return Value(centered);
  return GroupView::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
