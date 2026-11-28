// 脚本侧对象：把 View / Window / Painter 包成 kObject。
//
// ── 为什么每个控件都要包一层 ──
//
// 脚本里 `v.text = "hi"` 与 `box.add(v)` 必须都能写。kHost 只是一根不透明
// 指针，不能调方法、不能赋属性；kObject 带方法表 + 属性表，正好是「一个有
// 行为的宿主对象」。
//
// ── 为什么包装对象持有 shared_ptr ──
//
// `b = ui.button("ok"); box.add(b); b = None` —— 脚本丢掉 b 之后控件必须还在
// （它在 box 的子视图里）。父子树与包装对象各持一份 shared_ptr，指向同一个
// 实例。裸指针在这里必然悬垂。
//
// ── 属性表与 setter 的关系 ──
//
// 属性的名字在**这里**，语义在 `View::setProperty` / `Window::setProperty`。
// 为什么两处：VM 只认识「属性表」这个机制（`MethodTable::properties`），所以
// 表必须在绑定层；而「width = -2 是什么意思」属于控件语义，放在 view.cpp。
// 两边靠 `set` 返回 false 对上——表里有名字但语义层不认识时，当场报错而不是
// 静默失效。
#include "aipy/ui/ui.h"

#include "aipy/vm.h"

#include <new>

namespace aipy {
namespace ui {
namespace {

// ── 包装载荷 ──

struct ViewBox {
  ViewPtr view;
};

struct WindowBox {
  std::shared_ptr<Window> window;
};

struct PainterBox {
  std::shared_ptr<Painter> painter;
};

struct IconBox {
  IconPtr icon;
};

// 取 host。脚本可能把 None 传进来，而 VM 对 kObject 的方法调用不做类型检查
// （它只按名字转发），所以每个入口都得自己确认。
template <typename T>
T* boxOf(const Value& self) {
  const ObjectData* data = self.asObject();
  if (data == nullptr || data->host == nullptr) return nullptr;
  return static_cast<T*>(data->host);
}

ViewPtr viewOf(const Value& self) {
  ViewBox* box = boxOf<ViewBox>(self);
  if (box == nullptr) return ViewPtr();
  return box->view;
}

Canvas* canvasOf(const Value& self) {
  PainterBox* box = boxOf<PainterBox>(self);
  if (box == nullptr || !box->painter) return nullptr;
  return box->painter->canvas();
}

// ── 回调包装 ──
//
// 脚本传进来的是函数值，UI 线程同步调用。拿不到 Program 时（在脚本外调用）
// 直接跳过——报错也没有环境能交代。
Handler wrapHandler(const Value& fn) {
  if (!isFunction(fn) && !isBuiltinFunction(fn)) return Handler();
  return [fn](const Value& argument) {
    const vm::Program* program = vm::currentProgram();
    if (program == nullptr) return;
    const vm::Result result = vm::Machine().callValue(*program, fn, {argument});
    if (!result.failed) return;
    // 回调里抛出的异常不会向外传播：UI 线程不是脚本的调用栈，抛出去也没有
    // except 能接。报出来是唯一能做的事。
    diagnose("ui: callback failed: " + result.error);
  };
}

// ── 属性表的通用形状 ──
//
// 每一项只记名字，读写都转发到 `View::setProperty` / `getProperty`。为什么
// 不给每个属性写独立的 get/set 函数：那会让「加一个属性」变成改四个地方
// （字段、setProperty、getProperty、这里），而四处不同步时的症状是「属性写
// 得进但读不出来」——最难查的一类。
#define AIPY_UI_PROP(NAME)                                                  \
  {                                                                         \
    NAME, [](const Value& self) { return readViewProp(self, NAME); },        \
        [](const Value& self, const Value& value) {                         \
          writeViewProp(self, NAME, value);                                 \
        }                                                                   \
  }

Value readViewProp(const Value& self, const char* name) {
  ViewPtr view = viewOf(self);
  if (!view) return Value();
  return view->getProperty(name);
}

void writeViewProp(const Value& self, const char* name, const Value& value) {
  ViewPtr view = viewOf(self);
  if (!view) return;
  if (!view->setProperty(name, value)) {
    // 走 diagnose 而不是静默：`v.dragabel = True` 拼错了必须当场看见，
    // 否则现象是「设了没生效」。
    diagnose(std::string("ui: ") + view->kind() + " 没有属性 '" + name + "'");
  }
}

// 事件属性（`v.on_click = fn`）需要单独的读写：它们不在 setProperty 的
// switch 里（那边只处理数据字段）。
//
// 名字带 `on_` 前缀，与 C++ 字段 `onClick` 对得上，也和 AiUI / tkinter 的习惯
// 一致。写成 `v.click = fn` 会与「点击事件本身」混淆——那是一个发生过的动作，
// 不是一个可赋值的槽。
bool setViewHandler(const ViewPtr& view, const std::string& name, const Value& fn) {
  const Handler handler = wrapHandler(fn);
  if (name == "on_click") {
    view->onClick = handler;
  } else if (name == "on_mouse_down") {
    view->onMouseDown = handler;
  } else if (name == "on_mouse_up") {
    view->onMouseUp = handler;
  } else if (name == "on_mouse_move") {
    view->onMouseMove = handler;
  } else if (name == "on_mouse_leave") {
    view->onMouseLeave = handler;
  } else if (name == "on_key") {
    view->onKey = handler;
  } else if (name == "on_paint") {
    view->onPaint = handler;
  } else {
    return false;
  }
  return true;
}

#define AIPY_UI_HANDLER_PROP(NAME)                                          \
  {                                                                         \
    NAME, nullptr, [](const Value& self, const Value& value) {              \
      ViewPtr view = viewOf(self);                                          \
      if (!view) return;                                                    \
      if (!isFunction(value) && !isBuiltinFunction(value) && !value.isNone()) { \
        diagnose("ui: " NAME " 需要一个函数");                               \
        return;                                                              \
      }                                                                      \
      setViewHandler(view, NAME, value);                                     \
    }                                                                        \
  }

const PropertyEntry kViewProperties[] = {
    AIPY_UI_PROP("text"),
    AIPY_UI_PROP("id"),
    AIPY_UI_PROP("width"),
    AIPY_UI_PROP("height"),
    AIPY_UI_PROP("x"),
    AIPY_UI_PROP("y"),
    AIPY_UI_PROP("min_width"),
    AIPY_UI_PROP("min_height"),
    AIPY_UI_PROP("padding"),
    AIPY_UI_PROP("padding_left"),
    AIPY_UI_PROP("padding_top"),
    AIPY_UI_PROP("padding_right"),
    AIPY_UI_PROP("padding_bottom"),
    AIPY_UI_PROP("margin"),
    AIPY_UI_PROP("margin_left"),
    AIPY_UI_PROP("margin_top"),
    AIPY_UI_PROP("margin_right"),
    AIPY_UI_PROP("margin_bottom"),
    AIPY_UI_PROP("weight"),
    AIPY_UI_PROP("orientation"),
    AIPY_UI_PROP("align"),
    AIPY_UI_PROP("background"),
    AIPY_UI_PROP("foreground"),
    // 悬停时换的前景色。底色一变前景就可能看不清（红底 + 深色叉），
    // 而这种搭配算不出来，只能显式声明。
    AIPY_UI_PROP("hover_foreground"),
    // 这一帧真正用来画文字/图标的颜色（悬停时会换）。只读：它是算出来的
    // 结果。为什么暴露它——悬停变色这种事脚本层没法验像素（没有截图能力），
    // 能断言的只有「算出来的颜色对不对」，而 drawSelf 画的就是这一个值。
    {"ink", [](const Value& self) { return readViewProp(self, "ink"); }, nullptr},
    AIPY_UI_PROP("border_color"),
    AIPY_UI_PROP("border_width"),
    AIPY_UI_PROP("border_radius"),
    AIPY_UI_PROP("font_size"),
    AIPY_UI_PROP("bold"),
    AIPY_UI_PROP("text_align"),
    AIPY_UI_PROP("visible"),
    AIPY_UI_PROP("enabled"),
    // 交互状态（只读）：`win.mouse_move()` 之后能断言的就是这几个。
    // set 传 nullptr —— 它们是事件分发的产物，脚本改不了（改了也会被下一次
    // 鼠标移动覆盖，那比「报错」更让人困惑）。
    {"hovered", [](const Value& self) { return readViewProp(self, "hovered"); },
     nullptr},
    {"pressed", [](const Value& self) { return readViewProp(self, "pressed"); },
     nullptr},
    {"focused", [](const Value& self) { return readViewProp(self, "focused"); },
     nullptr},
    // ── 系统行为：本库存在的理由 ──
    AIPY_UI_PROP("dragable"),
    AIPY_UI_PROP("resize"),
    AIPY_UI_PROP("role"),
    // ── 图标 ──
    AIPY_UI_PROP("icon"),
    AIPY_UI_PROP("icon_size"),
    AIPY_UI_PROP("icon_gap"),
    AIPY_UI_PROP("icon_placement"),
    // ── 只读几何 ──
    {"bounds", [](const Value& self) {
       ViewPtr view = viewOf(self);
       if (!view) return Value();
       const Rect box = view->absoluteBounds();
       Value::List out;
       out.push_back(Value(static_cast<long long>(box.left)));
       out.push_back(Value(static_cast<long long>(box.top)));
       out.push_back(Value(static_cast<long long>(box.right)));
       out.push_back(Value(static_cast<long long>(box.bottom)));
       return Value::list(std::move(out));
     },
     nullptr},
    {"kind", [](const Value& self) {
       ViewPtr view = viewOf(self);
       if (!view) return Value();
       return Value(std::string(view->kind()));
     },
     nullptr},
    // ── 事件属性 ──
    AIPY_UI_HANDLER_PROP("on_click"),
    AIPY_UI_HANDLER_PROP("on_mouse_down"),
    AIPY_UI_HANDLER_PROP("on_mouse_up"),
    AIPY_UI_HANDLER_PROP("on_mouse_move"),
    AIPY_UI_HANDLER_PROP("on_mouse_leave"),
    AIPY_UI_HANDLER_PROP("on_key"),
    AIPY_UI_HANDLER_PROP("on_paint"),
    {nullptr, nullptr, nullptr},
};

#undef AIPY_UI_PROP
#undef AIPY_UI_HANDLER_PROP

// ── View 的方法 ──

Value viewAdd(const Value& self, const Value* args, int count) {
  ViewPtr view = viewOf(self);
  if (!view || count < 1) return Value(false);
  ViewPtr child = unwrapView(args[0]);
  if (!child) {
    diagnose("ui.add: 参数不是 view");
    return Value(false);
  }
  view->add(child);
  // 返回子视图本身：脚本可以链着写 `box.add(ui.button("ok"))`
  return args[0];
}

Value viewRemove(const Value& self, const Value* args, int count) {
  ViewPtr view = viewOf(self);
  if (!view || count < 1) return Value(false);
  ViewPtr child = unwrapView(args[0]);
  if (!child) return Value(false);
  return Value(view->remove(child));
}

Value viewClear(const Value& self, const Value*, int) {
  ViewPtr view = viewOf(self);
  if (view) view->clearChildren();
  return Value();
}

Value viewFind(const Value& self, const Value* args, int count) {
  ViewPtr view = viewOf(self);
  if (!view || count < 1) return Value();
  ViewPtr hit = view->find(args[0].toString());
  if (!hit) return Value();
  return wrapView(hit);
}

// `v.on("click", fn)` —— 与 `v.on_click = fn` 是同一件事的两种写法。
//
// 为什么要两种：属性写法短、适合构建界面时一次配好；方法写法适合动态换回调。
// 两者都能用，没有「正确写法」。
Value viewOn(const Value& self, const Value* args, int count) {
  ViewPtr view = viewOf(self);
  if (!view || count < 2) return Value(false);
  if (!isFunction(args[1]) && !isBuiltinFunction(args[1])) {
    diagnose("ui.on: 第二个参数不是函数");
    return Value(false);
  }
  const std::string name = args[0].toString();
  if (!setViewHandler(view, name, args[1])) {
    diagnose("ui.on: 没有事件 '" + name + "'");
    return Value(false);
  }
  return Value(true);
}

Value viewInvalidate(const Value& self, const Value*, int) {
  ViewPtr view = viewOf(self);
  if (view) view->invalidate();
  return Value();
}

Value viewChildCount(const Value& self, const Value*, int) {
  ViewPtr view = viewOf(self);
  if (!view) return Value(0LL);
  return Value(static_cast<long long>(view->children().size()));
}

const MethodEntry kViewMethods[] = {
    {"add", &viewAdd},
    {"remove", &viewRemove},
    {"clear", &viewClear},
    {"find", &viewFind},
    {"on", &viewOn},
    {"invalidate", &viewInvalidate},
    {"child_count", &viewChildCount},
    {nullptr, nullptr},
};

const MethodTable kViewTable = {kViewMethods, kViewProperties};

void destroyViewBox(void* host) { delete static_cast<ViewBox*>(host); }

// ── Window ──

std::shared_ptr<Window> windowOf(const Value& self) {
  WindowBox* box = boxOf<WindowBox>(self);
  if (box == nullptr) return std::shared_ptr<Window>();
  return box->window;
}

Value readWindowProp(const Value& self, const char* name) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value();
  return window->getProperty(name);
}

void writeWindowProp(const Value& self, const char* name, const Value& value) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return;
  if (!window->setProperty(name, value)) {
    diagnose(std::string("ui: window 没有属性 '") + name + "'");
  }
}

#define AIPY_UI_WINDOW_PROP(NAME)                                           \
  {                                                                         \
    NAME, [](const Value& self) { return readWindowProp(self, NAME); },      \
        [](const Value& self, const Value& value) {                         \
          writeWindowProp(self, NAME, value);                               \
        }                                                                   \
  }

// 窗口事件：参数形状与 View 不同（on_close 收 None，on_resize 收 [w, h]）。
bool setWindowHandler(const std::shared_ptr<Window>& window, const std::string& name,
                      const Value& fn) {
  const Handler handler = wrapHandler(fn);
  if (name == "close") {
    window->onClose = handler;
  } else if (name == "resize") {
    window->onResize = handler;
  } else if (name == "key") {
    window->onKey = handler;
  } else {
    return false;
  }
  return true;
}

const PropertyEntry kWindowProperties[] = {
    AIPY_UI_WINDOW_PROP("title"),
    AIPY_UI_WINDOW_PROP("background"),
    AIPY_UI_WINDOW_PROP("system_frame"),
    AIPY_UI_WINDOW_PROP("edgeless"),
    AIPY_UI_WINDOW_PROP("icon"),
    AIPY_UI_WINDOW_PROP("resizable"),
    AIPY_UI_WINDOW_PROP("minimizable"),
    AIPY_UI_WINDOW_PROP("maximizable"),
    AIPY_UI_WINDOW_PROP("width"),
    AIPY_UI_WINDOW_PROP("height"),
    AIPY_UI_WINDOW_PROP("min_width"),
    AIPY_UI_WINDOW_PROP("min_height"),
    {"close", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isFunction(value) && !isBuiltinFunction(value) && !value.isNone()) {
         diagnose("ui: window.close 需要一个函数");
         return;
       }
       setWindowHandler(window, "close", value);
     }},
    {"resize", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isFunction(value) && !isBuiltinFunction(value) && !value.isNone()) {
         diagnose("ui: window.resize 需要一个函数");
         return;
       }
       setWindowHandler(window, "resize", value);
     }},
    {"key", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isFunction(value) && !isBuiltinFunction(value) && !value.isNone()) {
         diagnose("ui: window.key 需要一个函数");
         return;
       }
       setWindowHandler(window, "key", value);
     }},
    {nullptr, nullptr, nullptr},
};

#undef AIPY_UI_WINDOW_PROP

Value windowSetContent(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 1) return Value(false);
  ViewPtr root = unwrapView(args[0]);
  if (!root) {
    diagnose("ui: set_content 的参数不是 view");
    return Value(false);
  }
  window->setContent(root);
  return Value(true);
}

Value windowFind(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 1) return Value();
  ViewPtr hit = window->find(args[0].toString());
  if (!hit) return Value();
  return wrapView(hit);
}

Value windowShow(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->show());
}

Value windowCreate(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->create());
}

Value windowClose(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->close();
  return Value();
}

Value windowOn(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  if (!isFunction(args[1]) && !isBuiltinFunction(args[1])) {
    diagnose("ui: window.on 的第二个参数不是函数");
    return Value(false);
  }
  const std::string name = args[0].toString();
  if (!setWindowHandler(window, name, args[1])) {
    diagnose("ui: window.on 没有事件 '" + name + "'");
    return Value(false);
  }
  return Value(true);
}

Value windowAfter(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  if (!isFunction(args[1]) && !isBuiltinFunction(args[1])) {
    diagnose("ui: after 的第二个参数不是函数");
    return Value(false);
  }
  window->after(static_cast<int>(args[0].toInt()), wrapHandler(args[1]));
  return Value(true);
}

Value windowInvalidate(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->invalidate();
  return Value();
}

Value windowClientSize(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value();
  const Size size = window->clientSize();
  Value::List out;
  out.push_back(Value(static_cast<long long>(size.width)));
  out.push_back(Value(static_cast<long long>(size.height)));
  return Value::list(std::move(out));
}

// `win.hit_test(x, y)` → "client" / "caption" / "maximize" / ...
//
// 这是「属性真的接管了系统行为」的可验证形式。自动化测试点不动鼠标，但它
// 可以问「这个坐标现在归谁」：把 `dragable` 设成 True 之后同一个坐标必须
// 从 "client" 变成 "caption"，那就是整条链路（属性表 → View::resolveHit →
// 系统命中码）都通的证据。
Value windowHitTest(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value();
  const int x = static_cast<int>(args[0].toInt());
  const int y = static_cast<int>(args[1].toInt());
  return Value(std::string(hitName(window->hitTest(x, y))));
}

// `win.layout()` —— 立即排布一次，之后 `bounds` 才有值。
Value windowLayout(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->layoutNow();
  return Value();
}

// ── 事件注入：`win.mouse_down(x, y)` / `win.key_down("Backspace")` ──
//
// 为什么脚本需要手动喂事件：自动化里没有鼠标，而「输入框能打字」这类行为
// 只有真的收过按键才成立。这组入口同时也是无障碍与自动化工具的操作通道——
// 它们不是「测试专用」，是窗口本来就有的那套投递函数（平台层用的同一批）。
//
// 参数传错就报错，不静默：喂错事件却看不出问题，比根本不喂更难查。
Value windowMouseDown(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  window->mouseDown(static_cast<int>(args[0].toInt()),
                    static_cast<int>(args[1].toInt()));
  return Value(true);
}

Value windowMouseUp(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  window->mouseUp(static_cast<int>(args[0].toInt()),
                  static_cast<int>(args[1].toInt()));
  return Value(true);
}

Value windowMouseMove(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  window->mouseMove(static_cast<int>(args[0].toInt()),
                    static_cast<int>(args[1].toInt()));
  return Value(true);
}

// 返回 True 表示有视图消费了这个键。脚本据此判断「焦点在不在输入框」，
// 而不用去猜焦点状态。
Value windowKeyDown(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 1) return Value(false);
  return Value(window->keyDown(args[0].toString()));
}

Value windowTextInput(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 1) return Value(false);
  return Value(window->textInput(args[0].toString()));
}

Value windowFrameInsets(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value();
  const Rect insets = window->frameInsets();
  Value::List out;
  out.push_back(Value(static_cast<long long>(insets.left)));
  out.push_back(Value(static_cast<long long>(insets.top)));
  out.push_back(Value(static_cast<long long>(insets.right)));
  out.push_back(Value(static_cast<long long>(insets.bottom)));
  return Value::list(std::move(out));
}

// 窗口是否最大化。暴露的原因：`role="maximize"` 的图标要跟着它变，而
// 「图标换没换」在脚本层唯一能断言的就是这个状态位——它会真的去问系统
// （IsZoomed），不是库里记的一个布尔，所以双击标题栏、Win+↑ 这类入口
// 也覆盖得到。
Value windowMaximized(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->isMaximized());
}

Value windowToggleMaximize(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->toggleMaximize();
  return Value();
}

const MethodEntry kWindowMethods[] = {
    {"set_content", &windowSetContent},
    {"find", &windowFind},
    {"show", &windowShow},
    {"create", &windowCreate},
    {"close", &windowClose},
    {"on", &windowOn},
    {"after", &windowAfter},
    {"invalidate", &windowInvalidate},
    {"client_size", &windowClientSize},
    {"hit_test", &windowHitTest},
    // 非客户区四条边：hit_test 只走视图树，看不见原生边框，所以「无标题栏
    // 但边框还在」这条只能问它。窗口没建时返回 [0, 0, 0, 0]。
    {"frame_insets", &windowFrameInsets},
    // 最大化状态：`role="maximize"` 的图标跟着它变。脚本能读到它，
    // 测试才能断言「点了最大化之后图标真的换了」。
    {"maximized", &windowMaximized},
    {"toggle_maximize", &windowToggleMaximize},
    {"layout", &windowLayout},
    // 事件注入：自动化与无障碍工具走这里（平台层用的是同一批函数）。
    {"mouse_down", &windowMouseDown},
    {"mouse_up", &windowMouseUp},
    {"mouse_move", &windowMouseMove},
    {"key_down", &windowKeyDown},
    {"text_input", &windowTextInput},
    {nullptr, nullptr},
};

const MethodTable kWindowTable = {kWindowMethods, kWindowProperties};

void destroyWindowBox(void* host) { delete static_cast<WindowBox*>(host); }

// ── Painter ──
//
// 坐标全部是**本视图的局部坐标**，原点在左上角。所以「铺满自己」就是
// `p.fill_rect(0, 0, w, h)`（w/h 从 `v.bounds` 读出来再相减）。
//
// 全部参数按 (x, y, w, h, ...) 给而不是 (left, top, right, bottom)：脚本里
// 想写「宽 120 高 32」的时候，(x, y, w, h) 不用先算加法。

Rect rectOf(const Value* args, int offset) {
  const int x = static_cast<int>(args[offset + 0].toInt());
  const int y = static_cast<int>(args[offset + 1].toInt());
  const int w = static_cast<int>(args[offset + 2].toInt());
  const int h = static_cast<int>(args[offset + 3].toInt());
  return Rect{x, y, x + w, y + h};
}

Value painterFillRect(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 5) return Value();
  canvas->fillRect(rectOf(args, 0), colorFromValue(args[4]));
  return Value();
}

Value painterFillRoundRect(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 6) return Value();
  canvas->fillRoundRect(rectOf(args, 0), static_cast<int>(args[4].toInt()),
                        colorFromValue(args[5]));
  return Value();
}

Value painterStrokeRoundRect(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 7) return Value();
  canvas->strokeRoundRect(rectOf(args, 0), static_cast<int>(args[4].toInt()),
                          static_cast<int>(args[5].toInt()),
                          colorFromValue(args[6]));
  return Value();
}

Value painterLine(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 6) return Value();
  canvas->drawLine(static_cast<int>(args[0].toInt()),
                   static_cast<int>(args[1].toInt()),
                   static_cast<int>(args[2].toInt()),
                   static_cast<int>(args[3].toInt()),
                   static_cast<int>(args[4].toInt()), colorFromValue(args[5]));
  return Value();
}

Value painterEllipse(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 5) return Value();
  canvas->fillEllipse(rectOf(args, 0), colorFromValue(args[4]));
  return Value();
}

// `p.text(value, x, y, w, h, size, color, align)` —— w/h 给文本框，`align`
// 用 "left" / "center" / "right"。为什么不复用 View 的字段：painter 是「现在
// 画一次」，不该读控件的长期状态。
Value painterText(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 3) return Value();
  const std::string value = args[0].toString();
  const Rect box = count >= 5 ? rectOf(args, 1)
                              : Rect{static_cast<int>(args[1].toInt()),
                                     static_cast<int>(args[2].toInt()), 0, 0};
  const int size = count >= 6 ? static_cast<int>(args[5].toInt()) : 14;
  const Color color = count >= 7 ? colorFromValue(args[6]) : 0xFF202020;
  const std::string align = count >= 8 ? args[7].toString() : "left";
  const int mode = align == "center" ? 1 : (align == "right" ? 2 : 0);
  canvas->drawText(value, box, color, size, false, mode);
  return Value();
}

Value painterPushClip(const Value& self, const Value* args, int count) {
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || count < 4) return Value();
  canvas->pushClip(rectOf(args, 0));
  return Value();
}

Value painterPopClip(const Value& self, const Value*, int) {
  Canvas* canvas = canvasOf(self);
  if (canvas != nullptr) canvas->popClip();
  return Value();
}

const MethodEntry kPainterMethods[] = {
    {"fill_rect", &painterFillRect},
    {"fill_round_rect", &painterFillRoundRect},
    {"stroke_round_rect", &painterStrokeRoundRect},
    {"line", &painterLine},
    {"ellipse", &painterEllipse},
    {"text", &painterText},
    {"push_clip", &painterPushClip},
    {"pop_clip", &painterPopClip},
    {nullptr, nullptr},
};

// `p.width` / `p.height`：正在画的这块有多大（物理像素）。
//
// 只读：尺寸由布局决定，脚本改它没有意义——那会让「画出来的东西」与「布局
// 认为的尺寸」不一致，而症状是内容被裁掉一半。
const PropertyEntry kPainterProperties[] = {
    {"width",
     [](const Value& self) {
       PainterBox* box = boxOf<PainterBox>(self);
       if (box == nullptr || !box->painter) return Value(0LL);
       return Value(static_cast<long long>(box->painter->width()));
     },
     nullptr},
    {"height",
     [](const Value& self) {
       PainterBox* box = boxOf<PainterBox>(self);
       if (box == nullptr || !box->painter) return Value(0LL);
       return Value(static_cast<long long>(box->painter->height()));
     },
     nullptr},
    {nullptr, nullptr, nullptr},
};

const MethodTable kPainterTable = {kPainterMethods, kPainterProperties};

void destroyPainterBox(void* host) { delete static_cast<PainterBox*>(host); }

// ── Icon ──
//
// 图标对象在脚本侧只有只读属性：它造出来就不变（`ui.icon("close")` 的结果
// 是可复用的，多个控件共享同一个实例）。换图标是给控件赋一个**新** Icon，
// 而不是改旧的——那样共享才安全。
const PropertyEntry kIconProperties[] = {
    {"source",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value();
       return Value(std::string(box->icon->sourceName()));
     },
     nullptr},
    // 造它时用的名字（"close" / "logo.svg"）。`source` 分不出「方框」与
    // 「叠层方框」——两个都是 glyph——所以「最大化按钮的图标换没换」只能
    // 靠这个属性断言。
    {"name",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value();
       return Value(box->icon->name());
     },
     nullptr},
    {"width",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(0LL);
       return Value(static_cast<long long>(box->icon->intrinsicSize().width));
     },
     nullptr},
    {"height",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(0LL);
       return Value(static_cast<long long>(box->icon->intrinsicSize().height));
     },
     nullptr},
    {nullptr, nullptr, nullptr},
};

const MethodTable kIconTable = {nullptr, kIconProperties};

void destroyIconBox(void* host) { delete static_cast<IconBox*>(host); }

}  // namespace

// ── 对外：包装与解包 ──

Value wrapView(const ViewPtr& view) {
  if (!view) return Value();
  auto* box = new (std::nothrow) ViewBox{view};
  if (box == nullptr) return Value();
  return Value::object(box, &kViewTable, &destroyViewBox);
}

ViewPtr unwrapView(const Value& value) {
  const ObjectData* data = value.asObject();
  if (data == nullptr || data->table != &kViewTable) return ViewPtr();
  auto* box = static_cast<ViewBox*>(data->host);
  if (box == nullptr) return ViewPtr();
  return box->view;
}

Value wrapWindow(const std::shared_ptr<Window>& window) {
  if (!window) return Value();
  auto* box = new (std::nothrow) WindowBox{window};
  if (box == nullptr) return Value();
  return Value::object(box, &kWindowTable, &destroyWindowBox);
}

Value wrapPainter(const std::shared_ptr<Painter>& painter) {
  if (!painter) return Value();
  auto* box = new (std::nothrow) PainterBox{painter};
  if (box == nullptr) return Value();
  return Value::object(box, &kPainterTable, &destroyPainterBox);
}

Value wrapIcon(const IconPtr& icon) {
  if (!icon) return Value();
  auto* box = new (std::nothrow) IconBox{icon};
  if (box == nullptr) return Value();
  return Value::object(box, &kIconTable, &destroyIconBox);
}

IconPtr unwrapIcon(const Value& value) {
  const ObjectData* data = value.asObject();
  if (data == nullptr || data->table != &kIconTable) return IconPtr();
  auto* box = static_cast<IconBox*>(data->host);
  if (box == nullptr) return IconPtr();
  return box->icon;
}

// ── 构造 ──
//
// 一个 switch 而不是注册表：四个控件，名字就是类型，多一层间接没有收益。
// 未知类型返回空（调用方报错），不退回成 view——那样拼错 `ui.lable(...)` 会
// 静默得到一个能用的普通 view，症状是「文字不显示」。
ViewPtr createView(const std::string& kind) {
  if (kind == "view" || kind == "frame") return std::make_shared<View>();
  if (kind == "group" || kind == "linear") return std::make_shared<GroupView>();
  if (kind == "label") return std::make_shared<Label>();
  if (kind == "button") return std::make_shared<Button>();
  if (kind == "input") return std::make_shared<Input>();
  return ViewPtr();
}

std::shared_ptr<Window> createWindow() { return std::make_shared<Window>(); }

}  // namespace ui
}  // namespace aipy
