// `ScrollView`：一切可滚动视图的基类。滚动位置、滚轮、滚动条都在这里。
//
// 浮层式滚动条，悬停加粗，默认移出当前视图即隐藏。
// 差别只有一处——AiUI 的 `contentHeight()` 是纯虚，把「往 ScrollView 里塞一棵
// 比视口高的子树」留给使用者自己算；这里给它一个默认实现（量子视图外接矩
// 形），于是 XML 里写 `<ScrollView>` 直接就可滚。
#include "aipy/ui/ui.h"
#include "core/scrollbar.h"

#include <algorithm>

namespace aipy {
namespace ui {

namespace {

// 圆角半径取厚度的一半，两端才是标准的半圆端帽。
int capRadius(int thickness) { return std::max(1, thickness / 2); }

}  // namespace

ScrollView::ScrollView() { minHeight = 0; }

// ── 内容尺寸 ──
//
// 默认按子视图的外接矩形算。`layoutChildren` 每排一次都会把它量出来存进
// `contentHeight_` / `contentWidth_`，所以这里只回缓存——绘制与命中每帧都要
// 问它，重算一遍等于把测量跑两遍。
int ScrollView::contentHeight() const { return contentHeight_; }
int ScrollView::contentWidth() const { return contentWidth_; }

// ── 视口 ──
//
// 视口是「内容真正露出来的那一块」：扣掉 padding，再扣掉子类声明的固定区
// （表头之类）。为什么用 `contentRect()` 而不是 `localRect()`：padding 是
// 控件自己声明的内缩，滚动内容不该压在上面。
Rect ScrollView::viewportRect() const {
  const Rect area = contentRect();
  const int left = area.left + viewportLeft();
  const int top = area.top + viewportTop();
  const int room = std::max(0, std::min(viewportWidth(), area.right - left));
  const int depth = std::max(0, std::min(viewportHeight(), area.bottom - top));
  return Rect{left, top, left + room, top + depth};
}

int ScrollView::viewportTop() const { return 0; }
int ScrollView::viewportLeft() const { return 0; }

int ScrollView::viewportHeight() const {
  return std::max(0, contentRect().height() - viewportTop());
}

int ScrollView::viewportWidth() const {
  return std::max(0, contentRect().width() - viewportLeft());
}

int ScrollView::maxScroll() const {
  return std::max(0, contentHeight() - viewportHeight());
}

int ScrollView::maxScrollX() const {
  return std::max(0, contentWidth() - viewportWidth());
}

bool ScrollView::isScrollable() const { return verticalScroll_ && maxScroll() > 0; }
bool ScrollView::isScrollableX() const {
  return horizontalScroll_ && maxScrollX() > 0;
}

int ScrollView::clampScroll(int offset) const {
  return std::max(0, std::min(offset, maxScroll()));
}

int ScrollView::clampScrollX(int offset) const {
  return std::max(0, std::min(offset, maxScrollX()));
}

// ── 方向开关 ──

void ScrollView::setVerticalScrollEnabled(bool on) {
  if (verticalScroll_ == on) return;
  verticalScroll_ = on;
  // 关掉一个方向之后那个方向的偏移没有意义了：留着它会让「重新打开」时
  // 内容突然跳回上次的位置，而用户以为它该从顶上开始。
  if (!on) scroll_ = 0;
  onScrollChanged();
}

void ScrollView::setHorizontalScrollEnabled(bool on) {
  if (horizontalScroll_ == on) return;
  horizontalScroll_ = on;
  if (!on) scrollX_ = 0;
  onScrollChanged();
}

// ── 滚动状态 ──

void ScrollView::setScrollOffset(int offset) {
  const int next = clampScroll(offset);
  if (next == scroll_) return;
  scroll_ = next;
  scrollBarVisibility_.showFor(*this);
  onScrollChanged();
}

void ScrollView::scrollBy(int delta) { setScrollOffset(scroll_ + delta); }

void ScrollView::setScrollOffsetX(int offset) {
  const int next = clampScrollX(offset);
  if (next == scrollX_) return;
  scrollX_ = next;
  scrollBarVisibility_.showFor(*this);
  onScrollChanged();
}

void ScrollView::scrollByX(int delta) { setScrollOffsetX(scrollX_ + delta); }

// 滚动位置变了。基类有子视图，而子视图的坐标里含滚动量——**必须重排**，
// 只 `invalidate()` 会画出一棵停在原地的树。
//
// 这里绕开 `View::requestLayout()`（它只 invalidate）：真正让窗口重排的是
// `Window::requestLayout()`。自己画内容的子类（列表 / 树）没有子视图，覆写
// 成只 invalidate 就不会每滚一格重排整棵树。
void ScrollView::onScrollChanged() {
  if (Window* host = window()) host->requestLayout();
  invalidate();
}

// ── 布局 ──
//
// 两遍：先用 `measure` 量出内容外接矩形，夹住滚动量，再按最终偏移摆放。
// 一遍做不到——第一帧还不知道内容有多高，滚动量也就无从夹起。
void ScrollView::layoutChildren(const Rect& content) {
  contentHeight_ = 0;
  contentWidth_ = 0;

  // 内容坐标系的原点就是 content 的左上角（滚动量是 0 时的位置）。
  const int roomWidth = content.width();

  // ── 量内容时高度给 0（= 不设上限）──
  //
  // 给真实视口高度会让 `GroupView::measureSelf` 把内容夹到视口那么高（那是
  // 它的 AT_MOST 契约），于是「一整列放不下」的内容量出来恰好等于视口——
  // ScrollView 永远不溢出、滚动条永远不出现。0 是本项目的「没有上限」记号
  // （见 measure 里 `available.width > 0` 的判断）。
  //
  // 代价是 `height="match"` 的子视图在滚动容器里量成 0：高度由视口决定与
  // 「内容比视口高」本来就是矛盾的，让它 0 比让它等于视口更诚实。
  //
  // 宽度同理——**但只在横向可滚动时**。给视口宽度意味着纵向滚动容器里的
  // 横排内容永远量不出比视口更宽，`contentWidth_` 恒等于视口宽，于是横向
  // 滚动条永远不出现（症状是「写了一个宽得放不下的行，怎么拖都不横移」）。
  // 纵向用的容器不需要这个「无上限」：给它会让 `width="match"` 的子视图
  // 量成内容宽，整列反而铺不满。
  const Size unbounded{horizontalScroll_ ? 0 : roomWidth, 0};

  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Size want = child->measure(unbounded);
    contentHeight_ = std::max(contentHeight_, scale(child->y) + want.height);
    contentWidth_ = std::max(contentWidth_, scale(child->x) + want.width);
  }

  // 视口变小之后原来的偏移可能越界：先夹住，再按最终偏移摆放。
  scroll_ = clampScroll(scroll_);
  scrollX_ = clampScrollX(scrollX_);

  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Size want = child->measure(unbounded);
    const int left = content.left + scale(child->x) - scrollX_;
    const int top = content.top + scale(child->y) - scroll_;
    child->layout(Rect{left, top, left + want.width, top + want.height});
  }
}

Size ScrollView::measureSelf(const Size& available) {
  // 没给可用空间时退回内容尺寸——否则 `wrap` 的 ScrollView 量成 0×0，在
  // 父容器里等于不存在。
  const int room = available.width > 0 ? available.width
                                      : std::max(contentWidth_, scale(minWidth));
  const int depth = available.height > 0 ? available.height
                                         : std::max(contentHeight_, scale(minHeight));
  return Size{room, depth};
}

// ── 滚动条几何 ──
//
// 垂直条贴视口右边，水平条贴视口底边；两条相遇的角落各自让出对方的厚度，
// 否则右下角会叠出一个更深的方块。

int ScrollView::scrollBarReserve() const {
  // ── 恒为 0：滚动条是浮层，叠在内容上 ──
  //
  // 早先它按「内容是否溢出」让出 `margin + width`。那带来两个症状：屏幕右
  // 边缘留出一条空白，而内容刚好溢出时那一下会让末字向左跳一格；一屏几个
  // 列表并排时，每行的可见宽度还取决于别人有没有溢出。
  //
  // 保留这个函数而不是删掉：子类仍可以问「我要不要给滚动条让位」，而答案
  // 现在统一是「不让」。真要让位的场景（比如带固定表头的表格）自己覆写。
  return 0;
}

bool ScrollView::scrollBarVisible() const {
  return scrollBarVisibility_.shown(*this) && isScrollable();
}

bool ScrollView::hScrollBarVisible() const {
  return scrollBarVisibility_.shown(*this) && isScrollableX();
}

Rect ScrollView::scrollBarArea() const {
  // 滚动条贴着控件外沿，内容 padding 只影响排版，固定表头仍需避开。
  Rect area = localRect();
  area.top += viewportTop();
  area.left += viewportLeft();
  return area;
}

Rect ScrollView::vTrackRect() const {
  return scrollBarVTrack(scrollBarArea(), dpi(), scrollStyle_, isScrollableX());
}

Rect ScrollView::hTrackRect() const {
  return scrollBarHTrack(scrollBarArea(), dpi(), scrollStyle_, isScrollable());
}

Rect ScrollView::vThumbRect() const {
  return scrollBarVThumb(vTrackRect(), dpi(), scrollStyle_, vThumbHot_,
                         isScrollable(), viewportHeight(), contentHeight(),
                         maxScroll(), scroll_);
}

Rect ScrollView::hThumbRect() const {
  return scrollBarHThumb(hTrackRect(), dpi(), scrollStyle_, hThumbHot_,
                         isScrollableX(), viewportWidth(), contentWidth(),
                         maxScrollX(), scrollX_);
}

int ScrollView::scrollForVThumb(int thumbTop) const {
  return scrollBarScrollFromV(vTrackRect(), vThumbRect(), maxScroll(),
                              thumbTop);
}

int ScrollView::scrollForHThumb(int thumbLeft) const {
  return scrollBarScrollFromH(hTrackRect(), hThumbRect(), maxScrollX(),
                              thumbLeft);
}

void ScrollView::setScrollBarStyle(const ScrollBarStyle& style) {
  scrollStyle_ = style;
  invalidate();
}

// ── 显示策略 ──

void ScrollView::revealScrollBar() {
  if (!isScrollable() && !isScrollableX()) return;
  scrollBarVisibility_.showFor(*this);
  invalidateSelf();
}

// ── 绘制 ──

void ScrollView::drawOverlay(Canvas& canvas) {
  if (!scrollBarVisible() && !hScrollBarVisible()) return;

  // 只画在视口里：表头之类固定区域不该被滚动条盖住。
  const Rect viewport = scrollBarArea();
  if (viewport.isEmpty()) return;

  // 滑块色走主题：ScrollBarStyle 里那两个默认是 kNoColor（= 用主题），
  // 显式给过才用显式的。深浅两套主题因此各有一对滑块色，同屏不会出现
  // 「浅灰条压在深色底上」。
  const Theme& t = theme();
  const Color thumbColor = scrollStyle_.thumb != kNoColor ? scrollStyle_.thumb : t.scrollThumb;
  const Color thumbHot =
      scrollStyle_.thumbHover != kNoColor ? scrollStyle_.thumbHover : t.scrollThumbHover;
  ScrollBarState state;
  state.vHot = vThumbHot_;
  state.hHot = hThumbHot_;
  state.drag = dragging_ == Bar::kVertical ? 1
              : (dragging_ == Bar::kHorizontal ? 2 : 0);
  scrollBarDraw(canvas, viewport, dpi(), scrollStyle_, state, vThumbRect(),
                hThumbRect(), thumbColor, thumbHot);
}

// ── 命中 ──
//
// 滑块命中区横向放宽 2px：滑块最细只有 6px，严格按矩形判会让人「明明点在
// 条子上却没抓住」。

bool ScrollView::hitVThumb(Point local) const {
  return scrollBarHitThumb(vThumbRect(), dpi(), local, true);
}

bool ScrollView::hitHThumb(Point local) const {
  return scrollBarHitThumb(hThumbRect(), dpi(), local, false);
}

bool ScrollView::hitVTrack(Point local) const {
  const Rect track = vTrackRect();
  return !track.isEmpty() && track.contains(local.x, local.y);
}

bool ScrollView::hitHTrack(Point local) const {
  const Rect track = hTrackRect();
  return !track.isEmpty() && track.contains(local.x, local.y);
}

// ── 交互 ──

bool ScrollView::scrollBarMouseDown(int windowX, int windowY) {
  if (!isScrollable() && !isScrollableX()) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const Point local{windowX - abs.left, windowY - abs.top};

  if (hitVThumb(local)) {
    dragging_ = Bar::kVertical;
    dragGrab_ = local.y - vThumbRect().top;
    cursor = "arrow";
    invalidate();
    return true;
  }
  if (hitHThumb(local)) {
    dragging_ = Bar::kHorizontal;
    dragGrab_ = local.x - hThumbRect().left;
    cursor = "arrow";
    invalidate();
    return true;
  }
  // 点轨道空白：向点击方向翻一页。这是系统滚动条的行为，用户按一下就知道
  // 「这里能整屏跳」。
  if (isScrollable() && hitVTrack(local)) {
    const int page = std::max(1, viewportHeight() - scale(8));
    const Rect thumb = vThumbRect();
    scrollBy(local.y < thumb.top ? -page : page);
    cursor = "arrow";
    return true;
  }
  if (isScrollableX() && hitHTrack(local)) {
    const int page = std::max(1, viewportWidth() - scale(8));
    const Rect thumb = hThumbRect();
    scrollByX(local.x < thumb.left ? -page : page);
    cursor = "arrow";
    return true;
  }
  return false;
}

void ScrollView::scrollBarMouseMove(int windowX, int windowY) {
  const Rect abs = absoluteBounds();
  const Point local{windowX - abs.left, windowY - abs.top};

  if (dragging_ == Bar::kVertical) {
    setScrollOffset(scrollForVThumb(local.y - dragGrab_));
    return;
  }
  if (dragging_ == Bar::kHorizontal) {
    setScrollOffsetX(scrollForHThumb(local.x - dragGrab_));
    return;
  }

  const bool vHot = hovered && hitVThumb(local);
  const bool hHot = hovered && hitHThumb(local);
  if (vHot != vThumbHot_ || hHot != hThumbHot_) {
    vThumbHot_ = vHot;
    hThumbHot_ = hHot;
    invalidate();
  }
}

bool ScrollView::scrollBarMouseUp() {
  if (dragging_ == Bar::kNone) return false;
  dragging_ = Bar::kNone;
  invalidate();
  return true;
}

bool ScrollView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  if (scrollBarMouseDown(windowX, windowY)) return true;
  return View::dispatchMouseDown(windowX, windowY);
}

bool ScrollView::dispatchMouseUp(int windowX, int windowY) {
  const bool wasDragging = scrollBarMouseUp();
  const bool handled = View::dispatchMouseUp(windowX, windowY);
  const Rect abs = absoluteBounds();
  const bool onBar = scrollBarPointerHit(
      scrollBarArea(), dpi(), scrollStyle_, isScrollable(), isScrollableX(),
      Point{windowX - abs.left, windowY - abs.top});
  cursor = onBar ? "arrow" : "";
  return wasDragging || handled;
}

void ScrollView::dispatchMouseMove(int windowX, int windowY) {
  const bool wasHovered = hovered;
  View::dispatchMouseMove(windowX, windowY);
  const Rect abs = absoluteBounds();
  const bool onBar = hovered && scrollBarPointerHit(
      scrollBarArea(), dpi(), scrollStyle_, isScrollable(), isScrollableX(),
      Point{windowX - abs.left, windowY - abs.top});
  const std::string nextCursor =
      (dragging_ != Bar::kNone || onBar) ? "arrow" : "";
  if (cursor != nextCursor) cursor = nextCursor;

  if (wasHovered && !hovered) scrollBarVisibility_.showFor(*this, scrollStyle_.hideDelayMs);
  // 拖动期间即使离开视图，滚动位置仍由捕获的指针控制。
  scrollBarMouseMove(windowX, windowY);
}

void ScrollView::dispatchMouseLeave() {
  if (hovered) scrollBarVisibility_.showFor(*this, scrollStyle_.hideDelayMs);
  View::dispatchMouseLeave();
  const bool changed = vThumbHot_ || hThumbHot_;
  vThumbHot_ = false;
  hThumbHot_ = false;
  if (changed) invalidate();
}

bool ScrollView::dispatchWheel(int windowX, int windowY, int delta) {
  if (delta == 0) return false;
  // 自己不含这个点就直接不接：本函数覆写了 `View::dispatchWheel`，也就绕过
  // 了那里的边界过滤。少了这一句，鼠标停在空白处时照样会滚到某个列表——
  // 三个列表同时动就是这个原因（每个 ScrollView 都「自己不含这个点」却还是
  // 往下滚了）。
  if (!visible) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  // 先让「更深的那个可滚控件」拿：指针停在一个嵌在本容器里的列表上时，滚的
  // 该是那个列表，不是外面这层容器。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchWheel(windowX, windowY, delta)) return true;
  }
  // 一格 120。一格滚 `wheelStep()` 像素：列表按三行算（一行太慢、一屏太快），
  // 普通视图按 60（约一行半文本）。
  //
  // 但按**真实增量**折算而不是只看符号：触控板会把一格拆成几次小增量，只取
  // 符号时每一下都跳 `wheelStep`，手感是「一碰就飞出去」。最小 1px——比 1px
  // 还小的增量按整数算出来是 0，那会让细小的滑动永远滚不动。
  const int magnitude = delta > 0 ? delta : -delta;
  const int step = std::max(1, scale(wheelStep()) * magnitude / 120);
  const int direction = delta > 0 ? -1 : 1;

  // 纵向优先：两个方向都能滚时，滚轮滚那个更常用的方向（Windows 里对
  // 「又有横又有竖」的容器就是这么定的）。
  if (isScrollable()) {
    const int before = scroll_;
    scrollBy(direction * step);
    return scroll_ != before;
  }
  if (isScrollableX()) {
    const int before = scrollX_;
    scrollByX(direction * step);
    return scrollX_ != before;
  }
  return false;
}

bool ScrollView::continuesGestureOutsideWindow() const {
  return dragging_ != Bar::kNone || View::continuesGestureOutsideWindow();
}

void ScrollView::cancelGesture() {
  if (dragging_ == Bar::kNone) return;
  dragging_ = Bar::kNone;
  vThumbHot_ = false;
  hThumbHot_ = false;
  invalidate();
}

// ── 属性 ──

bool ScrollView::setProperty(const std::string& name, const Value& value) {
  if (name == "scroll" || name == "scroll_y") {
    setScrollOffset(static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "scroll_x") {
    setScrollOffsetX(static_cast<int>(value.toInt()));
    return true;
  }
  return View::setProperty(name, value);
}

namespace {

// `Rect` 的脚本形式：[left, top, right, bottom]。空矩形给空列表——脚本判
// 「有没有滚动条」时 `if v.scrollbar:` 就能直接成立。
Value rectValue(const Rect& box) {
  if (box.isEmpty()) return Value();
  Value::List out;
  out.push_back(Value(static_cast<long long>(box.left)));
  out.push_back(Value(static_cast<long long>(box.top)));
  out.push_back(Value(static_cast<long long>(box.right)));
  out.push_back(Value(static_cast<long long>(box.bottom)));
  return Value::list(std::move(out));
}

}  // namespace

Value ScrollView::getProperty(const std::string& name) const {
  if (name == "scroll" || name == "scroll_y") {
    return Value(static_cast<long long>(scroll_));
  }
  if (name == "scroll_x") return Value(static_cast<long long>(scrollX_));
  if (name == "scrollable") return Value(isScrollable());
  if (name == "scrollable_x") return Value(isScrollableX());
  if (name == "scrollbar_visible") return Value(scrollBarVisible());
  // 横向条的显隐。与纵向那条分开：两个方向的溢出是两件独立的事，合成一个
  // 布尔值时「纵向条浮出来了」会让横向的断言假通过。
  if (name == "hscrollbar_visible") return Value(hScrollBarVisible());
  // 滑块的**当前**矩形（本视图局部坐标）。为什么暴露它：脚本层拿不到像素，
  // 而「滚动条到底画在哪、有多长」是唯一能断言的东西。
  if (name == "scrollbar") return rectValue(vThumbRect());
  if (name == "scrollbar_x") return rectValue(hThumbRect());
  if (name == "content_height") return Value(static_cast<long long>(contentHeight()));
  if (name == "content_width") return Value(static_cast<long long>(contentWidth()));
  return View::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
