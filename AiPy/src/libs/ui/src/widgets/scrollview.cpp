// `ScrollView`：一切可滚动视图的基类。滚动位置、滚轮、滚动条都在这里。
//
// 照 AiUI 的 `scroll_view.cpp` 实现：浮层式滚动条、悬停加粗、离开延时隐藏。
// 差别只有一处——AiUI 的 `contentHeight()` 是纯虚，把「往 ScrollView 里塞一棵
// 比视口高的子树」留给使用者自己算；这里给它一个默认实现（量子视图外接矩
// 形），于是 XML 里写 `<ScrollView>` 直接就可滚。
#include "aipy/ui/ui.h"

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
  onScrollChanged();
}

void ScrollView::scrollBy(int delta) { setScrollOffset(scroll_ + delta); }

void ScrollView::setScrollOffsetX(int offset) {
  const int next = clampScrollX(offset);
  if (next == scrollX_) return;
  scrollX_ = next;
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

  // 内容不再溢出时，滚动条不该还挂着。
  if (!isScrollable() && !isScrollableX() && barShown_) setBarShown(false);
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

// 浮层式：`barShown_` 只由「指针进了本控件」置真，指针离开立刻置假。
// 为什么不按内容是否溢出就画：一屏几个列表并列时，每条都挂一根竖条会让画面
// 很吵，而用户的诉求恰恰是「鼠标进来才显示、出去就隐藏」。
bool ScrollView::scrollBarVisible() const {
  return isScrollable() && barShown_;
}
bool ScrollView::hScrollBarVisible() const { return isScrollableX() && barShown_; }

Rect ScrollView::vTrackRect() const {
  const Rect area = viewportRect();
  const int margin = scale(scrollStyle_.margin);
  const int bar = scale(scrollStyle_.width);
  const int bottom =
      area.bottom - (isScrollableX() ? scale(scrollStyle_.width + scrollStyle_.margin) : 0);
  if (bar <= 0) return Rect{};
  return Rect{area.right - margin - bar, area.top, area.right - margin, bottom};
}

Rect ScrollView::hTrackRect() const {
  const Rect area = viewportRect();
  const int margin = scale(scrollStyle_.margin);
  const int bar = scale(scrollStyle_.width);
  const int right =
      area.right - (isScrollable() ? scale(scrollStyle_.width + scrollStyle_.margin) : 0);
  if (bar <= 0) return Rect{};
  return Rect{area.left, area.bottom - margin - bar, right, area.bottom - margin};
}

Rect ScrollView::vThumbRect() const {
  const Rect track = vTrackRect();
  if (!isScrollable() || track.isEmpty()) return Rect{};
  const int thickness =
      scale(vThumbHot_ ? scrollStyle_.hotThumbWidth : scrollStyle_.thumbWidth);
  const int centerX = track.left + track.width() / 2;
  const int left = centerX - thickness / 2;
  const int length =
      std::max(scale(scrollStyle_.minThumbLength),
               track.height() * viewportHeight() / std::max(1, contentHeight()));
  const int travel = std::max(0, track.height() - length);
  const int maxPos = maxScroll();
  const int offset = maxPos > 0 ? travel * scroll_ / maxPos : 0;
  return Rect{left, track.top + offset, left + thickness, track.top + offset + length};
}

Rect ScrollView::hThumbRect() const {
  const Rect track = hTrackRect();
  if (!isScrollableX() || track.isEmpty()) return Rect{};
  const int thickness =
      scale(hThumbHot_ ? scrollStyle_.hotThumbWidth : scrollStyle_.thumbWidth);
  const int centerY = track.top + track.height() / 2;
  const int top = centerY - thickness / 2;
  const int length =
      std::max(scale(scrollStyle_.minThumbLength),
               track.width() * viewportWidth() / std::max(1, contentWidth()));
  const int travel = std::max(0, track.width() - length);
  const int maxPos = maxScrollX();
  const int offset = maxPos > 0 ? travel * scrollX_ / maxPos : 0;
  return Rect{track.left + offset, top, track.left + offset + length, top + thickness};
}

int ScrollView::scrollForVThumb(int thumbTop) const {
  const Rect track = vTrackRect();
  const Rect thumb = vThumbRect();
  const int travel = track.height() - thumb.height();
  if (travel <= 0) return 0;
  const int maxPos = maxScroll();
  const int relative = thumbTop - track.top;
  return std::max(0, std::min(maxPos, relative * maxPos / travel));
}

int ScrollView::scrollForHThumb(int thumbLeft) const {
  const Rect track = hTrackRect();
  const Rect thumb = hThumbRect();
  const int travel = track.width() - thumb.width();
  if (travel <= 0) return 0;
  const int maxPos = maxScrollX();
  const int relative = thumbLeft - track.left;
  return std::max(0, std::min(maxPos, relative * maxPos / travel));
}

void ScrollView::setScrollBarStyle(const ScrollBarStyle& style) {
  scrollStyle_ = style;
  invalidate();
}

// ── 显示策略 ──

void ScrollView::setBarShown(bool shown) {
  if (barShown_ == shown) return;
  barShown_ = shown;
  // 滚动条是浮层，不占布局：显隐只影响绘制。
  invalidate();
}

void ScrollView::revealScrollBar() {
  if (!isScrollable() && !isScrollableX()) return;
  setBarShown(true);
}

void ScrollView::scheduleBarHide() {
  // 正在拖拽时不能收：指针为了拖到某个位置，常常会滑出控件甚至滑出窗口，
  // 而那时条子必须一直跟着画。拖拽的终点是松手，不是指针位置。
  if (dragging_ != Bar::kNone) return;
  // `hideDelayMs <= 0`（默认）就是「指针一离开立刻收起来」。
  //
  // 不保留「延时消失」的默认值：用户要的是「鼠标移出时隐藏」，而 3 秒的
  // 宽限期在画面上表现为「鼠标已经移到别的控件上了，旁边的条子还挂着」——
  // 三条并列时尤其明显。
  if (scrollStyle_.hideDelayMs <= 0) {
    setBarShown(false);
    return;
  }
  Window* host = window();
  if (host == nullptr) {
    // 没有窗口就没有定时器。此时隐藏是安全的：下次指针进来会重新露出。
    setBarShown(false);
    return;
  }
  const unsigned generation = ++hideGeneration_;
  // 抓 weak_ptr 而不是 this：定时器可能在这个视图被销毁之后才醒来。
  // `Window::after` 没有「取消」入口，所以延时回调自己确认对象还活着。
  std::weak_ptr<View> guard = weak_from_this();
  host->after(scrollStyle_.hideDelayMs, [guard, generation](const Value&) {
    std::shared_ptr<View> view = guard.lock();
    if (!view) return;
    static_cast<ScrollView*>(view.get())->hideBarIfIdle(generation);
  });
}

void ScrollView::hideBarIfIdle(unsigned generation) {
  // 序号已经过了 = 这是更早排下的那一次，期间指针又离开过一次。
  if (generation != hideGeneration_) return;
  if (hovered) return;              // 指针又回来了，继续显示
  if (dragging_ != Bar::kNone) return;  // 正在拖，别把条子抽走
  setBarShown(false);
}

// ── 绘制 ──

void ScrollView::drawOverlay(Canvas& canvas) {
  if (!scrollBarVisible() && !hScrollBarVisible()) return;

  // 只画在视口里：表头之类固定区域不该被滚动条盖住。
  const Rect viewport = viewportRect().intersect(localRect());
  if (viewport.isEmpty()) return;

  // 滑块色走主题：ScrollBarStyle 里那两个默认是 kNoColor（= 用主题），
  // 显式给过才用显式的。深浅两套主题因此各有一对滑块色，同屏不会出现
  // 「浅灰条压在深色底上」。
  const Theme& t = theme();
  const Color thumbColor = scrollStyle_.thumb != kNoColor ? scrollStyle_.thumb : t.scrollThumb;
  const Color thumbHot =
      scrollStyle_.thumbHover != kNoColor ? scrollStyle_.thumbHover : t.scrollThumbHover;

  canvas.pushClip(viewport);

  if (scrollBarVisible()) {
    const Rect track = vTrackRect();
    if (scrollStyle_.track != kNoColor) {
      canvas.fillRoundRect(track,
                           scrollStyle_.rounded ? capRadius(scale(scrollStyle_.width)) : 0,
                           scrollStyle_.track);
    }
    const Rect thumb = vThumbRect();
    if (!thumb.isEmpty()) {
      const int thickness =
          scale(vThumbHot_ ? scrollStyle_.hotThumbWidth : scrollStyle_.thumbWidth);
      const bool hot = vThumbHot_ || dragging_ == Bar::kVertical;
      canvas.fillRoundRect(thumb, scrollStyle_.rounded ? capRadius(thickness) : 0,
                           hot ? thumbHot : thumbColor);
    }
  }

  if (hScrollBarVisible()) {
    const Rect track = hTrackRect();
    if (scrollStyle_.track != kNoColor) {
      canvas.fillRoundRect(track,
                           scrollStyle_.rounded ? capRadius(scale(scrollStyle_.width)) : 0,
                           scrollStyle_.track);
    }
    const Rect thumb = hThumbRect();
    if (!thumb.isEmpty()) {
      const int thickness =
          scale(hThumbHot_ ? scrollStyle_.hotThumbWidth : scrollStyle_.thumbWidth);
      const bool hot = hThumbHot_ || dragging_ == Bar::kHorizontal;
      canvas.fillRoundRect(thumb, scrollStyle_.rounded ? capRadius(thickness) : 0,
                           hot ? thumbHot : thumbColor);
    }
  }

  canvas.popClip();
}

// ── 命中 ──
//
// 滑块命中区横向放宽 2px：滑块最细只有 6px，严格按矩形判会让人「明明点在
// 条子上却没抓住」。

bool ScrollView::hitVThumb(Point local) const {
  const Rect thumb = vThumbRect();
  return !thumb.isEmpty() && thumb.inflated(scale(2), 0).contains(local.x, local.y);
}

bool ScrollView::hitHThumb(Point local) const {
  const Rect thumb = hThumbRect();
  return !thumb.isEmpty() && thumb.inflated(0, scale(2)).contains(local.x, local.y);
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
  if (!barShown_ && !isScrollable() && !isScrollableX()) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const Point local{windowX - abs.left, windowY - abs.top};

  if (hitVThumb(local)) {
    dragging_ = Bar::kVertical;
    dragGrab_ = local.y - vThumbRect().top;
    revealScrollBar();
    invalidate();
    return true;
  }
  if (hitHThumb(local)) {
    dragging_ = Bar::kHorizontal;
    dragGrab_ = local.x - hThumbRect().left;
    revealScrollBar();
    invalidate();
    return true;
  }
  // 点轨道空白：向点击方向翻一页。这是系统滚动条的行为，用户按一下就知道
  // 「这里能整屏跳」。
  if (isScrollable() && hitVTrack(local)) {
    const int page = std::max(1, viewportHeight() - scale(8));
    const Rect thumb = vThumbRect();
    scrollBy(local.y < thumb.top ? -page : page);
    revealScrollBar();
    return true;
  }
  if (isScrollableX() && hitHTrack(local)) {
    const int page = std::max(1, viewportWidth() - scale(8));
    const Rect thumb = hThumbRect();
    scrollByX(local.x < thumb.left ? -page : page);
    revealScrollBar();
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

  const bool vHot = hitVThumb(local);
  const bool hHot = hitHThumb(local);
  if (vHot != vThumbHot_ || hHot != hThumbHot_) {
    vThumbHot_ = vHot;
    hThumbHot_ = hHot;
    invalidate();
  }
}

bool ScrollView::scrollBarMouseUp() {
  if (dragging_ == Bar::kNone) return false;
  dragging_ = Bar::kNone;
  // 松手后重新开始隐藏倒计时（拖的时候是「正在用」，不该被抽走）。
  if (!hovered) scheduleBarHide();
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
  return wasDragging || handled;
}

void ScrollView::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  const Rect abs = absoluteBounds();
  const bool inside = abs.contains(windowX, windowY);

  // ── 拖拽优先：指针出了控件也继续拖 ──
  //
  // 抓住滑块之后，指针往列表外面移动是常态（谁也不会严格沿着那条 6px 宽
  // 的条子拖动）。早先这里要求 pointer 在控件内才处理，于是「拖出列表边界
  // 的那一刻拖拽就断了」——用户看到的是「拖着拖着就不动了」。
  //
  // 也不能要求指针还在窗口里：`SetCapture` 期间窗口外面照样能收到移动。
  // 松手才是终点（`scrollBarMouseUp`）。
  if (dragging_ != Bar::kNone) {
    scrollBarMouseMove(windowX, windowY);
    return;
  }

  if (inside) {
    // 指针在视图里就保持显示。倒计时只由「离开」启动——每次移动都重排一个
    // 定时器，等于每帧问系统要一个新定时器。
    if (!barShown_) revealScrollBar();
  } else if (barShown_) {
    // ── 指针离开了本控件：收起 ──
    //
    // 不能只在 `dispatchMouseLeave` 里收：那条只在「指针离开整个窗口」时由
    // 平台层调用。指针从列表移到旁边的按钮上时，走的是普通 `dispatchMouseMove`
    // ——`View` 那边只清 `hovered` 并调 `onMouseLeave`，不会调
    // `dispatchMouseLeave`。早先因此条子会一直挂着，直到指针出了窗口。
    scheduleBarHide();
  }
  scrollBarMouseMove(windowX, windowY);
}

void ScrollView::dispatchMouseLeave() {
  View::dispatchMouseLeave();
  const bool changed = vThumbHot_ || hThumbHot_;
  vThumbHot_ = false;
  hThumbHot_ = false;
  if (changed) invalidate();
  scheduleBarHide();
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
  //
  // ── 这里只「露出」，不能跟着排一次隐藏 ──
  //
  // 滚轮事件本身就说明指针在这块里，收拾条子该等指针真的移出去。早先这里
  // 是 `revealScrollBar()` + `scheduleBarHide()` 连写，在「移出即收起」之后
  // 等于每滚一格都先显示再立刻隐藏——用户看到的就是滚动时条子一直闪。
  if (isScrollable()) {
    const int before = scroll_;
    scrollBy(direction * step);
    revealScrollBar();
    return scroll_ != before;
  }
  if (isScrollableX()) {
    const int before = scrollX_;
    scrollByX(direction * step);
    revealScrollBar();
    return scrollX_ != before;
  }
  return false;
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
