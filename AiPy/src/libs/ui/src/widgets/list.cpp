// `ListView`：等高行的单选列表，滚轮与点击都可用。
//
// 滚动量、滚轮、滚动条全在 `ScrollView`——这里只剩「怎么画一行」与「点到第
// 几行」。早先它自己存了一个 `scroll_` 并画了一条 4px 的细条：同一个库里
// 两套滚动实现，症状是列表的条比树的条细一档、鼠标移上去也不会变粗。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"

#include <algorithm>
#include <string>

namespace aipy {
namespace ui {

// ── ListView ──

ListView::ListView() {
  rowHeight = 30;
  listPadX = 12;
  fontSize = 14;
  minHeight = 0;
}

Size ListView::measureSelf(const Size& available) {
  const int rows = static_cast<int>(items.size());
  return Size{available.width > 0 ? available.width : 160,
              rows > 0 ? rows * scale(rowHeight) : scale(rowHeight)};
}

// 内容高度 = 行数 × 行高。滚动条要靠它算滑块长度，视口高度由基类给。
int ListView::contentHeight() const {
  return static_cast<int>(items.size()) * scale(rowHeight);
}

int ListView::wheelStep() const {
  // 一格滚三行：一行太慢、一屏太快。
  return std::max(1, rowHeight) * 3;
}

// 自己画内容，没有子视图：滚动只重画就够，不必重排整棵树。
void ListView::onScrollChanged() { invalidate(); }

int ListView::rowAt(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return -1;
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return -1;
  const int row = (windowY - abs.top + scroll_) / rowPixels;
  if (row < 0 || row >= static_cast<int>(items.size())) return -1;
  return row;
}

void ListView::ensureSelectedVisible() {
  if (selected < 0) return;
  const Rect all = localRect();
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;
  // 还没排布过（高度未知）时只保证非负，不决定滚多远。
  //
  // 早先这里照常算：`content - all.height()` 在高度为 0 时等于整份内容，
  // 于是「布局之前设一次 selected」会把滚动量设成**最底部**的那个位置。
  // 布局之后没人再纠正它，症状是列表从头显示却点到别的行——`rowAt` 用的
  // 是加上滚动量的坐标，两者对不上。
  if (all.height() <= 0) {
    setScrollOffset(0);
    return;
  }
  const int top = selected * rowPixels;
  const int bottom = top + rowPixels;
  int target = scroll_;
  if (top < target) {
    target = top;
  } else if (bottom > target + all.height()) {
    target = bottom - all.height();
  }
  setScrollOffset(target);
}

void ListView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;

  // 行区裁剪到自身范围：滚动时行会上下溢出。
  //
  // 右边留出滚动条的让位量：滚动条是浮层，压着文字读不了——但它只让位
  // 「条子真的可能出现」的那点宽度，行本身仍然铺满。
  canvas.pushClip(all);
  const int first = std::max(0, scroll_ / rowPixels);
  const int last = std::min(static_cast<int>(items.size()) - 1,
                            (scroll_ + all.height()) / rowPixels);
  const int textRight = all.right - scrollBarReserve();
  for (int row = first; row <= last; ++row) {
    const int top = all.top + row * rowPixels - scroll_;
    const Rect box{all.left, top, all.right, top + rowPixels};
    if (row == selected) {
      canvas.fillRect(box, t.selBg);
    } else if (hovered && pressedRow_ == row) {
      canvas.fillRect(box, t.rowHover);
    }
    const std::string shown =
        ellipsize(items[static_cast<std::size_t>(row)],
                  textRight - box.left - scale(listPadX) * 2, pixel, bold);
    canvas.drawText(shown,
                    Rect{box.left + scale(listPadX), box.top,
                         std::max(box.left + scale(listPadX), textRight - scale(listPadX)),
                         box.bottom},
                    t.text, pixel, bold, 0);
  }
  canvas.popClip();
}

bool ListView::setProperty(const std::string& name, const Value& value) {
  if (name == "items") {
    items.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) items.push_back(item.toString());
    } else if (!value.isNone()) {
      items.push_back(value.toString());
    }
    if (selected >= static_cast<int>(items.size())) selected = -1;
    ensureSelectedVisible();
    requestLayout();
    return true;
  }
  if (name == "selected") {
    const int next = static_cast<int>(value.toInt());
    if (next < -1 || next >= static_cast<int>(items.size())) {
      diagnose("ui: list.selected 超出范围（" + std::to_string(next) + "）");
      return true;
    }
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (name == "row_height") {
    rowHeight = std::max(1, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "pad_x") {
    listPadX = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return ScrollView::setProperty(name, value);
}

Value ListView::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "row_height") return Value(static_cast<long long>(rowHeight));
  if (name == "count") return Value(static_cast<long long>(items.size()));
  // `text` 读回来是当前选中行：脚本写 `print(lst.text)` 比 `lst.items[lst.selected]`
  // 自然，而后者在都没有选中时会下标越界。
  if (name == "text") {
    if (selected < 0 || selected >= static_cast<int>(items.size())) return Value("");
    return Value(items[static_cast<std::size_t>(selected)]);
  }
  return ScrollView::getProperty(name);
}

bool ListView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  // 先给滚动条：点在滑块或轨道上就由基类处理，不该顺带选中一行。
  if (scrollBarMouseDown(windowX, windowY)) return true;
  pressedRow_ = rowAt(windowX, windowY);
  pressed = true;
  invalidate();
  return true;
}

bool ListView::dispatchMouseUp(int windowX, int windowY) {
  // 松开时先问「是不是在结束一次滚动条拖动」，再走行选中。
  const bool wasDragging = scrollBarMouseUp();
  bool handled = View::dispatchMouseUp(windowX, windowY);
  if (wasDragging) handled = true;
  const int row = rowAt(windowX, windowY);
  const int wasPressed = pressedRow_;
  pressedRow_ = -1;
  if (!enabled || row < 0 || row != wasPressed) {
    invalidate();
    return handled;
  }
  if (row != selected) {
    selected = row;
    ensureSelectedVisible();
    invalidate();
    if (onSelect) onSelect(Value(static_cast<long long>(selected)));
  } else if (onActivate) {
    // 再点一次同一行 = 激活（双击的等价物）。为什么不接双击：本库的鼠标
    // 消息没有「第几次点击」，而两次单击的间隔在脚本层也判断不了。
    onActivate(Value(static_cast<long long>(selected)));
  }
  return true;
}

bool ListView::dispatchKey(const std::string& key) {
  if (!focused || items.empty()) return false;
  if (key == "Up" || key == "Down") {
    int next = selected + (key == "Up" ? -1 : 1);
    next = std::max(0, std::min(static_cast<int>(items.size()) - 1, next));
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (key == "Return") {
    if (onActivate && selected >= 0) {
      onActivate(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (key == "Home" || key == "End") {
    const int next = key == "Home" ? 0 : static_cast<int>(items.size()) - 1;
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  return false;
}

}  // namespace ui
}  // namespace aipy
