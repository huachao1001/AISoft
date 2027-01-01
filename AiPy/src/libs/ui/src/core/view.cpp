// 基类 `View`：树、几何、布局、命中、绘制顺序、事件分发、主题、属性。
//
// ── 布局约定 ──
//
// 脚本写的是 96 DPI 设计值，这里一律换算成物理像素。换算只在 `scale()` 一处
// （乘 dpi/96），子树内部都用物理像素——每个控件各乘一次会累积取整误差，
// 150% 屏上几层嵌套就错开几个像素。
//
// 三种尺寸取值（字段里仍是设计值）：
//   >= 0        固定尺寸
//   kWrapSize   按内容（measureSelf 的结果）
//   kMatchSize  撑满父容器
//
// ── 为什么不做脏区优化 ──
//
// AiUI 有完整的脏区（invalidateRect + 局部重绘）。这里刻意没有：一个
// 900x620 的窗口整帧重画在 GDI+ 上是零点几毫秒，而脏区一旦写错，症状是
// 「某个角落停在旧画面上」——那种 bug 只在特定悬停路径上出现，极难复现。
//
// 取舍是明确的：**先要正确，再谈优化**。
//
// ── 这个文件里有什么、没有什么 ──
//
// 有：`View` / `GroupView` 的语义，以及属性的通用读写（`setProperty` /
// `getProperty` 的大 switch）。
// 没有：具体控件。`Label` / `Button` / `Input` 各在自己的文件里，其余控件在
// `src/widgets/`。一个类定义在一个编译单元里，于是「Button 在哪」只有一个答案。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>
#include <memory>

namespace aipy {
namespace ui {

namespace {

// 事件参数：二元列表 [x, y]。为什么不是字典——将来加字段时列表只是变长
// （老的 ev[0] 照样成立），而字典的键名一旦定下就成了接口承诺。
//
// 只有事件分发用它们（这个文件），所以放在匿名命名空间里。
Value pointEvent(int windowX, int windowY) {
  Value::List point;
  point.push_back(Value(static_cast<long long>(windowX)));
  point.push_back(Value(static_cast<long long>(windowY)));
  return Value::list(std::move(point));
}

Value textEvent(const std::string& text) {
  Value::List arg;
  arg.push_back(Value(text));
  return Value::list(std::move(arg));
}

}  // namespace

// ── Hit 的脚本侧名字 ──
//
// 与 `Hit` 一一对应，不多不少：脚本写 `if win.hit_test(x, y) == "caption"`
// 时，这里出现一个拼错就是「条件永远不成立」，而那种 bug 看起来像布局坏了。
const char* hitName(Hit hit) {
  switch (hit) {
    case Hit::kClient: return "client";
    case Hit::kCaption: return "caption";
    case Hit::kLeft: return "left";
    case Hit::kRight: return "right";
    case Hit::kTop: return "top";
    case Hit::kBottom: return "bottom";
    case Hit::kTopLeft: return "top-left";
    case Hit::kTopRight: return "top-right";
    case Hit::kBottomLeft: return "bottom-left";
    case Hit::kBottomRight: return "bottom-right";
    case Hit::kMaximizeButton: return "maximize";
  }
  return "client";
}

// ── 生命周期 ──

View::View() = default;
View::~View() = default;

ViewPtr View::self() {
  // enable_shared_from_this 在「还没被 shared_ptr 接管」时 weak_from_this
  // 返回空。返回空而不是抛异常：在 add 之前调 find / hitTest 属于调用方用错
  // 了，不该炸掉整个进程。
  return weak_from_this().lock();
}

// ── 树 ──

void View::add(const ViewPtr& child) {
  if (!child || child.get() == this) return;
  // 同一个子视图加两次会让它被画两遍、命中两遍，而移除时只摘掉一个。
  if (std::find(children_.begin(), children_.end(), child) != children_.end()) {
    return;
  }
  // 从旧父摘掉：否则两棵树都指向它，父指针只能记住一个，另一棵树排布时
  // 拿到的绝对坐标是错的。
  if (child->parent_ != nullptr && child->parent_ != this) {
    View* old = child->parent_;
    auto& siblings = old->children_;
    siblings.erase(std::remove(siblings.begin(), siblings.end(), child),
                   siblings.end());
    old->requestLayout();
  }
  child->parent_ = this;
  children_.push_back(child);
  if (window_ != nullptr) child->attachTree(window_);
  requestLayout();
}

bool View::remove(const ViewPtr& child) {
  if (!child) return false;
  auto it = std::find(children_.begin(), children_.end(), child);
  if (it == children_.end()) return false;
  children_.erase(it);
  child->detachTree();
  child->parent_ = nullptr;
  requestLayout();
  return true;
}

void View::clearChildren() {
  for (const ViewPtr& child : children_) {
    child->detachTree();
    child->parent_ = nullptr;
  }
  children_.clear();
  requestLayout();
}

ViewPtr View::find(const std::string& wanted) const {
  if (wanted.empty()) return ViewPtr();
  if (id == wanted) return const_cast<View*>(this)->self();
  for (const ViewPtr& child : children_) {
    ViewPtr hit = child->find(wanted);
    if (hit) return hit;
  }
  return ViewPtr();
}

void View::attach(Window* window) { attachTree(window); }
void View::detach() { detachTree(); }

void View::attachTree(Window* window) {
  window_ = window;
  for (const ViewPtr& child : children_) child->attachTree(window);
}

void View::detachTree() {
  window_ = nullptr;
  for (const ViewPtr& child : children_) child->detachTree();
}

// ── 几何 ──

Rect View::absoluteBounds() const {
  Rect out = bounds_;
  for (const View* up = parent_; up != nullptr; up = up->parent_) {
    out = out.moved(up->bounds_.left, up->bounds_.top);
  }
  return out;
}

int View::dpi() const { return window_ != nullptr ? window_->dpi() : 96; }

int View::scale(int designValue) const {
  return static_cast<int>(static_cast<long long>(designValue) * dpi() / 96);
}

Rect View::contentRect() const {
  Rect out = localRect().inset(scale(paddingLeft), scale(paddingTop),
                               scale(paddingRight), scale(paddingBottom));
  // padding 比自身还大时右下会翻到左上之外。夹回空矩形：空矩形什么都不画，
  // 而负数宽高会让所有 width() 计算都变成负的。
  if (out.right < out.left) out.right = out.left;
  if (out.bottom < out.top) out.bottom = out.top;
  return out;
}

Size View::contentSize(const Size& available) const {
  const int horizontal = scale(paddingLeft) + scale(paddingRight);
  const int vertical = scale(paddingTop) + scale(paddingBottom);
  return Size{std::max(0, available.width - horizontal),
              std::max(0, available.height - vertical)};
}

void View::requestLayout() {
  // ── 必须让窗口**真的重排**，不能只 invalidate ──
  //
  // `invalidate()` 只挂一个待重画区；真正的排版发生在 `Window::layoutIfNeeded`
  // 里，而它看的是 `impl_->dirty`。这个标记只有 `Window::requestLayout()` 会
  // 置上。所以这里单调 `invalidate()` 的结果是「重画了一遍，但树还是旧几何」
  // ——新加进来的子视图带着默认的 (0,0) 被画出来，看起来就是「加进来的东西
  // 不见了」。
  //
  // 实测症状：点侧栏另一张缩略图 → `refresh_thumbs` 先 remove 全部再重建 →
  // 卡片停在旧位置、侧栏那片成了空白；滚动一下侧栏才恢复，因为
  // `ScrollView::onScrollChanged` 走的是 `Window::requestLayout`（那条路把
  // dirty 置了）。
  //
  // 代价：每次 `requestLayout` 会让下一帧重排整棵树。这条路径只在「结构变了」
  // （增删子视图、改尺寸/内边距）时走，不是每帧——动画每帧走的是
  // `invalidateSelf`。
  if (window_ != nullptr) {
    window_->requestLayout();
    return;
  }
  invalidate();
}

void View::invalidate() {
  if (window_ != nullptr) window_->invalidate();
}

void View::invalidateSelf(const Rect& margin) {
  if (window_ == nullptr) return;
  Rect area = absoluteBounds();
  if (!margin.isEmpty()) {
    area = Rect{area.left + margin.left, area.top + margin.top,
                area.right + margin.right, area.bottom + margin.bottom};
  }
  window_->invalidateRect(area);
}

// ── 主题 ──

void View::setTheme(const Theme* theme) {
  if (theme_ == theme) return;
  theme_ = theme;
  // 换配色只影响绘制，不涉及尺寸。
  invalidate();
}

bool View::setThemeName(const std::string& name) {
  const Theme* found = themeByName(name);
  if (found == nullptr) return false;
  setTheme(found);
  return true;
}

const Theme& View::theme() const {
  for (const View* up = this; up != nullptr; up = up->parent_) {
    if (up->theme_ != nullptr) return *up->theme_;
  }
  return defaultTheme();
}

Color View::resolvedBackground() const {
  for (const View* up = this; up != nullptr; up = up->parent_) {
    if (up->background != kNoColor) return up->background;
    if (up->backgroundRole != nullptr) return theme().*up->backgroundRole;
  }
  return theme().body;
}

// ── 布局 ──

Size View::measure(const Size& available) {
  // 内容尺寸先算：measureSelf 不知道 padding，也不该知道。
  const Size inner = measureSelf(contentSize(available));

  Size out;
  out.width = inner.width + scale(paddingLeft) + scale(paddingRight);
  out.height = inner.height + scale(paddingTop) + scale(paddingBottom);

  if (width >= 0) {
    out.width = scale(width);
  } else if (width == kMatchSize) {
    // `available` 为 0 是「这一轴没有上限」的记号（`ScrollView` 量内容时
    // 就给 0，见那里的注释）。此时 `match` 不能取 0——那会把一整列塌成
    // 零宽，症状是「滚动容器里的内容一行都看不见」。
    //
    // 退回 `measureSelf` 算出来的自然宽度：内容有多宽就多宽。横向本来
    // 就不该被视口夹住，那正是「横向可滚动」的意思。
    out.width = available.width > 0 ? available.width
                                    : std::max(inner.width, out.width);
  }
  if (height >= 0) {
    out.height = scale(height);
  } else if (height == kMatchSize) {
    out.height = available.height > 0 ? available.height
                                      : std::max(inner.height, out.height);
  }

  // 最小尺寸最后夹：它比 match 更强（`width = "match"` + `min_width = 400`
  // 在一个 300 宽的父里应该得到 400，而不是被 match 压回 300）。
  out.width = std::max(out.width, scale(minWidth));
  out.height = std::max(out.height, scale(minHeight));

  measured_ = out;
  return out;
}

void View::layout(const Rect& rect) {
  bounds_ = rect;
  layoutChildren(contentRect());
}

void View::layoutChildren(const Rect& content) {
  // Frame 语义：子视图按自己的 x/y 摆放，尺寸由 measure 决定。没设 x/y 的
  // 默认落在左上角——所以「一个 View 套一个 View」就是铺满（子视图的
  // width/height 用 match 时）。
  //
  // ── `align` 在这一层也必须生效 ──
  //
  // XML 里的 `<FrameLayout>` 映射到的就是 `View`（见 layoutc 的词汇表），
  // 而 `align` 是基类的属性。早先这里不看它，症状是「FrameLayout 卡片写了
  // `align="center"` 却贴在左上角」——而同一个属性在 `LinearLayout` 里是
  // 生效的，于是同一种写法有两种结果，排查时很容易怀疑是属性名拼错。
  //
  // 只在**没设 x/y** 时应用：显式坐标是「我就要放在这里」，比对齐意愿更具体。
  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Size want = child->measure(Size{content.width(), content.height()});
    int left = content.left + scale(child->x);
    int top = content.top + scale(child->y);
    if (!child->hasPosition) {
      const int spareX = content.width() - want.width;
      const int spareY = content.height() - want.height;
      if (crossAlign == Align::kCenter) {
        left = content.left + spareX / 2;
        top = content.top + spareY / 2;
      } else if (crossAlign == Align::kEnd) {
        left = content.left + spareX;
        top = content.top + spareY;
      }
    }
    child->layout(Rect{left, top, left + want.width, top + want.height});
  }
}

// ── 绘制 ──

void View::draw(Canvas& canvas) {
  if (!visible) return;
  const Rect all = localRect();
  if (all.isEmpty()) return;

  // ── 脏区外整棵子树跳过 ──
  //
  // 窗口层已经把绘制裁在脏区里（`Window::paintInto` 的 pushClip），但那是
  // 后端层面的事：每一个视图仍然会被遍历、仍然会 `pushClip`/`fillRect`，
  // 只是画出来的东西被裁掉。看图滚轮每帧只动图片那一块，而侧栏十几个控件
  // 每次都走一遍完整路径——实测一帧 18ms，其中一多半在这里。
  //
  // 为什么在这里判而不是在 Window 里：只有 View 知道自己的绝对矩形，也只有
  // View 知道「这一层要不要画」。判定放在这里，整棵子树连遍历都省掉。
  if (window_ != nullptr && window_->hasClippedDraw()) {
    if (absoluteBounds().intersect(window_->clipDrawArea()).isEmpty()) {
      return;
    }
  }

  // 画之前先把「跟窗口状态绑定的外观」同步一次。
  //
  // 为什么在绘制时同步，而不是在点击时切图标：能改窗口最大化状态的不止
  // 鼠标点那个按钮——双击标题栏、拖到屏幕顶端、Win+↑ 每一条都会改它，
  // 而按钮必须跟着变，否则图标会与窗口真实状态矛盾。绘制时读一次是唯一
  // 覆盖全部入口的位置，代价只是一次 IsZoomed。
  syncWindowState();

  // ── 裁剪：内容是「自己的范围」，边框画在裁剪之外 ──
  //
  // 早先这里是「画完子树再描边、不裁剪自身」，于是两个方向的错位同时存在：
  //   · 子视图可以画出自己的 bounds，盖到兄弟视图上；
  //   · 描边被父容器裁在子视图矩形内，1px 线只剩内侧一半。
  // 两者叠起来就是「边界的线条有截掉的地方」。
  //
  // 圆角容器必须用圆角裁剪：子视图铺满宽度时，方角会在圆角处露出来。
  const int radius = scale(borderRadius);
  if (radius > 0) {
    canvas.pushClipRound(all, radius);
  } else {
    canvas.pushClip(all);
  }

  if (background != kNoColor || backgroundRole != nullptr) {
    const Color fill = background != kNoColor ? background : theme().*backgroundRole;
    if (borderRadius > 0) {
      canvas.fillRoundRect(all, radius, fill);
    } else {
      canvas.fillRect(all, fill);
    }
  }

  // 自定义绘制的落点：脚本拿到 Painter 后自己画。坐标是**本视图局部坐标**，
  // 所以 `p.fill_rect(0, 0, w, h)` 就是「铺满自己」。
  //
  // Painter 用 shared_ptr 而不是栈对象：包装成脚本对象后，脚本可能把它存进
  // 全局变量。`retire()` 之后它的方法全部变成空操作，下次重画用的是新画布。
  if (onPaint) {
    auto painter = std::make_shared<Painter>(canvas, all, dpi());
    Value boxed = wrapPainter(painter);
    onPaint(boxed);
    painter->retire();
  }

  drawSelf(canvas);
  drawChildren(canvas);
  canvas.popClip();

  // ── 边框在裁剪之后画 ──
  //
  // 描边本身已内收半个线宽（见 Canvas::strokeRoundRect），所以整条线落在
  // 界内；放在裁剪外只是为了让圆角不被自己那一层裁剪咬掉外沿。
  const Color stroke = effectiveBorderColor();
  if (borderWidth > 0 && stroke != kNoColor) {
    canvas.strokeRoundRect(all, radius, std::max(1, scale(borderWidth)), stroke);
  }
  // 浮层仍裁到自己范围里：溢出到兄弟视图上比被裁掉更难查。
  canvas.pushClip(all);
  drawOverlay(canvas);
  canvas.popClip();
}

void View::drawChildren(Canvas& canvas) {
  const Rect all = localRect();
  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Rect childRect = child->bounds();
    // 完全在自己外面的不画：省掉无谓的绘制调用。
    if (childRect.right <= 0 || childRect.bottom <= 0) continue;
    if (childRect.left >= all.width() || childRect.top >= all.height()) continue;

    // 只平移到子视图原点，**不再按子视图矩形裁剪**：子视图自己在 `draw`
    // 里裁到自身范围，而画在外面的东西（阴影、下拉浮层）不该被父容器提前
    // 切掉。父容器只负责把自己裁到 `all`（见 `draw`）。
    canvas.translate(childRect.left, childRect.top);
    child->draw(canvas);
    canvas.translate(-childRect.left, -childRect.top);
  }
}

void View::drawSelf(Canvas& canvas) {
  // 基类只做一件「有 on_paint 就交出去」的事；文本交给叶子控件。
  (void)canvas;
}

void View::drawOverlay(Canvas& canvas) { (void)canvas; }

Size View::measureSelf(const Size& available) { return available; }

// ── 命中 ──

ViewPtr View::hitTest(int windowX, int windowY) {
  if (!visible) return ViewPtr();
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return ViewPtr();

  // 后加的画在上面，命中也要从后往前。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    const ViewPtr& child = *it;
    if (!child->visible) continue;
    ViewPtr deeper = child->hitTest(windowX, windowY);
    if (deeper) return deeper;
  }
  return self();
}

Hit View::resolveHit(int windowX, int windowY) const {
  // ── 属性驱动行为的落点 ──
  //
  // 从最深的一层往上找：第一个「声明了系统行为」的视图说了算。
  //
  // 为什么是这个方向：标题栏容器上有 dragable，里面又有按钮（按钮自己声明
  // role）。鼠标在按钮上时应该算按钮，在空白处才算标题栏——所以必须先问深的。
  // 反过来会让整个标题栏吃掉按钮的点击，按钮就永远点不动。
  //
  // 这里不看「控件类型」：任何一个 View 只要 role == "maximize" 就是最大化
  // 按钮。这就是「常规化」的具体含义——系统行为不再与类绑定。
  if (!visible) return Hit::kClient;
  if (!absoluteBounds().contains(windowX, windowY)) return Hit::kClient;

  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    const ViewPtr& child = *it;
    if (!child->visible) continue;
    const Hit deeper = child->resolveHit(windowX, windowY);
    if (deeper != Hit::kClient) return deeper;
  }

  // resize 优先于 dragable：边缘缩放带常常落在标题栏内侧，而用户抓边缘时期望
  // 的是缩放，不是拖动整个窗口。
  if (!resize.empty()) {
    // ── 缩放触发带：贴着声明那条边的一条 ──
    //
    // 默认全 0 = 整个视图都算（旧语义：一块 `resize="left"` 的 8px 竖条整条
    // 都能缩放）。给了值之后，只有**贴着声明那条边**的这么多像素算缩放，其余
    // 部分照常走 dragable / 控件本身。
    //
    // 为什么需要粒度而不是「一条边一个开关」：顶部标题栏是同一个容器，用户
    // 既要能拖窗口、又要能抓上边缘缩放。整条边都算缩放，标题栏就没得拖；
    // 整条边都不算，又抓不到上边缘（用户报的正是这个）。一条 8px 的带正好
    // 是系统标题栏边框的宽度。
    const Rect box = absoluteBounds();
    const auto withinLeft = [&] {
      return resizePaddingLeft <= 0 || windowX < box.left + scale(resizePaddingLeft);
    };
    const auto withinRight = [&] {
      return resizePaddingRight <= 0 || windowX >= box.right - scale(resizePaddingRight);
    };
    const auto withinTop = [&] {
      return resizePaddingTop <= 0 || windowY < box.top + scale(resizePaddingTop);
    };
    const auto withinBottom = [&] {
      return resizePaddingBottom <= 0 ||
             windowY >= box.bottom - scale(resizePaddingBottom);
    };

    if (resize == "left") {
      if (withinLeft()) return Hit::kLeft;
    } else if (resize == "right") {
      if (withinRight()) return Hit::kRight;
    } else if (resize == "top") {
      if (withinTop()) return Hit::kTop;
    } else if (resize == "bottom") {
      if (withinBottom()) return Hit::kBottom;
    } else if (resize == "top-left") {
      if (withinTop() && withinLeft()) return Hit::kTopLeft;
    } else if (resize == "top-right") {
      if (withinTop() && withinRight()) return Hit::kTopRight;
    } else if (resize == "bottom-left") {
      if (withinBottom() && withinLeft()) return Hit::kBottomLeft;
    } else if (resize == "bottom-right") {
      if (withinBottom() && withinRight()) return Hit::kBottomRight;
    }
  }
  if (dragable) return Hit::kCaption;
  if (role == "maximize") return Hit::kMaximizeButton;
  return Hit::kClient;
}

// 同一层里（某个最上层子视图的整棵子树）有没有要交互的视图。只看子树，
// 不跨到下层兄弟——下层全窗口点击层不能否决上层 dragable 区域。
bool View::wantsPointerInLayer(int windowX, int windowY) {
  if (!visible) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  if (enabled && (onClick || onMouseDown || onMouseUp || takesFocus() ||
                  takesPress())) {
    return true;
  }
  // close / minimize 需要客户区点击才能被执行（maximize 交给系统，因为只有
  // 那样才有贴靠浮层）。
  if (enabled && (role == "close" || role == "minimize")) return true;
  for (const ViewPtr& child : children_) {
    if (child->wantsPointerInLayer(windowX, windowY)) return true;
  }
  return false;
}

bool View::wantsPointer(int windowX, int windowY) {
  // 只看「这一点上有没有要交互的视图」。最上层覆盖这个点的子视图及其子树
  // 说了算；下层兄弟（通常是整窗自绘表面）即使有 on_click，也不能把压在上面
  // 的标题栏/侧栏 dragable 区域变成 HTCLIENT。
  if (!visible) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    const ViewPtr& child = *it;
    if (!child->visible) continue;
    if (!child->absoluteBounds().contains(windowX, windowY)) continue;
    return child->wantsPointerInLayer(windowX, windowY);
  }
  if (enabled && (onClick || onMouseDown || onMouseUp || takesFocus() ||
                  takesPress())) {
    return true;
  }
  if (enabled && (role == "close" || role == "minimize")) return true;
  return false;
}

// ── 事件 ──

bool View::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;

  // 深的优先：子视图先拿到。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchMouseDown(windowX, windowY)) return true;
  }

  // 只有「真的会处理这次按下」的视图才记按下态、并吃掉事件。
  //
  // 早先这里无条件 `pressed = true` 却只在自己有 onMouseDown 时返回 true，
  // 于是**不处理点击的容器也留下了按下态**。后果在松开时才显现：
  // `dispatchMouseUp` 见到 `wasPressed && inside` 就返回 true，父容器的循环
  // 因此 break，而它前面的兄弟（也就是 z 序更低的那个）再也收不到松开。
  // 症状很隐蔽——一个不透明的面板盖住列表时，列表点了没反应，但单独放它
  // 又完全正常。
  //
  // 判据走 `takesPress()` 而不是在这里内联条件：按钮的按下态是外观，与
  // 「脚本有没有绑回调」无关（见头里那条注释）。
  if (!takesPress()) return false;

  pressed = true;
  if (onMouseDown) onMouseDown(pointEvent(windowX, windowY));
  return true;
}

bool View::dispatchMouseUp(int windowX, int windowY) {
  if (!visible) return false;
  bool consumed = false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchMouseUp(windowX, windowY)) {
      consumed = true;
      break;
    }
  }

  const bool wasPressed = pressed;
  pressed = false;
  const Rect abs = absoluteBounds();
  const bool inside = abs.contains(windowX, windowY) && enabled;

  // 只让按下的视图和接到子视图冒泡的父级处理松开。否则没按过的分隔条
  // 也会截走事件，排在它前面的编辑器松手后仍在拖选。
  if (onMouseUp && (wasPressed || consumed)) {
    onMouseUp(pointEvent(windowX, windowY));
    consumed = true;
  }

  // 点击 = 按下与松开都在本视图内。只认「按下过」不够：拖出一半再松手不该
  // 触发点击（那是取消）。
  if (wasPressed && inside &&
      acceptsClick(windowX - abs.left, windowY - abs.top)) {
    if (onClick) onClick(pointEvent(windowX, windowY));
    // role 的系统动作放在脚本回调之后：close 会销毁窗口，脚本该先看到这次
    // 点击。maximize 走不到这里——它被平台当作 HTMAXBUTTON 拿走了。
    if (!role.empty() && window_ != nullptr) window_->performRole(role);
    return true;
  }
  return consumed;
}

bool View::dispatchRightClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if (!(*it)->visible) continue;
    if ((*it)->blocksMouse &&
        (*it)->absoluteBounds().contains(windowX, windowY)) {
      (*it)->dispatchRightClick(windowX, windowY);
      return true;
    }
    if ((*it)->dispatchRightClick(windowX, windowY)) return true;
  }
  if (onRightClick) {
    onRightClick(pointEvent(windowX, windowY));
    return true;
  }
  return false;
}

bool View::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if (!(*it)->visible) continue;
    if ((*it)->blocksMouse &&
        (*it)->absoluteBounds().contains(windowX, windowY)) {
      (*it)->dispatchDoubleClick(windowX, windowY);
      return true;
    }
    if ((*it)->dispatchDoubleClick(windowX, windowY)) return true;
  }
  // ── 绑了 on_double_click：交出去，不当成「再点一次」──
  //
  // 顺序必须在 `takesPress()` 那条通用路径之前：绑了双击回调的视图对「双击」
  // 有自己的语义（看图是「适应窗口 ↔ 1:1」），把它降级成单击会让缩放先跳一格
  // 再切，看起来像连续两次误触。
  //
  // 仍然先给 `pressed` 再交出去：回调里可能想立刻进入拖动态，而拖动的前提是
  // 按下已经在场。随后由 `dispatchMouseUp` 收掉，与一次正常点击同形。
  if (onDoubleClick) {
    pressed = true;
    onDoubleClick(pointEvent(windowX, windowY));
    pressed = false;
    return true;
  }
  // ── 没有覆写的控件：双击按「再点一次」处理 ──
  //
  // 窗口类注册了 `CS_DBLCLKS`（双击标题栏最大化要用），于是系统把**第二次
  // 点击**改写成 `WM_LBUTTONDBLCLK`，**不再发 `WM_LBUTTONDOWN`**：
  //
  //     第 1 次: DOWN → UP      正常走一遍
  //     第 2 次: DBLCLK → UP    没有 DOWN，按下逻辑一次都不跑
  //
  // 早先这里只往子视图转发，于是任何「没有覆写 dispatchDoubleClick」的控件
  // 都会**静默丢掉那一次点击**。症状是「点得快就丢点击」——复选框点两下只
  // 切换一次是最典型的一例（用户报的就是它）。`onClick` 绑在 `dispatchMouseUp`
  // 里，而没有 DOWN 就没有 `pressed`，那个判断永远不成立。
  //
  // 修法是把它当成一次完整点击：先给 `pressed`（`dispatchMouseUp` 靠它判
  // 「按下与松开都在本视图内」），再调 `dispatchMouseUp` 走与单击完全相同
  // 的那条路——`onClick`、`role` 的动作、`OptionView` 的切换都自动覆盖，
  // 不需要每个控件各写一份双击语义。
  //
  // 为什么不是「什么都不做」：那等于把用户的第二次点击吞掉。浏览器的行为也
  // 是双击 = 两次点击，而这里能给的最近似语义就是它。
  if (!takesPress()) return false;
  pressed = true;
  dispatchMouseUp(windowX, windowY);
  return true;
}

void View::dispatchMouseMove(int windowX, int windowY) {
  if (!visible) return;

  // 声明 blocks_mouse 的视图（弹出卡片、菜单等）吸收指针移动：命中它时只把
  // 移动交给它自己，不再广播给被遮挡的兄弟，并清掉兄弟残留的悬停态。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    const ViewPtr& child = *it;
    if (!child->visible || !child->blocksMouse) continue;
    if (!child->absoluteBounds().contains(windowX, windowY)) continue;
    for (const ViewPtr& other : children_) {
      if (other != child) other->dispatchMouseLeave();
    }
    if (hovered) {
      hovered = false;
      if (onMouseLeave) onMouseLeave(Value());
      invalidate();
    }
    child->dispatchMouseMove(windowX, windowY);
    return;
  }

  const bool inside = absoluteBounds().contains(windowX, windowY);
  const bool continuing = !inside && continuesGestureOutsideWindow();

  if (inside != hovered) {
    hovered = inside;
    if (!inside && !continuing && onMouseLeave) onMouseLeave(Value());
    // 只声明「我需要重画」。整窗重绘是最终结果（见文件头），但这里不该立刻
    // 画——一次鼠标移动会经过十几个视图，逐层触发绘制会白做十几遍。
    invalidate();
  }
  for (const ViewPtr& child : children_) child->dispatchMouseMove(windowX, windowY);
  if ((inside || continuing) && onMouseMove) {
    onMouseMove(pointEvent(windowX, windowY));
  }
}

bool View::treeHasArmedDrag() const {
  if (hasArmedDrag()) return true;
  for (const ViewPtr& child : children_) {
    if (child->treeHasArmedDrag()) return true;
  }
  return false;
}

bool View::treeContinuesGestureOutsideWindow() const {
  if (continuesGestureOutsideWindow()) return true;
  for (const ViewPtr& child : children_) {
    if (child->treeContinuesGestureOutsideWindow()) return true;
  }
  return false;
}

void View::dispatchMouseLeave() {
  if (hovered) {
    hovered = false;
    if (onMouseLeave) onMouseLeave(Value());
    invalidate();
  }
  for (const ViewPtr& child : children_) child->dispatchMouseLeave();
}

void View::cancelGestures() {
  // 按下态一律清掉：指针已经不在窗口里，那个「按住」不可能再收到松开事件。
  // 不清的话下一次 `dispatchMouseUp` 会把它当成一次有效点击（见按下与松开
  // 都在本视图内才触发 onClick 的那段）。
  if (pressed) {
    pressed = false;
    invalidate();
  }
  cancelGesture();
  for (const ViewPtr& child : children_) child->cancelGestures();
}

void View::clearHover() {
  if (hovered) {
    hovered = false;
    invalidate();
  }
  for (const ViewPtr& child : children_) child->clearHover();
}

bool View::dispatchKey(const std::string& key) {
  // 先给子树：焦点在输入控件上时它先处理，没消费才往上冒泡。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchKey(key)) return true;
  }
  if (!onKey) return false;
  onKey(textEvent(key));
  return true;
}

bool View::dispatchText(const std::string& utf8) {
  // 文本输入只给「真的能收字符」的视图；同样先问子树再问自己。
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchText(utf8)) return true;
  }
  return false;
}

bool View::dispatchWheel(int windowX, int windowY, int delta) {
  // 只给**指针底下那一条链**：先确认自己含这个点，再让子树各自判。送给整棵
  // 树会让「旁边那个列表」也跟着滚——早先就是这样，三个列表同时动，而鼠标
  // 在哪儿都一样。
  //
  // 与按下 / 移动的区别在于这里**不冒泡到兄弟**：`dispatchMouseDown` 会挨个
  // 问子视图是因为捕获期间同一次按下只有一个归属；而滚轮是个纯广播语义，
  // 一个点只该命中一个控件。
  if (!visible) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if (!(*it)->visible) continue;
    if ((*it)->blocksMouse &&
        (*it)->absoluteBounds().contains(windowX, windowY)) {
      (*it)->dispatchWheel(windowX, windowY, delta);
      return true;
    }
    if ((*it)->dispatchWheel(windowX, windowY, delta)) return true;
  }
  // 子视图都不吃时才轮到自己。绑了回调就吃掉这次滚轮——不吃的话窗口会把
  // 它交给 `DefWindowProc`，而那条路是「滚整个窗口」，与我们的缩放叠在一起
  // 会更难解释。
  if (onWheel) {
    if (delta == 0) return true;
    Value::List arg;
    arg.push_back(Value(static_cast<long long>(delta)));
    // 坐标一并给出：锚点缩放要的是「指针下那个像素」，缺了它脚本只能绕中心缩放
    arg.push_back(Value(static_cast<long long>(windowX)));
    arg.push_back(Value(static_cast<long long>(windowY)));
    onWheel(Value::list(std::move(arg)));
    return true;
  }
  return false;
}

void View::clearFocus() {
  focused = false;
  caretVisible = true;
  for (const ViewPtr& child : children_) child->clearFocus();
}

void View::resetCaretBlink() { caretVisible = true; }

bool View::anyCaretBlink() const {
  if (blinksCaret()) return true;
  for (const ViewPtr& child : children_) {
    if (child->anyCaretBlink()) return true;
  }
  return false;
}

void View::toggleCaretBlinkAll() {
  if (blinksCaret()) toggleCaretBlink();
  for (const ViewPtr& child : children_) child->toggleCaretBlinkAll();
}

bool View::acceptsClick(int localX, int localY) const {
  return localRect().contains(localX, localY);
}

bool View::takesPress() const {
  return onMouseDown || onMouseUp || onClick || takesFocus() || !role.empty() ||
         blocksMouse;
}

// 默认什么都不做：`role` 的默认外观只对 Button 有意义（那是一个按钮的
// 长相）。View 上设了 `role` 仍然有用——它照样参与命中测试与
// `performRole`，只是「外观」这件事轮不到一个普通容器去管。
void View::applyRoleDefaults() {}

void View::syncWindowState() {}

// 默认就是 foreground：只有 Button 会按悬停换成另一色。
Color View::effectiveForeground() const { return foreground; }

Color View::effectiveBorderColor() const {
  if (borderColor != kNoColor) return borderColor;
  if (borderRole != nullptr) return theme().*borderRole;
  return kNoColor;
}

// ── 属性 ──
//
// 一层 switch。为什么不查表：字段是直接成员，switch 不会有悬垂指针，而且
// 「声明了属性却没实现」在编译期就能发现（表的写法只会在运行时静默失效）。
//
// setProperty 与 getProperty 必须同形：加一个属性就加两处，外加 objects.cpp
// 属性表里的一行。三处都在，属性就是完整的。

namespace {

// 尺寸值：整数照收，`"wrap"` / `"match"` 翻译成约定的负数。
// 为什么允许字符串：`v.width = "match"` 比 `v.width = -2` 好记得多，而 -2
// 是一个必须记住的魔法数。两种都接受，就不必逼人记其中一个。
int sizeValue(const Value& value) {
  if (value.type() == Value::Type::kString) {
    const std::string text = value.toString();
    if (text == "wrap" || text == "auto") return kWrapSize;
    if (text == "match" || text == "fill") return kMatchSize;
    return kWrapSize;
  }
  const long long raw = value.toInt();
  if (raw < 0) return raw <= kMatchSize ? kMatchSize : kWrapSize;
  return static_cast<int>(raw);
}

// 对齐值：名字与数字都认，数字就是 0/1/2。
int alignValue(const Value& value) {
  if (value.isNumber()) return static_cast<int>(value.toInt());
  const std::string text = value.toString();
  if (text == "center" || text == "middle") return 1;
  if (text == "right" || text == "end") return 2;
  return 0;
}

// 图标相对文字的位置：0 只画图标、1 左、2 上、3 右。
//
// 为什么文字比数字优先：脚本里 `v.icon_placement = "left"` 比 `= 1` 可读，
// 而 XML 里只能写字符串。数字也认，是为了「动态算出位置」时不必再查表。
int iconPlacementValue(const Value& value) {
  if (value.isNumber()) return static_cast<int>(value.toInt());
  const std::string text = value.toString();
  if (text == "none" || text == "only") return 0;
  if (text == "top" || text == "above") return 2;
  if (text == "right") return 3;
  return 1;  // left 与任何不认识的写法
}

}  // namespace

bool View::setProperty(const std::string& name, const Value& value) {
  if (name == "text") {
    // 文字没变就什么都不做。
    //
    // ── 为什么必须早退 ──
    // 下面统一走 `requestLayout()`，它挂在 `invalidate()` 上（整窗重画）。
    // 于是「每帧把同一个字符串写回 Label」会退化成每帧重画整个窗口——
    // 动画期间状态栏恰好就是这么写的（值真的在变，但侧栏、工具栏没变）。
    // 早退之后 `text` 相同的赋值不产生任何重绘。
    const std::string next = value.toString();
    if (next == text) return true;
    text = next;
  } else if (name == "id") {
    id = value.toString();
  } else if (name == "value") {
    // 视图自己携带的标记：库不解释它，只负责存取。
    tagValue = value.toInt();
    return true;
  } else if (name == "width") {
    width = sizeValue(value);
  } else if (name == "height") {
    height = sizeValue(value);
  } else if (name == "x") {
    x = static_cast<int>(value.toInt());
    hasPosition = true;
  } else if (name == "y") {
    y = static_cast<int>(value.toInt());
    hasPosition = true;
  } else if (name == "min_width") {
    minWidth = static_cast<int>(value.toInt());
  } else if (name == "min_height") {
    minHeight = static_cast<int>(value.toInt());
  } else if (name == "padding") {
    const int all = static_cast<int>(value.toInt());
    paddingLeft = paddingTop = paddingRight = paddingBottom = all;
  } else if (name == "padding_left") {
    paddingLeft = static_cast<int>(value.toInt());
  } else if (name == "padding_top") {
    paddingTop = static_cast<int>(value.toInt());
  } else if (name == "padding_right") {
    paddingRight = static_cast<int>(value.toInt());
  } else if (name == "padding_bottom") {
    paddingBottom = static_cast<int>(value.toInt());
  } else if (name == "margin") {
    const int all = static_cast<int>(value.toInt());
    marginLeft = marginTop = marginRight = marginBottom = all;
  } else if (name == "margin_left") {
    marginLeft = static_cast<int>(value.toInt());
  } else if (name == "margin_top") {
    marginTop = static_cast<int>(value.toInt());
  } else if (name == "margin_right") {
    marginRight = static_cast<int>(value.toInt());
  } else if (name == "margin_bottom") {
    marginBottom = static_cast<int>(value.toInt());
  } else if (name == "weight") {
    weight = static_cast<float>(value.toFloat());
  } else if (name == "orientation") {
    orientation = value.toString() == "horizontal" ? Orientation::kHorizontal
                                                   : Orientation::kVertical;
  } else if (name == "align") {
    const std::string alignText = value.toString();
    crossAlign = alignText == "center" ? Align::kCenter
                                       : (alignText == "end" ? Align::kEnd
                                                             : Align::kStart);
  } else if (name == "background") {
    background = colorFromValue(value);
    // 显式值永远赢：写了 background 就不再跟随主题角色。
    backgroundRole = nullptr;
  } else if (name == "foreground") {
    foreground = colorFromValue(value);
    textRole = nullptr;
  } else if (name == "hover_foreground") {
    hoverForeground = colorFromValue(value);
  } else if (name == "hover_background") {
    hoverBackground = colorFromValue(value);
  } else if (name == "border_color") {
    borderColor = colorFromValue(value);
    borderRole = nullptr;
  } else if (name == "border_width") {
    borderWidth = static_cast<int>(value.toInt());
  } else if (name == "border_radius") {
    borderRadius = static_cast<int>(value.toInt());
  } else if (name == "ellipsis") {
    ellipsis = value.toBool();
  } else if (name == "theme") {
    if (!setThemeName(value.toString())) {
      std::string known;
      for (const std::string& item : themeNames()) {
        if (!known.empty()) known += ", ";
        known += item;
      }
      diagnose("ui: 没有主题 '" + value.toString() + "'（认得的：" + known + "）");
    }
  } else if (name == "font_size") {
    fontSize = std::max(1, static_cast<int>(value.toInt()));
  } else if (name == "bold") {
    bold = value.toBool();
  } else if (name == "font_family") {
    fontFamily = value.toString();
  } else if (name == "text_align") {
    textAlign = alignValue(value);
  } else if (name == "visible") {
    // 可见性变了必须重排，而不只是重绘：不可见的子视图不参与布局，一页藏
    // 起来之后兄弟的位置全变了。只改标志的话，切到另一页看到的是「控件全
    // 没了」——它们还在，只是带着上一页的坐标被排到了容器外。
    //
    // 走 `window_->requestLayout()` 而不是自己的 `requestLayout()`：后者按
    // 本库约定只负责重绘（见它的注释）。
    const bool next = value.toBool();
    if (next != visible) {
      visible = next;
      if (window_ != nullptr) {
        window_->requestLayout();
      } else {
        invalidate();
      }
    }
  } else if (name == "enabled") {
    enabled = value.toBool();
  } else if (name == "hold_gesture") {
    holdGesture = value.toBool();
  } else if (name == "blocks_mouse") {
    blocksMouse = value.toBool();
  } else if (name == "dragable") {
    dragable = value.toBool();
  } else if (name == "resize") {
    resize = value.toString();
  } else if (name == "resize_padding") {
    // 四边同值的简写。单项在后面各自覆盖，所以
    // `resize_padding="8" resize_padding_top="12"` 是合法的。
    const int all = std::max(0, static_cast<int>(value.toInt()));
    resizePaddingLeft = all;
    resizePaddingTop = all;
    resizePaddingRight = all;
    resizePaddingBottom = all;
  } else if (name == "resize_padding_left") {
    resizePaddingLeft = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "resize_padding_top") {
    resizePaddingTop = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "resize_padding_right") {
    resizePaddingRight = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "resize_padding_bottom") {
    resizePaddingBottom = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "role") {
    role = value.toString();
    // 角色一变外观跟着变：`role = "close"` 之后这个按钮就该长成系统那个叉。
    // 顺序是「赋值再补默认外观」，因为补的那一步要读 role。
    applyRoleDefaults();
  } else if (name == "cursor") {
    // 指针形状。改这项时**不需要**立刻 SetCursor：下一次 `WM_SETCURSOR`
    // 会按新值回答，而那条消息在鼠标一动就来。主动设一次反而会在鼠标不在
    // 本控件上时改错光标。
    cursor = value.toString();
  } else if (name == "icon") {
    // 两个意思：Icon 对象（`v.icon = ui.icon("close")`），或者字符串名字
    // （`v.icon = "close"`，XML 里就是这样）。字符串走 Icon::create，所以
    // `icon="logo.png"` 能自动从资源里加载。
    if (value.type() == Value::Type::kObject) {
      IconPtr given = unwrapIcon(value);
      if (!given) {
        diagnose("ui: icon 需要一个 Icon 对象或图标名");
        return true;
      }
      icon = given;
    } else if (value.isNone()) {
      icon.reset();
    } else {
      std::string error;
      IconPtr built = Icon::create(value.toString(), &error);
      if (!built) {
        diagnose("ui: " + error);
        return true;
      }
      icon = built;
    }
  } else if (name == "icon_size") {
    iconSize = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "icon_gap") {
    iconGap = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "icon_placement") {
    iconPlacement = iconPlacementValue(value);
  } else {
    return false;
  }
  requestLayout();
  return true;
}

Value View::getProperty(const std::string& name) const {
  if (name == "text") return Value(text);
  if (name == "id") return Value(id);
  if (name == "value") return Value(tagValue);
  if (name == "width") return Value(static_cast<long long>(width));
  if (name == "height") return Value(static_cast<long long>(height));
  if (name == "x") return Value(static_cast<long long>(x));
  if (name == "y") return Value(static_cast<long long>(y));
  if (name == "min_width") return Value(static_cast<long long>(minWidth));
  if (name == "min_height") return Value(static_cast<long long>(minHeight));
  if (name == "padding") {
    return Value(static_cast<long long>(paddingLeft));
  }
  if (name == "padding_left") return Value(static_cast<long long>(paddingLeft));
  if (name == "padding_top") return Value(static_cast<long long>(paddingTop));
  if (name == "padding_right") return Value(static_cast<long long>(paddingRight));
  if (name == "padding_bottom") return Value(static_cast<long long>(paddingBottom));
  if (name == "margin") return Value(static_cast<long long>(marginLeft));
  if (name == "margin_left") return Value(static_cast<long long>(marginLeft));
  if (name == "margin_top") return Value(static_cast<long long>(marginTop));
  if (name == "margin_right") return Value(static_cast<long long>(marginRight));
  if (name == "margin_bottom") return Value(static_cast<long long>(marginBottom));
  if (name == "weight") return Value(static_cast<double>(weight));
  if (name == "orientation") {
    return Value(std::string(orientation == Orientation::kHorizontal ? "horizontal"
                                                                    : "vertical"));
  }
  if (name == "align") {
    return Value(std::string(crossAlign == Align::kCenter
                                 ? "center"
                                 : (crossAlign == Align::kEnd ? "end" : "start")));
  }
  if (name == "background") return Value(formatColor(background));
  if (name == "foreground") return Value(formatColor(foreground));
  if (name == "hover_foreground") return Value(formatColor(hoverForeground));
  if (name == "hover_background") return Value(formatColor(hoverBackground));
  // 这一帧真正用来画文字/图标的颜色（悬停时会换）。只读——它是算出来的
  // 结果，不是可设的输入。
  if (name == "ink") return Value(formatColor(effectiveForeground()));
  if (name == "border_color") return Value(formatColor(borderColor));
  if (name == "border_width") return Value(static_cast<long long>(borderWidth));
  if (name == "border_radius") return Value(static_cast<long long>(borderRadius));
  if (name == "ellipsis") return Value(ellipsis);
  // 主题名：读回来的是**生效**的那个（自己没设时跟随祖先），排查时才有意义。
  if (name == "theme") {
    const Theme& active = theme();
    if (themePtr() == nullptr && &active == &defaultTheme()) {
      return Value(std::string("light"));
    }
    if (&active == themeByName("dark")) return Value(std::string("dark"));
    if (&active == themeByName("light")) return Value(std::string("light"));
    return Value(std::string("custom"));
  }
  if (name == "font_size") return Value(static_cast<long long>(fontSize));
  if (name == "bold") return Value(bold);
  if (name == "font_family") return Value(fontFamily);
  if (name == "text_align") return Value(static_cast<long long>(textAlign));
  if (name == "visible") return Value(visible);
  if (name == "enabled") return Value(enabled);
  if (name == "hold_gesture") return Value(holdGesture);
  if (name == "blocks_mouse") return Value(blocksMouse);
  // 三个交互状态，只读。为什么暴露出来：自动化测试点不动真实鼠标（脚本层
  // 没有截图能力），而 `win.mouse_move(x, y)` 之后「这个控件现在算不算悬停」
  // 是唯一能断言的东西。它们也是排查「悬停没反应」的第一处读数。
  if (name == "hovered") return Value(hovered);
  if (name == "pressed") return Value(pressed);
  if (name == "focused") return Value(focused);
  if (name == "dragable") return Value(dragable);
  if (name == "resize") return Value(resize);
  if (name == "resize_padding") {
    // 只有四边同值时才给一个数；不同值时返回 None（用单项键读）。
    //
    // 为什么不是「返回最大值」：那会让「四边都设了、只是不一样」与「四边
    // 同值」在脚本里长得一样，而前者恰恰是需要去看单项的那个状态。
    if (resizePaddingLeft == resizePaddingTop &&
        resizePaddingLeft == resizePaddingRight &&
        resizePaddingLeft == resizePaddingBottom) {
      return Value(static_cast<long long>(resizePaddingLeft));
    }
    return Value();
  }
  if (name == "resize_padding_left")
    return Value(static_cast<long long>(resizePaddingLeft));
  if (name == "resize_padding_top")
    return Value(static_cast<long long>(resizePaddingTop));
  if (name == "resize_padding_right")
    return Value(static_cast<long long>(resizePaddingRight));
  if (name == "resize_padding_bottom")
    return Value(static_cast<long long>(resizePaddingBottom));
  if (name == "role") return Value(role);
  if (name == "cursor") return Value(cursor);
  if (name == "icon") {
    if (!icon) return Value();
    return wrapIcon(icon);
  }
  if (name == "icon_size") return Value(static_cast<long long>(iconSize));
  if (name == "icon_gap") return Value(static_cast<long long>(iconGap));
  if (name == "icon_placement") {
    const char* placementName = iconPlacement == 0 ? "none"
                                : iconPlacement == 2 ? "top"
                                : iconPlacement == 3 ? "right"
                                                     : "left";
    return Value(std::string(placementName));
  }
  // 只读的绝对矩形 [left, top, right, bottom]。为什么是绝对坐标：脚本用它
  // 算位置、做自定义绘制，而「相对父容器」在脚本里拿不到父的尺寸。
  if (name == "bounds") {
    const Rect box = absoluteBounds();
    Value::List out;
    out.push_back(Value(static_cast<long long>(box.left)));
    out.push_back(Value(static_cast<long long>(box.top)));
    out.push_back(Value(static_cast<long long>(box.right)));
    out.push_back(Value(static_cast<long long>(box.bottom)));
    return Value::list(std::move(out));
  }
  // 图标与文字这一帧真正落的位置（相对本视图）。`text_box[0] - icon_box[2]`
  // 就是肉眼看到的那段空白——只读，因为它由排版算出来，不该由脚本定。
  if (name == "icon_box" || name == "text_box") {
    const Rect box = name == "icon_box" ? iconBox_ : textBox_;
    Value::List out;
    out.push_back(Value(static_cast<long long>(box.left)));
    out.push_back(Value(static_cast<long long>(box.top)));
    out.push_back(Value(static_cast<long long>(box.right)));
    out.push_back(Value(static_cast<long long>(box.bottom)));
    return Value::list(std::move(out));
  }
  if (name == "kind") return Value(std::string(kind()));
  return Value();
}

}  // namespace ui
}  // namespace aipy
