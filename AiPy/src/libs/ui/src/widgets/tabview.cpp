// `TabView`：顶上一排页签，底下只显示选中的那一页。
//
// ── 为什么页签文字取子视图的 `text` ──
//
// 不另设 `tabs` 列表：那会把「第几个文字配第几个子视图」变成一份要维护的
// 对应关系，而两份信息一旦错位，症状是「点了第二个页签显示第一个页面的
// 内容」。子视图自己的 `text` 只有一个来源，不可能对错。
//
// ── 外观取自主题，不另造配色 ──
//
// 页签条就是一条 `headerBg` 的横带 + 底下一条 `line` 分隔线；选中页签用
// `accent` 的文字与一条 2px 的下划线，悬停用 `hover` 底色。全部是 `Theme`
// 里已有的字段——示例与库共用一套配色，同屏不会出现第三种蓝。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <string>

namespace aipy {
namespace ui {

namespace {

// 选中页签底下那条强调线的厚度（设计值）。2px 是 Windows 里 TabView
// （设置页、浏览器）通用的那个值：1px 太细看不清，3px 显得像进度条。
constexpr int kActiveLineHeight = 2;

}  // namespace

TabView::TabView() {
  tabHeight = 36;
  tabPadX = 14;
  tabGap = 2;
  backgroundRole = &Theme::pane;
  minHeight = 0;
}

// ── 页签文字与几何 ──

std::string TabView::tabLabel(int index) const {
  if (index < 0 || index >= static_cast<int>(children_.size())) return std::string();
  const ViewPtr& page = children_[static_cast<std::size_t>(index)];
  if (!page->text.empty()) return page->text;
  // 没写 `text` 的页退成「页 N」。为什么不画空页签：一个点不中、也看不出
  // 是什么的空白块，比一个占位名更难用。
  return "页 " + std::to_string(index + 1);
}

Rect TabView::tabRect(int index) const {
  if (index < 0 || index >= static_cast<int>(children_.size())) return Rect{};
  const Rect content = contentRect();
  const int strip = scale(tabHeight);
  const int pixel = scale(fontSize);
  const int pad = scale(tabPadX);
  const int gap = scale(tabGap);

  int left = content.left;
  for (int probe = 0; probe < index; ++probe) {
    const int textWidth = native::measureText(tabLabel(probe), pixel, bold).width;
    left += textWidth + pad * 2 + gap;
  }
  const int textWidth = native::measureText(tabLabel(index), pixel, bold).width;
  const int span = textWidth + pad * 2;
  return Rect{left, content.top, left + span, content.top + strip};
}

// 点在页签条上：返回页签序号。`windowY` 必须落在标签条那一条里——页签
// 条以下的内容区不该被当成页签。
int TabView::tabAt(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return -1;
  const Rect content = contentRect();
  const int stripBottom = abs.top + content.top + scale(tabHeight);
  if (windowY >= stripBottom) return -1;
  for (int index = 0; index < static_cast<int>(children_.size()); ++index) {
    const Rect tab = tabRect(index).moved(abs.left, abs.top);
    if (tab.contains(windowX, windowY)) return index;
  }
  return -1;
}

// ── 布局 ──

Size TabView::measureSelf(const Size& available) {
  // 有可用空间就撑满：标签页的内容区尺寸由容器决定，不是由某一个页决定
  // ——否则切页时整个窗口会跟着跳。
  if (available.width > 0 && available.height > 0) return available;
  const int strip = scale(tabHeight);
  const ViewPtr& page = children_.empty()
                            ? ViewPtr()
                            : children_[static_cast<std::size_t>(
                                  std::min(selected, static_cast<int>(children_.size()) - 1))];
  if (!page) return Size{available.width > 0 ? available.width : 240, strip};
  const Size want = page->measure(available);
  return Size{available.width > 0 ? available.width : want.width,
              available.height > 0 ? available.height : strip + want.height};
}

void TabView::layoutChildren(const Rect& content) {
  const int strip = scale(tabHeight);
  const Rect pageArea{content.left, content.top + strip, content.right, content.bottom};
  for (int index = 0; index < static_cast<int>(children_.size()); ++index) {
    const ViewPtr& page = children_[static_cast<std::size_t>(index)];
    if (!page->visible) continue;
    // 没选中的页排成空矩形：不画、也不参与命中。不用 `visible = false`——
    // 那会让脚本看到「这个页看不见了」，而它与「在另一个页签里」是两件事。
    if (index == selected) {
      page->layout(pageArea);
    } else {
      page->layout(Rect{});
    }
  }
}

// ── 绘制 ──

void TabView::drawSelf(Canvas& canvas) {
  const Rect content = contentRect();
  if (content.isEmpty()) return;
  const Theme& t = theme();
  const int strip = scale(tabHeight);
  const int pixel = scale(fontSize);

  // 标签条底色：`headerBg` 比 pane 沉一档，页签条与内容区才有分层。
  const Rect stripRect{content.left, content.top, content.right, content.top + strip};
  canvas.fillRect(stripRect, t.headerBg);
  // 底边一条分隔线：页签条与内容区的边界。
  canvas.fillRect(Rect{content.left, stripRect.bottom - scale(1), content.right,
                       stripRect.bottom},
                  t.line);

  for (int index = 0; index < static_cast<int>(children_.size()); ++index) {
    const ViewPtr& page = children_[static_cast<std::size_t>(index)];
    if (!page->visible) continue;
    const Rect tab = tabRect(index);
    if (tab.isEmpty()) continue;
    const bool active = index == selected;
    const bool hot = index == hotTab_;

    if (active) {
      // 选中页签：底色回到内容区那个 pane（与下面的页面连成一片），底边
      // 压一条强调线。这是「当前在哪一页」最直接的视觉证据。
      canvas.fillRect(Rect{tab.left, tab.top, tab.right, tab.bottom - scale(kActiveLineHeight)},
                      t.pane);
      canvas.fillRect(Rect{tab.left, tab.bottom - scale(kActiveLineHeight), tab.right,
                           tab.bottom},
                      t.accent);
    } else if (hot) {
      const Rect hover = tab.inset(scale(2), scale(4), scale(2), scale(4));
      if (!hover.isEmpty()) canvas.fillRoundRect(hover, scale(4), t.hover);
    }

    canvas.drawText(tabLabel(index),
                    Rect{tab.left + scale(tabPadX), tab.top,
                         std::max(tab.left + scale(tabPadX), tab.right - scale(tabPadX)),
                         tab.bottom - scale(kActiveLineHeight)},
                    active ? t.accent : (hot ? t.text : t.textHead), pixel, bold, 0);
  }
}

// ── 交互 ──

void TabView::selectTab(int index, bool notify) {
  if (index < 0 || index >= static_cast<int>(children_.size())) return;
  if (index == selected) return;
  selected = index;
  // 页的矩形变了：只重画不够，必须重排。
  requestWindowLayout();
  if (notify && onChange) onChange(Value(static_cast<long long>(selected)));
}

void TabView::requestWindowLayout() {
  if (Window* host = window()) host->requestLayout();
  invalidate();
}

bool TabView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  const int tab = tabAt(windowX, windowY);
  if (tab < 0) return View::dispatchMouseDown(windowX, windowY);
  pressedTab_ = tab;
  pressed = true;
  invalidate();
  return true;
}

bool TabView::dispatchMouseUp(int windowX, int windowY) {
  const int wasPressed = pressedTab_;
  pressedTab_ = -1;
  if (wasPressed >= 0) {
    pressed = false;
    // 按下与松开都落在同一个页签上才算切换：拖出去再松手是取消。
    if (tabAt(windowX, windowY) == wasPressed) selectTab(wasPressed, true);
    invalidate();
    return true;
  }
  return View::dispatchMouseUp(windowX, windowY);
}

void TabView::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  const int tab = tabAt(windowX, windowY);
  if (tab != hotTab_) {
    hotTab_ = tab;
    invalidate();
  }
}

void TabView::cancelGesture() {
  if (pressedTab_ < 0 && hotTab_ < 0) return;
  pressedTab_ = -1;
  hotTab_ = -1;
  pressed = false;
  invalidate();
}

// ── 属性 ──

bool TabView::setProperty(const std::string& name, const Value& value) {
  if (name == "selected") {
    const int next = static_cast<int>(value.toInt());
    if (next < 0 || next >= static_cast<int>(children_.size())) {
      // 空 TabView 上设 selected=0 是合法的（页还没加进来），但越界不是。
      if (!children_.empty()) {
        diagnose("ui: tabview.selected 超出范围（" + std::to_string(next) + "）");
      }
      return true;
    }
    selectTab(next, true);
    return true;
  }
  if (name == "tab_height") {
    tabHeight = std::max(1, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "pad_x") {
    tabPadX = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "gap") {
    tabGap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value TabView::getProperty(const std::string& name) const {
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "tab_height") return Value(static_cast<long long>(tabHeight));
  if (name == "pad_x") return Value(static_cast<long long>(tabPadX));
  if (name == "gap") return Value(static_cast<long long>(tabGap));
  if (name == "count") return Value(static_cast<long long>(children_.size()));
  // 页签文字（与子视图的 `text` 一一对应）。只读：要改就去改那个页的 text。
  if (name == "tabs") {
    Value::List out;
    for (int index = 0; index < static_cast<int>(children_.size()); ++index) {
      out.push_back(Value(tabLabel(index)));
    }
    return Value::list(std::move(out));
  }
  // 当前选中页签的矩形（本视图局部坐标）。第 n 个页签的矩形要算，所以再多
  // 给一个 `tab_rect` 型的按需查询没有意义——脚本拿 `selected` 配这个值就够。
  if (name == "tab_box") {
    const Rect box = tabRect(selected);
    Value::List out;
    out.push_back(Value(static_cast<long long>(box.left)));
    out.push_back(Value(static_cast<long long>(box.top)));
    out.push_back(Value(static_cast<long long>(box.right)));
    out.push_back(Value(static_cast<long long>(box.bottom)));
    return Value::list(std::move(out));
  }
  return View::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
