// 双栏代码视图。纵向滚动的入口统一在子控件，滚轮、滚动条、光标和
// 脚本改变偏移后走同一条通知路径，联动不会占用脚本的事件回调。
#include "aipy/ui/ui.h"
#include "core/scrollbar.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace aipy {
namespace ui {

void CodePane::notifyScrollChanged() {
  // 纯布局恢复不触发浮层。主动滚动和被联动的栏分别记录自己的滚动。
  if (host_ && host_->syncState_ == CodeView::SyncState::Layout) return;
  scrollBarVisibility_.showFor(*this);
  if (host_ && parent() == host_) host_->synchronize(this);
  // 与脚本读取 scroll 的单位一致，滚轮、键盘、拖动和联动共用通知入口。
  if (onScroll) onScroll(getProperty("scroll"));
}

void CodePane::dispatchMouseMove(int x, int y) {
  // 拖分隔条时两栏的边界要到下一次布局才更新，不能用旧边界判断悬停。
  if (host_ && host_->splitter()->pressed) {
    clearHover();
    return;
  }
  View::dispatchMouseMove(x, y);
}

void CodePane::scrollByWheel(int delta) {
  if (!delta) return;
  long long amount = static_cast<long long>(delta) * linePixels() * 3 / 120;
  if (!amount) amount = delta > 0 ? 1 : -1;
  scrollToPixels(static_cast<int>(std::clamp<long long>(
      scrollPixels() - amount, 0, maxScrollPixels())));
}

bool CodePane::dispatchWheel(int x, int y, int delta) {
  if (!visible || !enabled || !absoluteBounds().contains(x, y)) return false;
  if (!maxScrollPixels()) return false;
  scrollByWheel(delta);
  return true;
}

class CodeView::Splitter : public View {
 public:
  Splitter() {
    cursor = "size_h";
    backgroundRole = &Theme::body;
  }

  bool dispatchMouseDown(int x, int y) override {
    if (!View::dispatchMouseDown(x, y)) return false;
    grab_ = x - absoluteBounds().left;
    invalidateSelf();
    return true;
  }

  bool continuesGestureOutsideWindow() const override { return pressed; }

  void dispatchMouseMove(int x, int y) override {
    View::dispatchMouseMove(x, y);
    if (!pressed) return;
    auto* split = dynamic_cast<CodeView*>(parent());
    if (!split) return;
    const Rect left = split->left_->absoluteBounds();
    const int available = left.width() + split->right_->bounds().width();
    if (available < 3) return;
    const int width = split->clampWidth(x - grab_ - left.left, available);
    if (width == left.width()) return;
    split->splitRatio_ = static_cast<double>(width) / available;
    split->requestLayout();
  }

  bool dispatchMouseUp(int x, int y) override {
    if (!pressed) return false;
    View::dispatchMouseUp(x, y);
    hovered = absoluteBounds().contains(x, y);
    invalidateSelf();
    return true;
  }

 protected:
  bool takesPress() const override { return true; }

  void drawSelf(Canvas& canvas) override {
    // 整个间隙都能拖动，只有悬停或拖动时才显示居中的高亮线。
    if (!hovered && !pressed) return;
    const Rect box = localRect();
    const int stroke = std::min(box.width(), std::max(1, scale(4)));
    const int left = (box.width() - stroke) / 2;
    canvas.fillRect(Rect{left, 0, left + stroke, box.height()}, theme().accent);
  }

 private:
  int grab_ = 0;
};

CodeView::CodeView(std::shared_ptr<CodePane> left,
                   std::shared_ptr<CodePane> right)
    : left_(std::move(left)), right_(std::move(right)),
      splitter_(std::make_shared<Splitter>()) {
  backgroundRole = &Theme::pane;
  left_->host_ = right_->host_ = this;
  add(left_);
  add(splitter_);
  add(right_);
}

CodeView::~CodeView() {
  // 脚本可能继续持有子控件，解除它们到双栏容器的父指针。
  left_->host_ = right_->host_ = nullptr;
  detach();
  clearChildren();
}

Size CodeView::measureSelf(const Size& available) {
  return Size{available.width > 0 ? available.width : scale(480),
              available.height > 0 ? available.height : scale(240)};
}

int CodeView::clampWidth(int width, int available) const {
  const int minimum = available / 3;
  return std::clamp(width, std::min(scale(180), minimum),
                    available - std::min(scale(260), minimum));
}

void CodeView::layoutChildren(const Rect& content) {
  if (mode_ != Mode::Split) {
    const int top = std::min(content.bottom, content.top + headerHeight());
    const Rect body{content.left, top, content.right, content.bottom};
    left_->layout(left_->visible ? body : Rect{});
    right_->layout(right_->visible ? body : Rect{});
    splitter_->layout(Rect{});
    if (!body.isEmpty()) synchronize(nullptr);
    return;
  }
  const int gap = std::min(scale(10), content.width() / 3);
  const int available = content.width() - gap;
  const int leftWidth = clampWidth(
      static_cast<int>(std::lround(available * splitRatio_)), available);
  const int edge = content.left + leftWidth;
  const int top = std::min(content.bottom, content.top + headerHeight());
  left_->layout(Rect{content.left, top, edge, content.bottom});
  splitter_->layout(Rect{edge, content.top, edge + gap, content.bottom});
  right_->layout(Rect{edge + gap, top, content.right, content.bottom});
  if (available > 0 && top < content.bottom) synchronize(nullptr);
}

CodePane& CodeView::primaryPane() const {
  return mode_ == Mode::Preview ? *right_ : *left_;
}

void CodeView::setMode(Mode mode) {
  if (mode_ == mode) return;
  cancelGestures();
  mode_ = mode;
  left_->visible = mode != Mode::Preview;
  right_->visible = mode != Mode::Editor;
  splitter_->visible = mode == Mode::Split;
  if (!splitter_->visible) splitter_->clearHover();
  for (CodePane* pane : {left_.get(), right_.get()}) {
    if (pane->visible) continue;
    pane->clearHover();
    pane->clearFocus();
  }
  requestLayout();
}

void CodeView::setSyncScroll(bool enabled) {
  if (syncScroll_ == enabled) return;
  syncScroll_ = enabled;
  if (enabled) synchronize(&primaryPane());
}

void CodeView::synchronize(CodePane* source) {
  if (!syncScroll_ || syncState_ != SyncState::Idle) return;
  if (source && (!source->visible || (source != left_.get() && source != right_.get()))) return;
  // 子类更新另一栏时会再次收到滚动通知，只处理最外层。
  syncState_ = source ? SyncState::Scrolling : SyncState::Layout;
  onSyncScroll(source);
  syncState_ = SyncState::Idle;
}

bool CodeView::setProperty(const std::string& name, const Value& value) {
  if (name == "mode") {
    const std::string mode = value.toString();
    if (mode == "editor") setMode(Mode::Editor);
    else if (mode == "preview") setMode(Mode::Preview);
    else if (mode == "split") setMode(Mode::Split);
    else return false;
    return true;
  }
  if (name == "scroll") return primaryPane().setProperty(name, value);
  if (name == "sync_scroll") {
    setSyncScroll(value.toBool());
    return true;
  }
  if (name == "split_ratio") {
    const double ratio = value.toFloat();
    if (!std::isfinite(ratio)) return false;
    splitRatio_ = std::clamp(ratio, 0.0, 1.0);
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value CodeView::getProperty(const std::string& name) const {
  if (name == "mode") {
    if (mode_ == Mode::Editor) return Value("editor");
    if (mode_ == Mode::Preview) return Value("preview");
    return Value("split");
  }
  if (name == "scrollable") return Value(primaryPane().maxScrollPixels() > 0);
  if (name == "scroll" || name == "max_scroll") {
    return primaryPane().getProperty(name);
  }
  if (name == "split_ratio") return Value(splitRatio_);
  if (name == "sync_scroll") return Value(syncScroll_);
  return View::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
