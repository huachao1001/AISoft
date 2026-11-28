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
#include "native.h"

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
  if (handle_ != nullptr) native::invalidate(handle_);
}

void Window::requestLayout() {
  impl_->dirty = true;
  invalidate();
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
  return content_->wantsPointer(windowX, windowY);
}

// ── 鼠标 ──

void Window::mouseDown(int windowX, int windowY) {
  if (!content_) return;
  // 焦点按「点在哪」转移：先找出命中链上第一个要吃焦点的视图，清空整棵树再
  // 把焦点给它。为什么从命中的叶子往上找：输入框放在容器里时，点是那个输入框，
  // 不是容器。
  const ViewPtr target = content_->hitTest(windowX, windowY);
  content_->clearFocus();
  for (View* probe = target.get(); probe != nullptr; probe = probe->parent()) {
    if (!probe->takesFocus()) continue;
    probe->focused = true;
    // 「光标落在第几个字」只有控件自己算得出来，所以给它局部横坐标。
    probe->focusAt(windowX - probe->absoluteBounds().left);
    break;
  }

  content_->dispatchMouseDown(windowX, windowY);
  invalidate();
}

void Window::mouseUp(int windowX, int windowY) {
  if (!content_) return;
  content_->dispatchMouseUp(windowX, windowY);
  invalidate();
}

void Window::mouseMove(int windowX, int windowY) {
  if (!content_) return;
  content_->dispatchMouseMove(windowX, windowY);
}

void Window::mouseLeave() {
  if (!content_) return;
  content_->dispatchMouseLeave();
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
  layoutIfNeeded();
  // 先铺窗口底色：视图树可能不全覆盖客户区（透明背景透出来的就是这一层）。
  canvas.fillRect(Rect{0, 0, impl_->width, impl_->height}, background);
  if (content_) content_->draw(canvas);
}

// ── 窗口事件 ──

void Window::dispatchClose() {
  if (onClose) {
    onClose(Value());
    return;
  }
  close();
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
    invalidate();
    return;
  }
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
  layoutIfNeeded();
  flushTimers();
  return true;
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
  if (name == "icon") {
    if (!icon) return Value();
    return wrapIcon(icon);
  }
  if (name == "resizable") return Value(resizable);
  if (name == "minimizable") return Value(minimizable);
  if (name == "maximizable") return Value(maximizable);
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
