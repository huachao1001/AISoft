// View 树：布局、命中、绘制、事件——以及「属性驱动行为」的落点。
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
#include "aipy/ui/ui.h"
#include "native.h"

#include <algorithm>
#include <memory>

namespace aipy {
namespace ui {

namespace {

// 事件参数：二元列表 [x, y]。为什么不是字典——将来加字段时列表只是变长
// （老的 ev[0] 照样成立），而字典的键名一旦定下就成了接口承诺。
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

// UTF-8 往前退一个完整码点：按字节删会把一个汉字劈成两半，剩下的字节是非
// 法序列，画出来是方块。
std::size_t previousCodepoint(const std::string& text, std::size_t from) {
  if (from == 0) return 0;
  std::size_t at = from - 1;
  while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
  return at;
}

// 往后进一个完整码点
std::size_t nextCodepoint(const std::string& text, std::size_t from) {
  if (from >= text.size()) return text.size();
  std::size_t at = from + 1;
  while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) {
    ++at;
  }
  return at;
}

// ── 图标绘制的公共部分 ──
//
// Label 与 Button 都要画「图标 + 文字」，位置由 `iconPlacement` 决定。同一段
// 逻辑写两遍必然有一处忘记更新图标间距，所以抽成自由函数。
//
// 返回值是「文字该占的矩形」：图标吃掉左边（或上边）之后剩下的部分。
// 为什么返回矩形而不是就地改 box：`drawText` 的 box 决定对齐与垂直居中，
// 而「有图标时文字区域变窄」这件事必须由调用方传给 drawText。
//
// 参数用裸字段而不是 `const View&`：`scale()` 是 protected 成员，自由函数
// 拿不到它；而 dpi 换算只用 view 的 dpi，所以从调用方传进来更直接。
Rect placeIcon(Canvas& canvas, const Icon& icon, int placement, int pixelIcon,
               int gap, const Rect& content, Color tint, int dpi) {
  auto scaled = [dpi](int design) {
    return static_cast<int>(static_cast<long long>(design) * (dpi > 0 ? dpi : 96) /
                            96);
  };
  const int size = pixelIcon;
  const int spacing = scaled(gap);

  // 0 = 只有图标：**按 pixelIcon 开一个正方形**，在内容区里居中。
  //
  // 为什么不能把整个 content 交给 drawInto：那样图标尺寸就等于按钮高度，
  // 而 `iconSize` 被完全忽略。症状是「设了 iconSize = 10，画出来 23px」——
  // 标题栏上三个按钮的叉比系统的大一倍多，看起来很廉价。
  //
  // 尺寸语义统一成「图标框的边长」：字形在框里按 0.72 的比例画墨迹，所以
  // 框 14 → 墨迹 10，正好是 Windows 标题栏按钮里那个叉（46x32 的按钮，
  // 10x10 的墨迹）。四种 placement 都吃同一个 pixelIcon，行为才一致。
  if (placement == 0) {
    const int side = std::min({size, content.width(), content.height()});
    if (side <= 0) return Rect{};
    const Rect box{content.left + (content.width() - side) / 2,
                   content.top + (content.height() - side) / 2,
                   content.left + (content.width() - side) / 2 + side,
                   content.top + (content.height() - side) / 2 + side};
    icon.drawInto(canvas, box, tint);
    return Rect{};
  }
  // 1 = 图标在左
  if (placement == 1) {
    const Rect box{content.left, content.top, content.left + size, content.bottom};
    icon.drawInto(canvas, box, tint);
    return Rect{box.right + spacing, content.top, content.right, content.bottom};
  }
  // 2 = 图标在上
  if (placement == 2) {
    const Rect box{content.left, content.top, content.right, content.top + size};
    icon.drawInto(canvas, box, tint);
    return Rect{content.left, box.bottom + spacing, content.right, content.bottom};
  }
  // 3 = 图标在右
  const Rect box{content.right - size, content.top, content.right, content.bottom};
  icon.drawInto(canvas, box, tint);
  return Rect{content.left, content.top, box.left - spacing, content.bottom};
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

void View::requestLayout() { invalidate(); }

void View::invalidate() {
  if (window_ != nullptr) window_->invalidate();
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
    out.width = available.width;
  }
  if (height >= 0) {
    out.height = scale(height);
  } else if (height == kMatchSize) {
    out.height = available.height;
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
  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const int left = content.left + scale(child->x);
    const int top = content.top + scale(child->y);
    const Size want = child->measure(Size{content.width(), content.height()});
    child->layout(Rect{left, top, left + want.width, top + want.height});
  }
}

// ── 绘制 ──

void View::draw(Canvas& canvas) {
  if (!visible) return;
  const Rect all = localRect();
  if (all.isEmpty()) return;

  // 画之前先把「跟窗口状态绑定的外观」同步一次。
  //
  // 为什么在绘制时同步，而不是在点击时切图标：能改窗口最大化状态的不止
  // 鼠标点那个按钮——双击标题栏、拖到屏幕顶端、Win+↑ 每一条都会改它，
  // 而按钮必须跟着变，否则图标会与窗口真实状态矛盾。绘制时读一次是唯一
  // 覆盖全部入口的位置，代价只是一次 IsZoomed。
  syncWindowState();

  if (background != kNoColor) {
    if (borderRadius > 0) {
      canvas.fillRoundRect(all, scale(borderRadius), background);
    } else {
      canvas.fillRect(all, background);
    }
  }

  // 自定义绘制的落点：脚本拿到 Painter 后自己画。坐标是**本视图局部坐标**，
  // 所以 `p.fill_rect(0, 0, w, h)` 就是「铺满自己」。
  //
  // Painter 用 shared_ptr 而不是栈对象：包装成脚本对象后，脚本可能把它存进
  // 全局变量。`retire()` 之后它的方法全部变成空操作，下次重画用的是新画布。
  if (onPaint) {
    auto painter = std::make_shared<Painter>(canvas, all);
    Value boxed = wrapPainter(painter);
    onPaint(boxed);
    painter->retire();
  }

  drawSelf(canvas);
  drawChildren(canvas);
  if (borderWidth > 0 && borderColor != kNoColor) {
    canvas.strokeRoundRect(all, scale(borderRadius), std::max(1, scale(borderWidth)),
                           borderColor);
  }
  drawOverlay(canvas);
}

void View::drawChildren(Canvas& canvas) {
  const Rect all = localRect();
  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Rect childRect = child->bounds();
    // 完全在自己外面的不画：省掉无谓的绘制调用。
    if (childRect.right <= 0 || childRect.bottom <= 0) continue;
    if (childRect.left >= all.width() || childRect.top >= all.height()) continue;

    // 裁剪到「本视图 ∩ 子视图」，再平移到子视图原点。裁剪是必需的：子视图
    // 可以画出自己的 bounds（长文本、自定义绘制），没有裁剪就会覆盖到兄弟
    // 视图上。
    canvas.pushClip(all.intersect(childRect));
    canvas.translate(childRect.left, childRect.top);
    child->draw(canvas);
    canvas.translate(-childRect.left, -childRect.top);
    canvas.popClip();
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
    if (resize == "left") return Hit::kLeft;
    if (resize == "right") return Hit::kRight;
    if (resize == "top") return Hit::kTop;
    if (resize == "bottom") return Hit::kBottom;
    if (resize == "top-left") return Hit::kTopLeft;
    if (resize == "top-right") return Hit::kTopRight;
    if (resize == "bottom-left") return Hit::kBottomLeft;
    if (resize == "bottom-right") return Hit::kBottomRight;
  }
  if (dragable) return Hit::kCaption;
  if (role == "maximize") return Hit::kMaximizeButton;
  return Hit::kClient;
}

bool View::wantsPointer(int windowX, int windowY) {
  // 只看「这一点上有没有要交互的视图」。路径上任何一层要就算——否则它会被
  // 祖先的 dragable 变成「拖窗口」，永远点不到。
  if (!visible) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;

  for (const ViewPtr& child : children_) {
    if (child->wantsPointer(windowX, windowY)) return true;
  }
  if (enabled && (onClick || onMouseDown || onMouseUp || takesFocus())) {
    return true;
  }
  // close / minimize 需要客户区点击才能被执行（maximize 交给系统，因为只有
  // 那样才有贴靠浮层）。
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

  pressed = true;
  if (onMouseDown) {
    onMouseDown(pointEvent(windowX, windowY));
    return true;
  }
  return false;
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

  if (onMouseUp) {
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

void View::dispatchMouseMove(int windowX, int windowY) {
  if (!visible) return;
  const bool inside = absoluteBounds().contains(windowX, windowY);

  if (inside != hovered) {
    hovered = inside;
    if (!inside && onMouseLeave) onMouseLeave(Value());
    // 只声明「我需要重画」。整窗重绘是最终结果（见文件头），但这里不该立刻
    // 画——一次鼠标移动会经过十几个视图，逐层触发绘制会白做十几遍。
    invalidate();
  }
  for (const ViewPtr& child : children_) child->dispatchMouseMove(windowX, windowY);
  if (inside && onMouseMove) onMouseMove(pointEvent(windowX, windowY));
}

void View::dispatchMouseLeave() {
  if (hovered) {
    hovered = false;
    if (onMouseLeave) onMouseLeave(Value());
    invalidate();
  }
  for (const ViewPtr& child : children_) child->dispatchMouseLeave();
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

void View::clearFocus() {
  focused = false;
  for (const ViewPtr& child : children_) child->clearFocus();
}

bool View::acceptsClick(int localX, int localY) const {
  return localRect().contains(localX, localY);
}

// 默认什么都不做：`role` 的默认外观只对 Button 有意义（那是一个按钮的
// 长相）。View 上设了 `role` 仍然有用——它照样参与命中测试与
// `performRole`，只是「外观」这件事轮不到一个普通容器去管。
void View::applyRoleDefaults() {}

void View::syncWindowState() {}

// 默认就是 foreground：只有 Button 会按悬停换成另一色。
Color View::effectiveForeground() const { return foreground; }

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
    text = value.toString();
  } else if (name == "id") {
    id = value.toString();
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
  } else if (name == "foreground") {
    foreground = colorFromValue(value);
  } else if (name == "hover_foreground") {
    hoverForeground = colorFromValue(value);
  } else if (name == "border_color") {
    borderColor = colorFromValue(value);
  } else if (name == "border_width") {
    borderWidth = static_cast<int>(value.toInt());
  } else if (name == "border_radius") {
    borderRadius = static_cast<int>(value.toInt());
  } else if (name == "font_size") {
    fontSize = std::max(1, static_cast<int>(value.toInt()));
  } else if (name == "bold") {
    bold = value.toBool();
  } else if (name == "text_align") {
    textAlign = alignValue(value);
  } else if (name == "visible") {
    visible = value.toBool();
  } else if (name == "enabled") {
    enabled = value.toBool();
  } else if (name == "dragable") {
    dragable = value.toBool();
  } else if (name == "resize") {
    resize = value.toString();
  } else if (name == "role") {
    role = value.toString();
    // 角色一变外观跟着变：`role = "close"` 之后这个按钮就该长成系统那个叉。
    // 顺序是「赋值再补默认外观」，因为补的那一步要读 role。
    applyRoleDefaults();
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
  // 这一帧真正用来画文字/图标的颜色（悬停时会换）。只读——它是算出来的
  // 结果，不是可设的输入。
  if (name == "ink") return Value(formatColor(effectiveForeground()));
  if (name == "border_color") return Value(formatColor(borderColor));
  if (name == "border_width") return Value(static_cast<long long>(borderWidth));
  if (name == "border_radius") return Value(static_cast<long long>(borderRadius));
  if (name == "font_size") return Value(static_cast<long long>(fontSize));
  if (name == "bold") return Value(bold);
  if (name == "text_align") return Value(static_cast<long long>(textAlign));
  if (name == "visible") return Value(visible);
  if (name == "enabled") return Value(enabled);
  // 三个交互状态，只读。为什么暴露出来：自动化测试点不动真实鼠标（脚本层
  // 没有截图能力），而 `win.mouse_move(x, y)` 之后「这个控件现在算不算悬停」
  // 是唯一能断言的东西。它们也是排查「悬停没反应」的第一处读数。
  if (name == "hovered") return Value(hovered);
  if (name == "pressed") return Value(pressed);
  if (name == "focused") return Value(focused);
  if (name == "dragable") return Value(dragable);
  if (name == "resize") return Value(resize);
  if (name == "role") return Value(role);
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
  if (name == "kind") return Value(std::string(kind()));
  return Value();
}

// ── GroupView：线性布局 ──

GroupView::GroupView() { orientation = Orientation::kVertical; }

Size GroupView::measureSelf(const Size& available) {
  // 主轴累加、交叉轴取最大。这里**不算权重**：权重只在有确定空间时才有意义，
  // 而 measure 的 available 可能按内容无限（父视图包住我们）。
  const bool horizontal = orientation == Orientation::kHorizontal;
  int main = 0;
  int cross = 0;

  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    if (child->hasPosition) continue;

    const Size want = child->measure(available);
    main += (horizontal ? want.width : want.height) +
            (horizontal ? scale(child->marginLeft) + scale(child->marginRight)
                        : scale(child->marginTop) + scale(child->marginBottom));
    cross = std::max(cross, horizontal ? want.height : want.width);
  }

  return horizontal ? Size{main, cross} : Size{cross, main};
}

void GroupView::layoutChildren(const Rect& content) {
  if (children_.empty()) return;

  const bool horizontal = orientation == Orientation::kHorizontal;
  const int mainRoom = horizontal ? content.width() : content.height();
  const int crossRoom = horizontal ? content.height() : content.width();

  // 两遍扫描：第一遍量出每个子视图的主轴尺寸与权重总额，第二遍才摆。
  // 一遍做不到——按权重分配要知道「其余兄弟占掉多少」，而那取决于后面还没
  // 量的兄弟。
  struct Plan {
    ViewPtr view;
    int mainSize = 0;
    float weight = 0.0f;
  };
  std::vector<Plan> plans;
  plans.reserve(children_.size());

  float totalWeight = 0.0f;
  int fixedTotal = 0;

  for (const ViewPtr& child : children_) {
    if (!child->visible || child->hasPosition) continue;

    const int marginStart =
        horizontal ? scale(child->marginLeft) : scale(child->marginTop);
    const int marginEnd =
        horizontal ? scale(child->marginRight) : scale(child->marginBottom);

    const int specified = horizontal ? child->width : child->height;
    int mainSize = 0;
    if (specified >= 0) {
      mainSize = scale(specified);
    } else if (specified == kMatchSize) {
      // 主轴上的 match 不在这一遍定量。
      //
      // 「撑满父容器」在竖直排布里只能有一种解释：吃掉其余兄弟剩下的空间。
      // 早先这里直接给 mainRoom，于是第二个视图与第一个重叠、还溢出
      // 一整份高度——而脚本看到的是「有点挤」，不会想到是布局算错了。
      //
      // 它因此与 weight 同一类：尺寸由剩余空间决定。先按 0 记账，到第二遍
      // 再把剩余量分给它（和带权重的兄弟一起均分）。
      mainSize = 0;
    } else {
      const Size want = child->measure(
          horizontal ? Size{mainRoom, crossRoom} : Size{crossRoom, mainRoom});
      mainSize = horizontal ? want.width : want.height;
    }

    if (child->weight > 0.0f || specified == kMatchSize) {
      // match 给一份「隐式权重」：没有显式权重时它独占剩余空间，有显式
      // 权重时按权重分。为什么不让 match 直接等于「全部剩余」：那样它
      // 和 weight 就成了两套互斥的规则，而脚本混用时得到的结果无法预测。
      const float share = child->weight > 0.0f ? child->weight : 1.0f;
      totalWeight += share;
      plans.push_back(Plan{child, 0, share});
    } else {
      fixedTotal += mainSize + marginStart + marginEnd;
      plans.push_back(Plan{child, mainSize, 0.0f});
    }
  }

  const int spare = std::max(0, mainRoom - fixedTotal);
  int offset = 0;

  for (Plan& plan : plans) {
    const ViewPtr& child = plan.view;
    const int marginStart =
        horizontal ? scale(child->marginLeft) : scale(child->marginTop);
    const int marginEnd =
        horizontal ? scale(child->marginRight) : scale(child->marginBottom);

    int mainSize = plan.mainSize;
    if (plan.weight > 0.0f && totalWeight > 0.0f) {
      mainSize = static_cast<int>(spare * (plan.weight / totalWeight));
    }

    // 交叉轴尺寸
    const int crossSpecified = horizontal ? child->height : child->width;
    int crossSize = 0;
    if (crossSpecified >= 0) {
      crossSize = scale(crossSpecified);
    } else if (crossSpecified == kMatchSize) {
      crossSize = crossRoom;
    } else {
      const Size want = child->measure(
          horizontal ? Size{mainSize, crossRoom} : Size{crossRoom, mainSize});
      crossSize = horizontal ? want.height : want.width;
    }

    // 交叉轴对齐
    const int crossBase = horizontal ? content.top : content.left;
    int crossStart = crossBase;
    if (crossAlign == Align::kCenter) {
      crossStart = crossBase + (crossRoom - crossSize) / 2;
    } else if (crossAlign == Align::kEnd) {
      crossStart = crossBase + crossRoom - crossSize;
    }

    const int start = (horizontal ? content.left : content.top) + offset + marginStart;
    Rect childRect;
    if (horizontal) {
      childRect = Rect{start, crossStart, start + mainSize, crossStart + crossSize};
    } else {
      childRect = Rect{crossStart, start, crossStart + crossSize, start + mainSize};
    }
    child->layout(childRect);
    offset += mainSize + marginStart + marginEnd;
  }
}

// ── Label ──

Label::Label() {
  fontSize = 14;
  foreground = 0xFF202020;
}

Size Label::measureSelf(const Size& available) {
  (void)available;
  const int pixelSize = scale(fontSize);
  int widest = 0;
  int lines = 1;
  std::size_t start = 0;
  for (;;) {
    const std::size_t end = text.find('\n', start);
    const std::string line =
        end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    widest = std::max(widest, native::measureText(line, pixelSize, bold).width);
    if (end == std::string::npos) break;
    ++lines;
    start = end + 1;
  }
  int measuredWidth = widest;
  int measuredHeight = native::lineHeight(pixelSize, bold) * lines;

  // 图标占位：与 drawSelf 用同一套尺寸规则，否则「量出来 100、画的时候
  // 图标把文字挤到框外」——那种偏差只在有图标时出现。
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : fontSize + 4);
    if (iconPlacement == 0) {
      measuredWidth = std::max(measuredWidth, iconPixels);
      measuredHeight = std::max(measuredHeight, iconPixels);
    } else if (iconPlacement == 1 || iconPlacement == 3) {
      measuredWidth += iconPixels + scale(iconGap);
      measuredHeight = std::max(measuredHeight, iconPixels);
    } else {
      measuredHeight += iconPixels + scale(iconGap);
      measuredWidth = std::max(measuredWidth, iconPixels);
    }
  }
  return Size{measuredWidth, measuredHeight};
}

void Label::drawSelf(Canvas& canvas) {
  const Rect content = contentRect();
  Rect box = content;
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : fontSize + 4);
    box = placeIcon(canvas, *icon, iconPlacement, iconPixels, iconGap, content,
                    foreground, dpi());
  }
  if (text.empty()) return;
  const int pixelSize = scale(fontSize);
  const int linePixels = native::lineHeight(pixelSize, bold);
  int lineTop = box.top;
  std::size_t start = 0;
  for (;;) {
    const std::size_t end = text.find('\n', start);
    const std::string line =
        end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    canvas.drawText(line, Rect{box.left, lineTop, box.right, lineTop + linePixels},
                    foreground, pixelSize, bold, textAlign);
    if (end == std::string::npos) break;
    lineTop += linePixels;
    start = end + 1;
  }
}

// ── Button ──

Button::Button() {
  background = 0xFFE8E8E8;
  foreground = 0xFF202020;
  borderRadius = 6;
  textAlign = 1;
  paddingLeft = paddingRight = 14;
  paddingTop = paddingBottom = 7;
  minWidth = 64;
}

bool Button::setProperty(const std::string& name, const Value& value) {
  // 先记「用户自己设过」，再交给基类。顺序不能反：基类会把值写进字段，
  // 而 `applyRoleDefaults` 需要区分「用户设的」与「role 补的」。
  if (name == "icon") iconSet_ = true;
  if (name == "background") {
    backgroundSet_ = true;
    // 显式透明与「role 补出来的透明」要分开：前者连悬停都不该画。
    explicitTransparent_ =
        (value.type() == Value::Type::kString && value.toString() == "transparent");
  }
  if (name == "icon_placement") placementSet_ = true;
  if (name == "hover_foreground") hoverForegroundSet_ = true;
  const bool handled = View::setProperty(name, value);
  // 用户改完这几项之后，role 的默认外观不该再把它盖回去。举例：
  // `<Button role="close" background="#E81123"/>`——红色底是刻意的，
  // 不该因为「系统按钮默认透明」而变回透明。
  if (handled && (name == "icon" || name == "background" ||
                  name == "icon_placement" || name == "hover_foreground")) {
    applyRoleDefaults();
  }
  return handled;
}

void Button::applyRoleDefaults() {
  if (role.empty()) return;

  // 系统按钮的三个特征，缺一个就不像原生：
  //
  //   1. 图标来自系统图标字体（`ui.icon("close")`），不是用户写的字符
  //   2. 只画图标、不画文字（`iconPlacement = 0`）
  //   3. 透明底、无圆角、无内边距——悬停时才浮出一块底色
  //
  // 这三条正是「一个最小化按钮」的全部外观。让每个写标题栏的人各拼一遍，
  // 就是在让 `role` 只管一半的事。
  if (!iconSet_) {
    icon = Icon::builtin(role);
    // 图标尺寸 = **图标框的边长**，不是墨迹的边长：字形在框里按 0.72 画
    // 墨迹（`Icon::drawInto` 里那一步），所以框 14 → 墨迹 10，正好是
    // Windows 标题栏按钮里那个叉的尺寸（46x32 的按钮，10x10 的墨迹）。
    //
    // 早先这里写 10，而 `placeIcon` 的 placement == 0 又整个忽略了它
    // （拿按钮高度当图标高度），于是墨迹有 23px——三个按钮看起来像三个
    // 大字。两个错叠在一起，「设了 iconSize 没生效」就没人能看出来。
    if (icon) iconSize = 14;
  }
  // 只画图标：系统按钮上没有文字，用户自己给了图标也一样。
  if (!placementSet_) iconPlacement = 0;
  if (!backgroundSet_) {
    background = kNoColor;
    borderRadius = 0;
    paddingLeft = paddingRight = 0;
    paddingTop = paddingBottom = 0;
    // 系统按钮的宽度由标题栏给（默认 46）。`Button` 的 minWidth = 64 是为
    // 普通按钮留的「够按」，在标题栏上它会把三个按钮撑成一排砖头。
    minWidth = 0;
    // 悬停底色归系统规矩管：close 是红的（#C42B1C），另两个是浅灰。
    // 不从 background 推明暗——那个底是透明的，推不出颜色。
    systemHover_ = true;
    // 红底上必须配白图标。
    //
    // 这一条早先漏了：底色变红但前景仍是深色（`foreground` 默认 #202020），
    // 于是「悬停时那个叉几乎看不见」——红底黑叉的对比度只有 2.4:1，而系统
    // 自己的关闭按钮是红底白叉。min/max 的浅灰底配深色图标本来就够，所以
    // 只有 close 需要它。
    if (!hoverForegroundSet_ && role == "close") hoverForeground = 0xFFFFFFFF;
  }
  requestLayout();
}

void Button::syncWindowState() {
  // 只有最大化按钮需要它：方框 ↔ 叠层方框。
  if (role != "maximize") return;
  // 用户自己给了图标就别插手——他可能画的是自己的「最大化」符号。
  if (iconSet_) return;
  Window* w = window();
  if (w == nullptr) return;

  const bool maximized = w->isMaximized();
  if (maximizeStateKnown_ && lastMaximized_ == maximized) return;
  maximizeStateKnown_ = true;
  lastMaximized_ = maximized;

  // 两个图标都预先造好：第一次切的时候不额外分配，之后只是换指针。
  if (!maximizeIcon_) maximizeIcon_ = Icon::builtin("maximize");
  if (!restoreIcon_) restoreIcon_ = Icon::builtin("restore");

  const IconPtr& wanted = maximized ? restoreIcon_ : maximizeIcon_;
  if (wanted) {
    icon = wanted;
    // 两个图标在同一个 24 单位网格里，尺寸保持一致，切换时不会跳。
    iconSize = 14;
  }
}

Size Button::measureSelf(const Size& available) {
  (void)available;
  const int pixelSize = scale(fontSize);
  const Size textSize = native::measureText(text, pixelSize, bold);
  // +4 是给「文本宽度恰好等于按钮宽」留的余量：没有它，某些字体下最后一个字
  // 的抗锯齿边缘会被裁掉一格。
  int buttonWidth = textSize.width + 4;
  int buttonHeight = native::lineHeight(pixelSize, bold);
  // 图标占位（规则与 Label 相同，见那里的注释）。
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : fontSize + 4);
    if (iconPlacement == 0) {
      buttonWidth = iconPixels;
      buttonHeight = std::max(buttonHeight, iconPixels);
    } else if (iconPlacement == 1 || iconPlacement == 3) {
      buttonWidth += iconPixels + (text.empty() ? 0 : scale(iconGap));
      buttonHeight = std::max(buttonHeight, iconPixels);
    } else {
      buttonHeight += iconPixels + (text.empty() ? 0 : scale(iconGap));
      buttonWidth = std::max(buttonWidth, iconPixels);
    }
  }
  return Size{buttonWidth, buttonHeight};
}

Color Button::effectiveForeground() const {
  // 前景色：悬停时可能换成另一色，因为底色变了之后原来的前景可能看不见。
  //
  // 判据只有两条：`hover_foreground` 设过、且现在悬停/按下。不做「底色
  // 真的变了才换」这类推断——这个属性本来就是显式声明「悬停时要这个色」，
  // 再加一层条件只会让人猜不到它为什么没生效（而「设了没生效」是最难查的
  // 一类 bug）。
  //
  // 系统按钮走同一条路：`role="close"` 补出红底时顺带补白色前景（见
  // `applyRoleDefaults`），于是「红底黑叉」不会出现。
  if (!enabled) return 0xFF9A9A9A;
  if (hoverForeground != kNoColor && (hovered || pressed)) return hoverForeground;
  return foreground;
}

void Button::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  // 悬停 / 按下只调明暗，不引入新颜色：换配色时不用跟着配一套。
  // 明暗方向按底色亮度定——深色底上「变亮」才是悬停，变暗看不出反馈。
  const unsigned luma = (299u * ((background >> 16) & 0xFFu) +
                         587u * ((background >> 8) & 0xFFu) +
                         114u * (background & 0xFFu)) / 1000u;
  const bool dark = luma < 128u;

  // ── 透明底色的按钮也要有悬停反馈 ──
  //
  // 早先这里写的是 `if (background != kNoColor)`，于是「透明底」等于「没有
  // 任何反馈」：标题栏上那三个按钮鼠标划过去毫无变化，听起来像控件没响应，
  // 实际是这段代码把它们跳过了。
  //
  // 现在分两种透明：
  //   用户显式设成 transparent  → 尊重它，不画（脚本说了算）
  //   `role` 补出来的透明        → 悬停/按下时浮出一层半透明覆盖
  //
  // 系统按钮的底色本来就是悬停才出现的（Windows 的标题栏按钮也是如此：
  // 平时透明，划过是浅灰）。区别只在「用整块底色的明暗」还是「叠一层」——
  // 前者在透明底上算不出颜色，后者不需要知道底下是什么。
  if (background != kNoColor) {
    Color fill = background;
    if (pressed) {
      fill = dark ? 0xFF3A3A3A : 0xFFCFCFCF;
    } else if (hovered) {
      fill = dark ? 0xFF4A4A4A : 0xFFF5F5F5;
    } else if (!enabled) {
      fill = dark ? 0xFF2A2A2A : 0xFFF0F0F0;
    }
    canvas.fillRoundRect(all, scale(borderRadius), fill);
  } else if (systemHover_ && enabled && (hovered || pressed)) {
    // 系统按钮的悬停底色：close 是红的，另两个是浅灰。
    //
    // 这三个颜色不是「调一下明暗」能算出来的：close 的悬停是 Windows 的
    // 品牌红（#C42B1C），而 min/max 是中性灰（#E5E5E5）。早先统一叠一层
    // 半透明黑，结果是「关闭按钮悬停变灰」——一个用户一眼就能看出错的
    // 细节，因为它与系统里任何一个窗口都不一样。
    //
    // close 的红色只在**鼠标真的在按钮上**时出现（hovered 或 pressed 为
    // 真），鼠标不在上面时底色是 `kNoColor`，也就是整块透明——这正是
    // 第一条要求：「不 hover 进去不能变红」。
    Color hover = (role == "close") ? 0xFFC42B1C : 0xFFE5E5E5;
    if (role == "close" && pressed) hover = 0xFFB02318;
    if (role != "close" && pressed) hover = 0xFFD6D6D6;
    canvas.fillRoundRect(all, scale(borderRadius), hover);
  } else if (enabled && (hovered || pressed) && !explicitTransparent_) {
    // 覆盖层用带 alpha 的颜色，GDI+ 会与底下的标题栏底色混合。
    // 按下比悬停深一档：没有这个差别，「点下去了吗」就没有答案。
    const Color overlay = pressed ? 0x28000000 : 0x14000000;
    canvas.fillRoundRect(all, scale(borderRadius), overlay);
  }

  // 前景色由 `effectiveForeground()` 决定（悬停时可能换色，见那里的注释）。
  // 这里只取一次，图标与文字用同一个。
  const Color ink = effectiveForeground();
  const Rect content = contentRect();
  Rect box = content;
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : fontSize + 4);
    box = placeIcon(canvas, *icon, iconPlacement, iconPixels, iconGap, content,
                    ink, dpi());
    // `iconPlacement == 0` 是「只画图标」：此时 placeIcon 已经把整个内容区
    // 给了图标、返回空矩形。继续往下走会用空矩形去 drawText——文本会被裁在
    // 一个零宽框里，看起来像「文字不见了但也没报错」。
    //
    // 系统按钮（role）走的就是这条路，所以它们在 XML 里连 text 都不用写。
    if (iconPlacement == 0) return;
  }
  if (text.empty()) return;
  canvas.drawText(text, box, ink, scale(fontSize), bold, textAlign);
}

// ── Input ──

Input::Input() {
  background = 0xFFFFFFFF;
  foreground = 0xFF202020;
  borderColor = 0xFFC8C8C8;
  borderWidth = 1;
  borderRadius = 6;
  paddingLeft = paddingRight = 10;
  paddingTop = paddingBottom = 7;
  minHeight = 34;
}

Size Input::measureSelf(const Size& available) {
  // 输入框自己不定宽：要么父给（match），要么用一个够用的默认值。
  return Size{available.width > 0 ? available.width : 160,
              native::lineHeight(scale(fontSize), bold)};
}

int Input::textWidth(const std::string& value) const {
  return native::measureText(value, scale(fontSize), bold).width;
}

int Input::caretOffset(std::size_t byteIndex) const {
  if (byteIndex == 0) return 0;
  if (byteIndex >= text.size()) return textWidth(text);
  return textWidth(text.substr(0, byteIndex));
}

void Input::ensureCaretVisible() {
  const Rect content = contentRect();
  const int room = content.width();
  if (room <= 0) {
    scroll_ = 0;
    return;
  }

  const int caretX = caretOffset(caret_);
  // 光标落在左边界外：把文本往右推回来看见它
  if (caretX < scroll_) {
    scroll_ = caretX;
  } else if (caretX > scroll_ + room) {
    // 光标在右边界外：让光标停在右边界内侧，于是文本整体左移
    scroll_ = caretX - room;
  }
  if (scroll_ < 0) scroll_ = 0;

  // 文本比框窄时不该有滚动量（否则删字之后左侧会留一条空白）
  const int total = textWidth(text);
  if (total <= room) {
    scroll_ = 0;
  } else {
    scroll_ = std::min(scroll_, total - room);
  }
}

void Input::placeCaretAt(int localX) {
  const Rect content = contentRect();
  // 局部坐标 → 文本坐标系（加上当前滚动量）
  const int target = localX - content.left + scroll_;
  // 逐码点累加，找第一个「中点越过 target」的位置。用中点而不是起点：
  // 点在一个字的右半边时光标应该跳到下一个字之前，这是所有编辑器的习惯。
  std::size_t best = 0;
  std::size_t at = 0;
  int previous = 0;
  while (at < text.size()) {
    const std::size_t next = nextCodepoint(text, at);
    const int edge = textWidth(text.substr(0, next));
    const int middle = (previous + edge) / 2;
    if (target < middle) {
      best = at;
      break;
    }
    best = next;
    previous = edge;
    at = next;
  }
  caret_ = best;
  ensureCaretVisible();
  invalidate();
}

void Input::setCaretToEnd() {
  caret_ = text.size();
  ensureCaretVisible();
  invalidate();
}

void Input::eraseRange(std::size_t begin, std::size_t end) {
  if (begin >= end || end > text.size()) return;
  text.erase(begin, end - begin);
  caret_ = begin;
  ensureCaretVisible();
  invalidate();
}

void Input::insertText(const std::string& utf8) {
  text.insert(caret_, utf8);
  caret_ += utf8.size();
  ensureCaretVisible();
  invalidate();
}

void Input::backspace() {
  if (caret_ == 0 || text.empty()) return;
  eraseRange(previousCodepoint(text, caret_), caret_);
}

void Input::eraseForward() {
  if (caret_ >= text.size()) return;
  eraseRange(caret_, nextCodepoint(text, caret_));
}

void Input::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const Rect content = contentRect();
  canvas.fillRoundRect(all, scale(borderRadius), background);
  if (borderColor != kNoColor && borderWidth > 0) {
    canvas.strokeRoundRect(all, scale(borderRadius),
                           std::max(1, scale(borderWidth)), borderColor);
  }
  if (content.isEmpty()) return;

  const int pixelSize = scale(fontSize);
  const int advance = textWidth(text);

  canvas.pushClip(content);
  if (advance > 0) {
    // 文本整体左移 scroll_ 像素：这个偏移与 ensureCaretVisible 用同一个量，
    // 否则光标会与字对不上。
    Rect box = content;
    box.left -= scroll_;
    box.right = box.left + advance + 2;
    canvas.drawText(text, box, foreground, pixelSize, bold, 0);
  }
  if (focused) {
    const int caretX = content.left + caretOffset(caret_) - scroll_;
    canvas.drawLine(caretX, content.top, caretX, content.bottom, std::max(1, scale(1)),
                    0xFF1E88E5);
  }
  canvas.popClip();
}

bool Input::dispatchKey(const std::string& key) {
  // 只在有焦点时响应：否则在别的控件上按退格会删掉这个框里的字。
  if (!focused) return false;

  if (key == "Backspace") {
    backspace();
    return true;
  }
  if (key == "Delete") {
    eraseForward();
    return true;
  }
  if (key == "Left") {
    caret_ = previousCodepoint(text, caret_);
    ensureCaretVisible();
    invalidate();
    return true;
  }
  if (key == "Right") {
    caret_ = nextCodepoint(text, caret_);
    ensureCaretVisible();
    invalidate();
    return true;
  }
  if (key == "Home") {
    caret_ = 0;
    ensureCaretVisible();
    invalidate();
    return true;
  }
  if (key == "End") {
    setCaretToEnd();
    return true;
  }
  // 回车不消费：让它冒泡到窗口，脚本通常把它当「确认」。
  return false;
}

bool Input::dispatchText(const std::string& utf8) {
  if (!focused || utf8.empty()) return false;
  // 过滤控制字符：换行由「回车」表达，不该被当成文本插进来。
  std::string filtered;
  filtered.reserve(utf8.size());
  for (char ch : utf8) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    if (byte < 0x20 || byte == 0x7F) continue;
    filtered.push_back(ch);
  }
  if (filtered.empty()) return false;
  insertText(filtered);
  return true;
}

}  // namespace ui
}  // namespace aipy
