// Window：一棵 View 树 + 一个原生窗口 + 消息循环。
//
// ── 这一层只做「平台无关的窗口语义」 ──
//
// 建 HWND、翻译消息、画进 GDI+ 全在 `native_win32.cpp`。这里只定义「窗口是
// 什么」：标题、初始尺寸、命中测试、事件投递、定时器、重画。
//
// 拆开的理由与 AiUI 的两层结构一样：换平台时替换 native_win32.cpp，这个文件
// 一行不动。而它承载的正是「属性驱动」的全部逻辑——哪个坐标交给系统拖动、
// 哪个交给控件——那部分跨平台是一样的。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

struct Window::Impl {
  // 客户区尺寸（物理像素）。平台层在 WM_SIZE 里写进来。
  int width = 0;
  int height = 0;
  int dpi = 96;
  bool open = false;
  bool shown = false;
  // 树需要在下一帧重排（尺寸变了、或从没排过）。
  bool dirty = true;

  struct Timer {
    unsigned id = 0;
    int milliseconds = 0;
    Handler fn;
    // false = 还没挂到系统上（窗口还没建好）
    bool armed = false;
  };
  std::vector<Timer> timers;
  unsigned nextTimerId = 1;

  // ── 脏矩形 ──
  //
  // 空矩形既可能表示没有待绘区域，也可能表示整窗待绘，合并时要区分。
  // 一旦需要整窗重画，同一帧后续的局部请求不能把它缩小。
  Rect dirtyArea{};
  bool fullRepaint = false;
};

Window::Window() : impl_(new Impl()) {}
Window::~Window() = default;

// ── 内容 ──

void Window::setContent(const ViewPtr& root) {
  if (content_ == root) return;
  if (content_) content_->detach();
  content_ = root;
  if (content_) {
    content_->attach(this);
    impl_->dirty = true;
  }
  invalidate();
}

ViewPtr Window::find(const std::string& id) const {
  if (!content_) return ViewPtr();
  return content_->find(id);
}

// ── 尺寸 / DPI ──

Size Window::clientSize() const { return Size{impl_->width, impl_->height}; }
int Window::dpi() const { return impl_->dpi; }
bool Window::isOpen() const { return impl_->open; }

Rect Window::frameInsets() const {
  if (handle_ == nullptr) return Rect{};
  int left = 0, top = 0, right = 0, bottom = 0;
  native::frameInsets(handle_, &left, &top, &right, &bottom);
  // 复用 Rect 装四条边（left / top / right / bottom 一一对应）。为什么
  // 不新造一个 Insets 类型：这四个数只在「验证边框还在」时读一次，多一个
  // 类型进 `ui.h` 是净负担。
  return Rect{left, top, right, bottom};
}

void Window::invalidate() {
  impl_->fullRepaint = true;
  impl_->dirtyArea = Rect{};
  if (handle_ != nullptr) native::invalidate(handle_);
}

void Window::invalidateRect(const Rect& area) {
  if (impl_->fullRepaint) return;
  if (area.isEmpty()) {
    invalidate();
    return;
  }
  if (!impl_->dirtyArea.isEmpty()) {
    // 并集：动画帧与状态栏文字可能落在同一帧里
    const int l = (std::min)(impl_->dirtyArea.left, area.left);
    const int t = (std::min)(impl_->dirtyArea.top, area.top);
    const int r = (std::max)(impl_->dirtyArea.right, area.right);
    const int b = (std::max)(impl_->dirtyArea.bottom, area.bottom);
    impl_->dirtyArea = Rect{l, t, r, b};
  } else {
    impl_->dirtyArea = area;
  }

  if (handle_ != nullptr) {
    // 只把并集那块挂成待重画，而不是整窗。
    //
    // 整窗标记会让「贴了脏区、认掉那一块」的局部重绘当场失效：剩下的部分
    // 立刻又成了待重画区，下一轮 `WM_PAINT` 把整窗重画一遍（实测每帧两遍，
    // cpu/frame 直接翻倍）。
    native::invalidateArea(handle_, impl_->dirtyArea.left,
                           impl_->dirtyArea.top, impl_->dirtyArea.right,
                           impl_->dirtyArea.bottom);
  }
}

void Window::processMessages() {
  if (handle_ == nullptr) return;
  native::processMessages(handle_);
}

void Window::requestLayout() {
  impl_->dirty = true;
  invalidate();
}

void Window::setImeCaret(int x, int y, int height) {
  if (handle_ != nullptr) native::setImeCaret(handle_, x, y, height);
}

void Window::layoutIfNeeded() {
  if (!impl_->dirty) return;
  impl_->dirty = false;
  if (!content_) return;
  // 根视图恒撑满客户区：它没有父容器可以对齐，wrap 毫无意义。
  content_->layout(Rect{0, 0, impl_->width, impl_->height});
}

void Window::layoutNow() {
  impl_->dirty = false;
  if (!content_) return;
  // 窗口还没建的时候尺寸是 0，那会让整棵树都排成零大小（`bounds` 全是 0，
  // 而脚本以为布局坏了）。退回初始尺寸——那正是窗口建好后会有的尺寸。
  int width = impl_->width;
  int height = impl_->height;
  if (width <= 0 || height <= 0) {
    const int dpi = impl_->dpi > 0 ? impl_->dpi : 96;
    width = static_cast<int>(static_cast<long long>(initialWidth) * dpi / 96);
    height = static_cast<int>(static_cast<long long>(initialHeight) * dpi / 96);
  }
  content_->layout(Rect{0, 0, width, height});
}

// ── 命中 ──

Hit Window::hitTest(int windowX, int windowY) {
  if (!content_) return Hit::kClient;
  return content_->resolveHit(windowX, windowY);
}

ViewPtr Window::hitView(int windowX, int windowY) {
  if (!content_) return ViewPtr();
  return content_->hitTest(windowX, windowY);
}

bool Window::wantsPointer(int windowX, int windowY) {
  if (!content_) return false;
  // 浮层盖在上面：它优先决定这个点归谁。
  if (overlay_ != nullptr) {
    auto* combo = dynamic_cast<ComboBox*>(overlay_);
    if (combo != nullptr && combo->overlayHit(windowX, windowY)) return true;
  }
  return content_->wantsPointer(windowX, windowY);
}

bool Window::hasArmedDrag() const {
  return content_ && content_->treeHasArmedDrag();
}

// ── 浮层 ──

void Window::setOverlay(View* overlay) {
  if (overlay_ == overlay) return;
  overlay_ = overlay;
  invalidate();
}

// ── 鼠标 ──

void Window::mouseDown(int windowX, int windowY, bool shift) {
  gestureShift_ = shift;
  // 浮层展开时先问它：点列表里的一行、点外面放弃选择，都由它决定。
  // 浮层收起时（overlayPress 返回 false）再走正常路径。
  if (overlay_ != nullptr) {
    auto* combo = dynamic_cast<ComboBox*>(overlay_);
    if (combo != nullptr && combo->overlayPress(windowX, windowY)) {
      invalidate();
      return;
    }
  }
  if (!content_) return;
  // 焦点按「点在哪」转移：先找出命中链上第一个要吃焦点的视图，清空整棵树再
  // 把焦点给它。为什么从命中的叶子往上找：输入框放在容器里时，点是那个输入框，
  // 不是容器。
  const ViewPtr target = content_->hitTest(windowX, windowY);
  content_->clearFocus();
  for (View* probe = target.get(); probe != nullptr; probe = probe->parent()) {
    if (!probe->takesFocus()) continue;
    probe->focused = true;
    // 多行输入需要纵坐标定位到点击的那一行，单行控件忽略 y。
    const Rect probeAbs = probe->absoluteBounds();
    probe->focusAtPoint(windowX - probeAbs.left, windowY - probeAbs.top);
    break;
  }

  content_->dispatchMouseDown(windowX, windowY);
  // 焦点刚变过：闪烁定时器要跟着起/停。
  updateCaretBlink();
  invalidate();
}

void Window::mouseUp(int windowX, int windowY) {
  if (!content_) return;
  content_->dispatchMouseUp(windowX, windowY);
  // 兜底结束残留手势：即使抬起被上层控件截走，也不能让选区继续跟随鼠标。
  content_->cancelGestures();
  invalidate();
}

void Window::rightClick(int windowX, int windowY) {
  if (!content_) return;
  content_->dispatchRightClick(windowX, windowY);
}

bool Window::doubleClick(int windowX, int windowY) {
  if (!content_) return false;
  gestureShift_ = false;
  // 双击也转移焦点：与按下同一条规则（点在输入框上双击 = 聚焦 + 全选）。
  // 交给 `dispatchDoubleClick` 之前先按命中链找焦点，否则「没先点一次就
  // 双击」时输入框还没拿到焦点，全选会落在空气上。
  const ViewPtr target = content_->hitTest(windowX, windowY);
  content_->clearFocus();
  for (View* probe = target.get(); probe != nullptr; probe = probe->parent()) {
    if (!probe->takesFocus()) continue;
    probe->focused = true;
    const Rect probeAbs = probe->absoluteBounds();
    probe->focusAtPoint(windowX - probeAbs.left, windowY - probeAbs.top);
    break;
  }
  const bool handled = content_->dispatchDoubleClick(windowX, windowY);
  updateCaretBlink();
  invalidate();
  return handled;
}

void Window::mouseMove(int windowX, int windowY) {
  if (overlay_ != nullptr) {
    auto* combo = dynamic_cast<ComboBox*>(overlay_);
    if (combo != nullptr) combo->overlayMove(windowX, windowY);
  }
  if (!content_) return;
  content_->dispatchMouseMove(windowX, windowY);
}

bool Window::continuesGestureOutsideWindow() const {
  return content_ && content_->treeContinuesGestureOutsideWindow();
}

// 指针离开整个窗口。跨窗口手势（拖选文字、拖滚动条/滑块）必须继续，
// 只清悬停；其他控件（按钮、页签、图片拖动等）保持原有行为：离开即取消。
void Window::pointerLeftWindow() {
  if (!content_) return;
  if (content_->treeContinuesGestureOutsideWindow()) {
    content_->clearHover();
    invalidate();
    return;
  }
  mouseLeave();
}

void Window::mouseLeave() {
  if (!content_) return;
  // ── 指针出窗口 = 离开当前控件（强制结束版）──
  //
  // 用于失去鼠标捕获、或被平台明确判定为移出窗口且当前没有跨窗口手势。
  // 只是清 hover 会留下按住的 select/drag 状态；所以先清 pressed，再让各
  // 控件清自己的手势，最后把悬停态全部拨掉。
  content_->dispatchMouseLeave();
  content_->cancelGestures();
  content_->clearHover();
  invalidate();
}

void Window::applyCursor(int windowX, int windowY) {
  if (!content_) return;
  // 从命中的叶子往上找：第一个**声明了**形状的视图说了算。为什么不是只看
  // 叶子：输入框里的文字、图标都是它自己画，命中的永远是输入框本身；但
  // 一个透明的覆盖层（比如加载遮罩）会把叶子换成它自己，那时应当继续往上
  // 找而不是退回箭头。
  const ViewPtr target = content_->hitTest(windowX, windowY);
  for (View* probe = target.get(); probe != nullptr; probe = probe->parent()) {
    if (probe->cursor.empty()) continue;
    native::setCursor(handle_, probe->cursor);
    return;
  }
  native::setCursor(handle_, "arrow");
}

bool Window::wheel(int windowX, int windowY, int delta) {
  if (!content_) return false;
  // 滚轮只送给指针底下那一条链：坐标跟着事件走（见 `View::dispatchWheel`），
  // 所以「鼠标停在空白处」不会滚到任何一个列表去。
  //
  // 沿父链往上走是必要的：指针可能落在列表里的某个子视图上（`ScrollView`
  // 可以有子视图），那个子视图自己不吃滚轮，于是轮到这个可滚的祖先。
  // 每一层都带坐标，所以往上走不会变成「顺便广播给兄弟」。
  const ViewPtr target = content_->hitTest(windowX, windowY);
  for (View* probe = target.get(); probe != nullptr; probe = probe->parent()) {
    if (probe->dispatchWheel(windowX, windowY, delta)) {
      // **不在这里 invalidate**：被吃掉滚轮的那个视图自己会标脏区
      // （`PhotoView` 标看图区、`ScrollView` 标自己）。这里无条件整窗重画
      // 会把它刚设好的脏区冲掉——滚轮那一帧于是永远整窗重画，而侧栏、
      // 工具栏、状态栏与缩放毫无关系。用户的感受是「滚轮按下去慢半拍」。
      return true;
    }
  }
  return false;
}

// ── 键盘 ──

bool Window::keyDown(const std::string& key) {
  if (content_ && content_->dispatchKey(key)) return true;
  if (!onKey) return false;
  Value::List arg;
  arg.push_back(Value(key));
  onKey(Value::list(std::move(arg)));
  return true;
}

bool Window::textInput(const std::string& utf8) {
  if (!content_) return false;
  return content_->dispatchText(utf8);
}

// ── 绘制 ──

void Window::paintInto(Canvas& canvas) {
  // 首帧和窗口缩放也可能由平台直接发起整窗绘制。先确定本帧范围，
  // 避免重新布局时子控件调整滚动位置，把画布裁成单栏。
  if (impl_->dirtyArea.isEmpty()) impl_->fullRepaint = true;
  layoutIfNeeded();
  // 局部重绘：先把绘制限制在脏区里。
  //
  // 只裁「画」这一步，整棵树仍然走一遍——每个视图自己 `pushClip`，
  // 落在脏区外的图元被外层这一刀切掉。这样「某个角落停在旧画面」不可能
  // 发生（脏区之外本来就不该有变化），而「这一帧只画图片那块」成立了。
  const bool clipped = hasClippedDraw();
  if (clipped) {
    canvas.pushClip(impl_->dirtyArea);
  }
  // 先铺窗口底色：视图树可能不全覆盖客户区（透明背景透出来的就是这一层）。
  // 内容透明窗口不铺底色：未绘制区域保持透明，由 DWM Acrylic 呈现模糊
  // 背景；`background` 这时只作为亚克力的着色色。
  if (!transparent) {
    canvas.fillRect(Rect{0, 0, impl_->width, impl_->height}, background);
  }
  if (content_) content_->draw(canvas);
  // 浮层最后画、用窗口坐标：它在整棵树之上（见 setOverlay 的注释）。
  if (overlay_ != nullptr) overlay_->drawOverlayAbsolute(canvas);
  if (clipped) canvas.popClip();
}

// 这一帧要贴回窗口的那一块。空 ⇒ 整窗。
Rect Window::dirtyAreaForPresent() const { return impl_->dirtyArea; }

bool Window::hasClippedDraw() const { return !impl_->dirtyArea.isEmpty(); }

Rect Window::clipDrawArea() const { return impl_->dirtyArea; }

void Window::clearDirtyArea() {
  impl_->fullRepaint = false;
  impl_->dirtyArea = Rect{};
}

// ── 窗口事件 ──

void Window::dispatchClose() {
  if (onClose) {
    onClose(Value());
    return;
  }
  close();
}

// 文件拖放：把路径表交给脚本回调。
//
// ── 为什么参数是一个列表而不是多次调用 ──
// 用户框选多个文件一起拖时，系统给的是一条消息带全部路径。拆开的话脚本
// 无法知道「这是同一批」，而「一并压缩」正是要靠那个判断。
void Window::dropFiles(const std::vector<std::string>& paths) {
  if (!onDrop) return;
  Value::List list;
  for (const std::string& path : paths) list.push_back(Value(path));
  onDrop(Value(std::move(list)));
}

void Window::dispatchResize(int width, int height) {
  impl_->width = width;
  impl_->height = height;
  impl_->dirty = true;
  if (onResize) {
    Value::List size;
    size.push_back(Value(static_cast<long long>(width)));
    size.push_back(Value(static_cast<long long>(height)));
    onResize(Value::list(std::move(size)));
  }
  invalidate();
}

void Window::dispatchDpi(int dpi) {
  if (dpi <= 0) return;
  if (impl_->dpi == dpi) return;
  impl_->dpi = dpi;
  // 设计值的换算比例变了：所有已缓存的排版（字号、行高、图标边长）都得作废。
  requestLayout();
}

// ── 系统按钮 ──
void Window::performRole(const std::string& role) {
  // 三个动作都走平台层：这里不认识「按下再松开才算点击」这类平台习惯，
  // 那属于 native_win32.cpp。
  if (role == "minimize") {
    minimize();
  } else if (role == "maximize") {
    toggleMaximize();
  } else if (role == "close") {
    dispatchClose();
  }
}

void Window::toggleMaximize() {
  if (handle_ != nullptr) native::toggleMaximize(handle_);
}

bool Window::isMaximized() const {
  if (handle_ == nullptr) return false;
  return native::isMaximized(handle_);
}

void Window::minimize() {
  if (handle_ != nullptr) native::minimize(handle_);
}

// ── 定时器 ──

void Window::after(int milliseconds, const Handler& fn) {
  if (!fn) return;
  Impl::Timer timer;
  timer.id = impl_->nextTimerId++;
  timer.milliseconds = std::max(0, milliseconds);
  timer.fn = fn;
  // 已经建好窗口就立刻挂上；否则留在表里等 create 之后 flushTimers。
  if (handle_ != nullptr) {
    native::setTimer(handle_, timer.id, timer.milliseconds);
    timer.armed = true;
  }
  impl_->timers.push_back(std::move(timer));
}

void Window::flushTimers() {
  if (handle_ == nullptr) return;
  for (Impl::Timer& timer : impl_->timers) {
    if (timer.armed) continue;
    native::setTimer(handle_, timer.id, timer.milliseconds);
    timer.armed = true;
  }
}

void Window::cancelTimers() {
  for (Impl::Timer& timer : impl_->timers) {
    if (timer.armed && handle_ != nullptr) native::killTimer(handle_, timer.id);
    timer.armed = false;
  }
  impl_->timers.clear();
}

void Window::timerFired(unsigned id) {
  // 一次性定时器：跑完就撤。反复触发的定时器会带来「什么时候取消」的问题，
  // 而脚本需要周期回调时再调一次 after 就够了（也更符合「延时任务」的心智）。
  for (auto it = impl_->timers.begin(); it != impl_->timers.end(); ++it) {
    if (it->id != id) continue;
    Handler fn = it->fn;
    if (it->armed && handle_ != nullptr) native::killTimer(handle_, it->id);
    impl_->timers.erase(it);
    // 先摘再跑：回调里可能调 after / cancelTimers，那时表必须已经干净。
    if (fn) fn(Value());
    // **不在这里 invalidate**：回调自己知道要重画哪一块（`View::invalidate`
    // 或 `invalidateSelf`）。这里无条件整窗重画会把回调刚设好的脏区冲掉，
    // 于是「每帧只画看图区」这件事在带定时器的动画上完全失效——实测
    // 帧间隔因此从 16ms 变成 28ms。
    return;
  }
}

void Window::frameTick() {
  // 排帧线程只负责「到点了」，派给谁由这里决定：表里**最早排的**那个一次性
  // 定时器。
  //
  // 为什么不是「所有短周期定时器都触发」：脚本每帧只排一个新定时器（回调里
  // 再 `after(16)`），所以正常情况下表里恰好一个。同时有两个短周期定时器时
  // （两份互不相干的小动画），让它们共用同一条到点消息会把这个节奏绑在一起，
  // 但它们本来就都是 16ms——同一个时钟正是它们想要的。
  //
  // 取「最早排的」而不是「间隔最短的」：`after` 的语义是「过这么久叫我」，
  // 表是按调用顺序压进去的，最早的就在最前面。
  Impl::Timer* chosen = nullptr;
  for (Impl::Timer& timer : impl_->timers) {
    if (timer.milliseconds > 0 && timer.milliseconds <= 60) {
      chosen = &timer;
      break;
    }
  }
  if (chosen == nullptr) return;
  const unsigned id = chosen->id;
  Handler fn = chosen->fn;
  // 先摘再跑：回调里会调 `after` 排下一帧，那时表必须已经干净。
  for (auto it = impl_->timers.begin(); it != impl_->timers.end(); ++it) {
    if (it->id != id) continue;
    impl_->timers.erase(it);
    break;
  }
  if (fn) fn(Value());
  // 同 `timerFired`：不在这里无条件整窗重画。回调知道该画哪一块。
}

bool Window::hasFrameTimer() const {
  for (const Impl::Timer& timer : impl_->timers) {
    if (timer.milliseconds > 0 && timer.milliseconds <= 60) return true;
  }
  return false;
}

// ── 光标闪烁 ──
//
// 530ms 是 Windows 默认的 blink rate（`GetCaretBlinkTime()` 在多数机器上
// 返回 530）。不读它而写死，是因为这个库的观感要与系统一致，而系统那个值
// 可被用户改；跟它走意味着同一个人在两个界面里看到的节奏一样。
//
// 起停由窗口层管：每次焦点变化后调 `updateCaretBlink()`，它现问一遍树
// 「还有没有人要闪」。没有就立刻撤掉定时器——每 530ms 醒了重画整窗却什么
// 都没变，那是纯粹的白烧。

constexpr int kCaretBlinkMs = 530;
constexpr unsigned kCaretBlinkTimerId = 0xFFFF;  // 与 after 分配的 id 不重叠

void Window::updateCaretBlink() {
  if (handle_ == nullptr) return;
  const bool needed = content_ != nullptr && content_->anyCaretBlink();
  if (needed && blinkTimer_ == 0) {
    blinkTimer_ = kCaretBlinkTimerId;
    native::setTimer(handle_, blinkTimer_, kCaretBlinkMs);
  } else if (!needed && blinkTimer_ != 0) {
    native::killTimer(handle_, blinkTimer_);
    blinkTimer_ = 0;
  }
}

void Window::caretBlinkTick() {
  if (!content_) return;
  // 只翻**真的有焦点**的那些视图。树里可能有多个（一个容器里两个输入框），
  // 全部翻一遍是最简单的正确做法——实际上同时只能有一个拿到焦点。
  content_->toggleCaretBlinkAll();
  invalidate();
}
// ── 生命周期 ──

bool Window::create() {
  if (impl_->open) return true;
  if (!native::createWindow(this)) return false;
  impl_->open = true;
  if (content_) content_->attach(this);

  int w = 0;
  int h = 0;
  int d = 96;
  native::clientSize(handle_, &w, &h, &d);
  impl_->width = w;
  impl_->height = h;
  impl_->dpi = d;
  impl_->dirty = true;
  // owner 可能在建窗之前就赋过了（脚本先写属性再 present）。那时没有 HWND
  // 可挂，所以这里补一次——`setProperty` 只处理建好之后的赋值。
  if (owner && owner->nativeHandle() != nullptr) {
    native::setOwner(handle_, owner->nativeHandle());
  }
  layoutIfNeeded();  flushTimers();
  // 焦点可能在 `create` 之前就设过了（脚本先 `mouse_down` 再 `show`），
  // 那时没有 HWND 可挂定时器。这里补一次，否则光标要等下一次点击才开始闪。
  updateCaretBlink();
  // 尺寸、DPI 与布局都就绪了，现在才让窗口出现并画第一帧。
  //
  // 顺序不能反：`createWindow` 内部不显示窗口，就是为了等这几行。早先在那里
  // 直接 `ShowWindow` + `UpdateWindow`，首帧按 96 DPI 排版，第二帧才用真实
  // DPI——用户看到「文字先小、刷一下变大」。
  native::markReady(handle_);
  return true;
}

// 见头文件里 `createHidden` 的注释：建 + 排布，但不显示。
bool Window::createHidden() {
  if (impl_->open) return true;
  if (!native::createWindow(this)) return false;
  impl_->open = true;
  if (content_) content_->attach(this);

  int w = 0;
  int h = 0;
  int d = 96;
  native::clientSize(handle_, &w, &h, &d);
  impl_->width = w;
  impl_->height = h;
  impl_->dpi = d;
  impl_->dirty = true;
  if (owner && owner->nativeHandle() != nullptr) {
    native::setOwner(handle_, owner->nativeHandle());
  }
  layoutIfNeeded();
  flushTimers();
  updateCaretBlink();
  // 到这里为止与 `create()` 一模一样，**只少**最后那句显示。隐藏时还不能
  // `markReady`：它同时置 `ready` 标志，而 `repaint` 靠这个标志决定画不画。
  // 提前置真会让后续的每次重画都往一张没显示过的位图上画。
  return true;
}

void Window::reveal() {
  if (handle_ == nullptr) return;
  native::markReady(handle_);
  impl_->shown = true;
}

bool Window::isVisible() const {
  // 问系统而不是自己记的 `shown`：`shown` 只在 show()/present() 两个入口写，
  // 而用户可以把窗口最小化、别的代码可以 ShowWindow。判据必须是真实状态。
  if (handle_ == nullptr) return false;
  return native::isWindowVisible(handle_);
}

bool Window::show() {
  if (!create()) return false;
  impl_->shown = true;
  // 先把句柄取出来：消息循环期间脚本可能调 `close()`，那会把 `handle_`
  // 清空（见 close 的注释）。
  void* handle = handle_;
  native::runLoop(handle);
  impl_->shown = false;
  // 循环退出 = 窗口已销毁。定时器全撤，避免回调打到已死的 HWND 上。
  cancelTimers();
  impl_->open = false;
  handle_ = nullptr;
  return true;
}

bool Window::showHidden() {
  if (!createHidden()) return false;
  void* handle = handle_;
  native::runLoop(handle);
  impl_->shown = false;
  cancelTimers();
  impl_->open = false;
  handle_ = nullptr;
  return true;
}

bool Window::present() {
  if (!create()) return false;
  impl_->shown = true;
  native::markReady(handle_);
  return true;
}

void Window::close() {
  if (handle_ == nullptr) return;
  void* handle = handle_;
  // 先摘句柄再销毁：`DestroyWindow` 是**同步**的，它会当场派发 WM_DESTROY，
  // 而那条路径上还可能跑到脚本回调。如果 handle_ 这时仍指向正在销毁的窗口，
  // 回调里任何一次 `invalidate()` 都会打到刚失效的 HWND 上。
  //
  // 摘掉之后 invalidate() 变成空操作，这比「查一次 IsWindow」更可靠——
  // 句柄值可能被系统复用给下一个窗口，`IsWindow` 会答「是」。
  handle_ = nullptr;
  impl_->open = false;
  native::closeWindow(handle);
}

// ── 属性 ──
//
// 与 View 同一分工：名字在 objects.cpp，语义在这里。
//
// `width` / `height` 在脚本里是两个意思：建窗口之前是「初始尺寸」，建好之后
// 是「当前尺寸」。这不是歧义——脚本读它是想知道现在多大，写它是想让它多大，
// 而「现在多大」在窗口存在时由系统说了算，所以读取走 clientSize，写入在
// 窗口已建好时调 SetWindowPos。这样 `win.width = 800` 在任何时刻都成立。

bool Window::setProperty(const std::string& name, const Value& value) {
  if (name == "title") {
    title = value.toString();
    if (handle_ != nullptr) native::setTitle(handle_, title);
  } else if (name == "background") {
    background = colorFromValue(value);
    if (transparent && handle_ != nullptr) native::applyFrame(handle_, this);
    invalidate();
  } else if (name == "system_frame") {
    // 改的是「要不要系统标题栏」，**不是**边框。窗口已建好时重算样式并让
    // 系统重发一次 WM_NCCALCSIZE，所以效果在同一行之后就可见——不必把设置
    // 挪到 show() 之前。顺序依赖正是属性驱动要消灭的东西。
    systemFrame = value.toBool();
    if (handle_ != nullptr) {
      native::applyFrame(handle_, this);
      requestLayout();
    }
  } else if (name == "edgeless") {
    edgeless = value.toBool();
    if (handle_ != nullptr) {
      native::applyFrame(handle_, this);
      requestLayout();
    }
  } else if (name == "transparent") {
    transparent = value.toBool();
    if (handle_ != nullptr) {
      native::applyFrame(handle_, this);
      requestLayout();
    }
  } else if (name == "icon") {
    if (value.type() == Value::Type::kObject) {
      icon = unwrapIcon(value);
    } else if (value.isNone()) {
      icon.reset();
    } else {
      std::string error;
      icon = Icon::create(value.toString(), &error);
      if (!icon) diagnose("ui: " + error);
    }
    if (handle_ != nullptr) {
      // 先把旧 HICON 摘下来，换新的，再销毁旧的——`setWindowIcon` 内部按
      // 这个顺序做（窗口若还持有已销毁的句柄，Alt+Tab 会读到野指针）。
      native::setWindowIcon(handle_, icon ? icon->platformHandle() : nullptr);
    }
  } else if (name == "resizable") {
    resizable = value.toBool();
    if (handle_ != nullptr) native::applyFrame(handle_, this);
  } else if (name == "fit_work_area") {
    fitWorkArea = value.toBool();
  } else if (name == "center_on_screen") {
    // 建窗时生效；窗口已经在显示时立刻挪一次——脚本可能先 show 再设它。
    centerOnScreen = value.toBool();
    if (centerOnScreen && handle_ != nullptr) {
      native::centerOnScreen(handle_);
    }
  } else if (name == "minimizable") {
    minimizable = value.toBool();
    if (handle_ != nullptr) native::applyFrame(handle_, this);
  } else if (name == "maximizable") {
    maximizable = value.toBool();
    if (handle_ != nullptr) native::applyFrame(handle_, this);
  } else if (name == "width") {
    initialWidth = std::max(1, static_cast<int>(value.toInt()));
  } else if (name == "height") {
    initialHeight = std::max(1, static_cast<int>(value.toInt()));
  } else if (name == "min_width") {
    minWidth = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "min_height") {
    minHeight = std::max(0, static_cast<int>(value.toInt()));
  } else if (name == "owner") {
    // 只认窗口对象与 None。赋一个别的类型时明确不生效，而不是静默忽略——
    // 「设了没反应」在这条上特别难查（窗口照常显示，只是不浮在宿主之上）。
    if (value.isNone()) {
      owner.reset();
    } else if (value.type() == Value::Type::kObject) {
      std::shared_ptr<Window> host = unwrapWindow(value);
      if (host && host.get() == this) {
        diagnose("ui: 窗口不能以自己为 owner");
      } else {
        owner = host;
      }
    } else {
      diagnose("ui: owner 需要一个窗口对象或 None");
      return false;
    }
    if (handle_ != nullptr) {
      void* hostHandle = nullptr;
      if (owner && owner->nativeHandle() != nullptr) {
        hostHandle = owner->nativeHandle();
      }
      native::setOwner(handle_, hostHandle);
    }
  } else if (name == "enabled") {
    enabled = value.toBool();
    if (handle_ != nullptr) native::setEnabled(handle_, enabled);
  } else {
    return false;
  }
  return true;
}

Value Window::getProperty(const std::string& name) const {
  if (name == "title") return Value(title);
  if (name == "background") return Value(formatColor(background));
  if (name == "system_frame") return Value(systemFrame);
  if (name == "edgeless") return Value(edgeless);
  if (name == "transparent") return Value(transparent);
  if (name == "icon") {
    if (!icon) return Value();
    return wrapIcon(icon);
  }
  if (name == "resizable") return Value(resizable);
  if (name == "minimizable") return Value(minimizable);
  if (name == "maximizable") return Value(maximizable);
  if (name == "enabled") return Value(enabled);
  if (name == "center_on_screen") return Value(centerOnScreen);
  if (name == "fit_work_area") return Value(fitWorkArea);
  // 窗口建好之后读的是真实尺寸（物理像素），否则是初始设计值。
  if (name == "width") {
    return Value(static_cast<long long>(impl_->open ? impl_->width : 0));
  }
  if (name == "height") {
    return Value(static_cast<long long>(impl_->open ? impl_->height : 0));
  }
  if (name == "min_width") return Value(static_cast<long long>(minWidth));
  if (name == "min_height") return Value(static_cast<long long>(minHeight));
  return Value();
}

}  // namespace ui
}  // namespace aipy
