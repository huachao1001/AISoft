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
#include "aipy/host.h"

#include <new>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace aipy {
namespace ui {
namespace {

// ── 包装载荷 ──

struct ViewBox {
  ViewPtr view;
};struct WindowBox {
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
//
// **绑定方法必须算可调用。** `view.on_click = self.on_action` 在 CPython 里
// 是最自然的写法，而 AiPy 的类方法本来就是「函数 + 接收者」（`descriptorValue`
// 造的就是绑定方法值）。早先这里只看 `isFunction`，于是那行赋值被拒成
// 「ui: on_click 需要一个函数」——症状是回调全部不触发，而报错文案指向
// 「你给的不是函数」，与实际原因（判定漏了一种可调用值）无关。
//
// 真正执行的地方（`callScript` → `Machine::callValue` → `callCallable`）本来
// 就认得绑定方法：它会先把 `boundMethodSelf` 塞进位置参数。所以这里只需把
// 判定补齐，调用路径一个字都不用改。
bool isCallable(const Value& fn) { return isCallableValue(fn); }
// 调一次脚本函数值；失败时报出来（UI 线程不是脚本调用栈，抛不出去）。
Value callScript(const Value& fn, const std::vector<Value>& args) {
  const vm::Program* program = vm::currentProgram();
  if (program == nullptr) return Value();
  const vm::Result result = vm::Machine().callValue(*program, fn, args);
  if (result.failed) {
    diagnose("ui: callback failed: " + result.error);
    return Value();
  }
  return result.value;
}

Handler wrapHandler(const Value& fn) {
  if (!isCallable(fn)) return Handler();
  return [fn](const Value& argument) { callScript(fn, {argument}); };
}

// ── 数据源回调 ──
//
// 与事件回调分开：它们有返回值，形状不同。见 `ui.h` 里那几个 `using` 的
// 注释——`Handler` 是「发生了某件事」，这几个是「问你要一个值」。
//
// 定义放在 `wrapView` 后面：行工厂 / 绑定回调要把 View 包成脚本对象，而那
// 两个符号在文件下半部分。声明在这里，定义在下面。

CountSource wrapCount(const Value& fn);
ItemSource wrapItem(const Value& fn);
RowFactory wrapRowFactory(const Value& fn);
RowBinder wrapRowBinder(const Value& fn);
RowRecycler wrapRowRecycler(const Value& fn);
DragPathSource wrapDragPathSource(const Value& fn);

// 把适配器实例的五个方法铺到列表的回调上。定义在文件下半部分（要用
// `attachAdapter` 里的 wrap*），声明在这里是为了属性表能引用它。
void attachAdapter(RecyclerView* list, const Value& adapter);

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
  if (auto* split = dynamic_cast<CodeView*>(view.get())) {
    if (std::strcmp(name, "left") == 0) return wrapView(split->leftPane());
    if (std::strcmp(name, "right") == 0) return wrapView(split->rightPane());
    if (std::strcmp(name, "splitter") == 0) return wrapView(split->splitter());
  }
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
  } else if (name == "on_wheel") {
    // 滚轮：看图类控件靠它做「滚轮缩放」。归一化由脚本决定（不同缩放曲线
    // 需要不同步进），这里只把原始增量与指针坐标交出去。
    view->onWheel = handler;
  } else if (name == "on_double_click") {
    view->onDoubleClick = handler;
  } else if (name == "on_right_click") {
    view->onRightClick = handler;
  } else if (name == "on_paint") {
    view->onPaint = handler;
  } else if (name == "on_change") {
    // 新控件的「值变了」回调都叫 on_change。它们各自是不同类、没有公共基类
    // 能放这个字段（OptionView / Slider / ComboBox / ChoiceCard 各有一个
    // onChange），所以这里按类型分派。
    //
    // 为什么不在 `View` 上放一个统一的 onChange：`View` 没有「值」这个概念，
    // 一个空白容器被赋了 on_change 只会得到一个永远不触发的回调——那正是
    // 「设了没生效」的典型形态。
    if (auto* option = dynamic_cast<OptionView*>(view.get())) {
      option->onChange = handler;
    } else if (auto* radios = dynamic_cast<RadioGroup*>(view.get())) {
      // 组级回调。放在 OptionView 之前无所谓（两者没有继承关系），但必须在
      // 后面那个 `else` 之前——漏掉它的话 `radios.on_change = fn` 会被报
      // 「radio_group 没有事件 'on_change'」，而组恰恰是最常挂回调的那个。
      radios->onChange = handler;
    } else if (auto* slider = dynamic_cast<Slider*>(view.get())) {
      slider->onChange = handler;
    } else if (auto* combo = dynamic_cast<ComboBox*>(view.get())) {
      combo->onChange = handler;
    } else if (auto* audio = dynamic_cast<AudioPlayer*>(view.get())) {
      audio->onChange = handler;
    } else if (auto* card = dynamic_cast<ChoiceCard*>(view.get())) {
      card->onChange = handler;
    } else if (auto* tabs = dynamic_cast<TabView*>(view.get())) {
      tabs->onChange = handler;
    } else if (auto* photo = dynamic_cast<PhotoView*>(view.get())) {
      photo->onChange = handler;
    } else if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
      editor->onChange = handler;
    } else if (auto* code = dynamic_cast<MarkdownCodeView*>(view.get())) {
      static_cast<CodeEditor&>(*code->leftPane()).onChange = handler;
    } else {
      return false;
    }
  } else if (name == "on_select") {
    // 「选中了某一项」：列表、树与面包屑。
    //
    // 树与列表都继承 `RecyclerView`，所以它们走第一条分支就够了——再写一个
    // `dynamic_cast<TreeView*>` 是死代码（永远轮不到），而重复分支将来会
    // 有一部分被人改掉、另一部分忘了改。
    if (auto* list = dynamic_cast<RecyclerView*>(view.get())) {
      list->onSelect = handler;
    } else if (auto* crumb = dynamic_cast<Breadcrumb*>(view.get())) {
      crumb->onSelect = handler;
    } else {
      return false;
    }
  } else if (name == "on_back") {
    auto* crumb = dynamic_cast<Breadcrumb*>(view.get());
    if (crumb == nullptr) return false;
    crumb->onBack = handler;
  } else if (name == "on_search") {
    // 面包屑条里的搜索框内容变化。与 `Input.on_input` 是同一件事，
    // 只是这个输入框是自绘在面包屑里的，不是独立控件。
    auto* crumb = dynamic_cast<Breadcrumb*>(view.get());
    if (crumb == nullptr) return false;
    crumb->onSearch = handler;
  } else if (name == "on_drag_start") {
    // 按住列表行拖出控件：回调返回要交给系统的磁盘路径列表（空列表表示
    // 这次不拖）。只有 RecyclerView 有「行」这个概念。
    auto* list = dynamic_cast<RecyclerView*>(view.get());
    if (list == nullptr) return false;
    list->onDragStart = wrapDragPathSource(fn);
  } else if (name == "on_activate") {
    // 「双击 / 回车打开」——与 on_select 分开：选择是移动光标，激活是执行。
    // 合成一个回调时，脚本没法让「点一下只高亮，双击才打开」。
    auto* list = dynamic_cast<RecyclerView*>(view.get());
    if (list == nullptr) return false;
    list->onActivate = handler;
  } else if (name == "on_expand") {
    // 树的一行**第一次**被展开：`(items 下标)`。真实文件树靠它懒加载子项
    // ——树的 `items` 只是「缩进 + 名字」，库不知道下一层有什么。
    auto* tree = dynamic_cast<TreeView*>(view.get());
    if (tree == nullptr) return false;
    tree->onExpand = handler;
  } else if (name == "on_hover") {
    // 列表 / 树 / 网格的项悬停变化：参数是可见行号，-1 = 不在任何项上。
    auto* list = dynamic_cast<RecyclerView*>(view.get());
    if (list == nullptr) return false;
    list->onHover = handler;
  } else if (name == "on_bind") {
    // 行视图被绑到一条数据上：`def bind(view, index, item)`。
    //
    // 这是 RecyclerView 的 `onBindViewHolder(holder, position)`。参数是三个
    // 而不是打包成一个事件对象——它不是一个「事件」，是「请把这条数据摊进
    // 这个行视图」。
    auto* list = dynamic_cast<RecyclerView*>(view.get());
    if (list == nullptr) return false;
    list->rowBinder = wrapRowBinder(fn);
  } else if (name == "on_recycle") {
    // 行视图滚出视口、即将被复用到别的行之前调一次：`def recycle(view, index)`。
    auto* list = dynamic_cast<RecyclerView*>(view.get());
    if (list == nullptr) return false;
    list->rowRecycler = wrapRowRecycler(fn);
  } else if (name == "on_input") {
    // 每次内容变化（打字、退格、粘贴）后一次。参数是完整的新文本——
    // 给增量没有意义：脚本要的几乎总是「当前值」。
    auto* field = dynamic_cast<Input*>(view.get());
    if (field == nullptr) return false;
    field->onInput = handler;
  } else if (name == "on_submit") {
    auto* field = dynamic_cast<Input*>(view.get());
    if (field == nullptr) return false;
    field->onSubmit = handler;
  } else if (name == "on_scroll") {
    auto* pane = dynamic_cast<CodePane*>(view.get());
    if (!pane) return false;
    pane->onScroll = handler;
  } else if (name == "on_link") {
    auto* code = dynamic_cast<MarkdownCodeView*>(view.get());
    auto* preview = dynamic_cast<MarkdownPreview*>(code ? code->rightPane().get() : view.get());
    if (preview == nullptr) return false;
    preview->onLink = handler;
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
      /* 判据与 wrapHandler 同一份（`isCallable`）：绑定方法也算。这里若各写 \
         一套，「方法能绑、函数能绑」就会在某条路径上不一致。 */             \
      if (!isCallable(value) && !value.isNone()) {                          \
        diagnose("ui: " NAME " 需要一个函数");                               \
        return;                                                              \
      }                                                                      \
      /* 控件类型不对时**报出来**而不是静默忽略：给一个 Label 赋 on_change， \
         现象是「回调永远不触发」，而那种 bug 只能靠读源码发现。 */         \
      if (!setViewHandler(view, NAME, value)) {                             \
        diagnose(std::string("ui: ") + view->kind() + " 没有事件 '" NAME    \
                 "'");                                                      \
      }                                                                     \
    }                                                                        \
  }

const PropertyEntry kViewProperties[] = {
    AIPY_UI_PROP("text"),
    AIPY_UI_PROP("id"),
    // 视图自己携带的整数标记。列表由脚本拼（一行一个视图），「这是第几项」
    // 只有脚本知道；`on_click` 又不给「点了哪个视图」。有了它，循环里写
    // `card.value = i`、回调里读 `ev.target` 之前先问一句就够。
    AIPY_UI_PROP("value"),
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
    // 悬停时的底色。透明标题栏上的系统按钮可借此压深灰底，避免显白。
    AIPY_UI_PROP("hover_background"),
    // 这一帧真正用来画文字/图标的颜色（悬停时会换）。只读：它是算出来的
    // 结果。为什么暴露它——悬停变色这种事脚本层没法验像素（没有截图能力），
    // 能断言的只有「算出来的颜色对不对」，而 drawSelf 画的就是这一个值。
    {"ink", [](const Value& self) { return readViewProp(self, "ink"); }, nullptr},
    AIPY_UI_PROP("border_color"),
    AIPY_UI_PROP("border_width"),
    AIPY_UI_PROP("border_radius"),
    AIPY_UI_PROP("font_size"),
    AIPY_UI_PROP("bold"),
    AIPY_UI_PROP("font_family"),
    // 这一帧真的画出去的文本（已按 `ellipsis` 截断）。只读：`ellipsis` 本身
    // 读回来永远是设的那个布尔值，判不出「有没有真的截」——而截断退化成硬裁
    // 时画面上只是「右边少半个字」，很难注意到。
    {"painted_text",
     [](const Value& self) { return readViewProp(self, "painted_text"); },
     nullptr},
    AIPY_UI_PROP("text_align"),
    AIPY_UI_PROP("visible"),
    AIPY_UI_PROP("enabled"),
    // 脚本自绘控件：手势进行中设为 True，指针移出窗口时继续接收移动/松开。
    AIPY_UI_PROP("hold_gesture"),
    // 命中时吸收鼠标移动/右键/滚轮，避免弹层下面的视图仍收到悬停或滚动。
    AIPY_UI_PROP("blocks_mouse"),
    // 交互状态（只读）：`win.mouse_move()` 之后能断言的就是这几个。
    // set 传 nullptr —— 它们是事件分发的产物，脚本改不了（改了也会被下一次
    // 鼠标移动覆盖，那比「报错」更让人困惑）。
    {"hovered", [](const Value& self) { return readViewProp(self, "hovered"); },
     nullptr},
    {"pressed", [](const Value& self) { return readViewProp(self, "pressed"); },
     nullptr},
    {"focused", [](const Value& self) { return readViewProp(self, "focused"); },
     nullptr},
    // 图标与文字这一帧真正落的位置（只读，判据用）。
    //
    // 为什么需要它们：`icon_gap` 读回来一直是对的，而「图标与文字间距太大」
    // 是**排版**的产物——图标贴左、文字在剩余区居中时，那段空白根本不是
    // gap。所以只能验这一帧真的画在哪：`text_box[0] - icon_box[2]` 就是肉眼
    // 看到的那段缝，它必须等于 `icon_gap`（缩放后）。
    {"icon_box", [](const Value& self) { return readViewProp(self, "icon_box"); },
     nullptr},
    {"text_box", [](const Value& self) { return readViewProp(self, "text_box"); },
     nullptr},
    // ── 系统行为：本库存在的理由 ──
    AIPY_UI_PROP("dragable"),
    AIPY_UI_PROP("resize"),
    // `resize` 的触发带宽度：0 = 整个视图都算。标题栏是同一个容器，既要能
    // 拖又要能抓上边缘，只能把缩放收窄成贴着那条边的一条带。
    //
    // 四边各一份：顶部是特殊位置（系统那条非客户区被划进了客户区，必须自己
    // 补），左右下仍由系统给，所以宽度常常不同。`resize_padding` 是四边同值
    // 的简写。
    AIPY_UI_PROP("resize_padding"),
    AIPY_UI_PROP("resize_padding_left"),
    AIPY_UI_PROP("resize_padding_top"),
    AIPY_UI_PROP("resize_padding_right"),
    AIPY_UI_PROP("resize_padding_bottom"),
    AIPY_UI_PROP("role"),
    // 指针形状："" / "arrow" / "text" / "hand"。输入框默认 "text"，
    // 行内按钮（尾部图标、面包屑）用 "hand"。
    AIPY_UI_PROP("cursor"),
    // ── 图标 ──
    AIPY_UI_PROP("icon"),
    AIPY_UI_PROP("icon_size"),
    AIPY_UI_PROP("icon_gap"),
    AIPY_UI_PROP("icon_placement"),
    // 按钮外观样式（outline / primary / subtle / flat / ghost）。
    // 为什么是 View 的表而不是单独的 Button 表：属性表一张就够——所有视图
    // 共用一个表，子类在自己的 `setProperty` 里拦。把表拆成「每种控件一张」
    // 会让包装层多一次查表分派，而收益只是「错名字的报错更准」。
    AIPY_UI_PROP("style"),
    AIPY_UI_PROP("href"),
    // ── 主题 ──
    AIPY_UI_PROP("theme"),
    // 文本溢出时用 "…" 而不是硬裁（列表行、下拉框、面包屑必须开）。
    AIPY_UI_PROP("ellipsis"),
    // ── 勾选 / 单选 ──
    AIPY_UI_PROP("checked"),
    AIPY_UI_PROP("radio"),
    AIPY_UI_PROP("box_size"),
    AIPY_UI_PROP("gap"),
    AIPY_UI_PROP("row_gap"),
    AIPY_UI_PROP("checked_index"),
    // ── 进度 / 滑块 ──
    AIPY_UI_PROP("value"),
    AIPY_UI_PROP("indeterminate"),
    // 不定态进度条的相位（0..1）。库不开定时器，动画由脚本推进，所以这个
    // 属性必须可读可写——只写不读的话脚本没法写 `p.phase = (p.phase+0.04)%1`。
    AIPY_UI_PROP("phase"),
    AIPY_UI_PROP("track_height"),
    AIPY_UI_PROP("thumb_radius"),
    // ── 下拉 / 列表 / 面包屑 ──
    AIPY_UI_PROP("items"),
    AIPY_UI_PROP("segments"),
    AIPY_UI_PROP("selected"),
    AIPY_UI_PROP("cue"),
    AIPY_UI_PROP("row_height"),
    // 主轴方向项与项之间的间距。横向列表里它就是「项之间的距离」。
    AIPY_UI_PROP("row_gap"),
    AIPY_UI_PROP("pad_x"),
    // 网格：交叉轴上一排放几项。列表上设它没有意义（永远是 1 列），所以
    // `GridView` 自己截住这个名字；属性表在这里登记是因为表是全库共用的。
    AIPY_UI_PROP("columns"),
    // 只读：主轴上的排数（`ceil(count / columns)`）。网格的滚动范围按它算，
    // 所以「滚到底能不能看到最后一项」这条断言要拿它对。
    AIPY_UI_PROP("rows"),
    // ── 滚动（ScrollView 及其子类）──
    //
    // `scroll` / `scroll_x` 可读写：脚本要「滚到某处」是常见需求（点了按钮
    // 把某一行带到视野里），而只读的话它只能靠 `selected` 这类间接手段。
    AIPY_UI_PROP("scroll"),
    AIPY_UI_PROP("scroll_x"),
    // 只读：内容尺寸、两个方向能不能滚、滚动条此刻画没画。
    //
    // 为什么把它们露出来：滚动条是浮层，脚本截不到图，「条子到底在哪、多长」
    // 只能靠 `scrollbar` 那个矩形断言。而 `content_height` 与 `scrollable`
    // 是「内容真的溢出了」的可断言形式——靠肉眼看窗口是验不出来的。
    {"scrollable", [](const Value& self) { return readViewProp(self, "scrollable"); },
     nullptr},
    {"scrollable_x",
     [](const Value& self) { return readViewProp(self, "scrollable_x"); }, nullptr},
    {"scrollbar_visible",
     [](const Value& self) { return readViewProp(self, "scrollbar_visible"); },
     nullptr},
    // 横向条的显隐。两个方向的溢出是独立的两件事，合成一个布尔值时「纵向
    // 浮出来了」会让横向的断言假通过。
    {"hscrollbar_visible",
     [](const Value& self) { return readViewProp(self, "hscrollbar_visible"); },
     nullptr},
    {"scrollbar", [](const Value& self) { return readViewProp(self, "scrollbar"); },
     nullptr},
    {"scrollbar_x",
     [](const Value& self) { return readViewProp(self, "scrollbar_x"); }, nullptr},
    {"content_height",
     [](const Value& self) { return readViewProp(self, "content_height"); }, nullptr},
    {"content_width",
     [](const Value& self) { return readViewProp(self, "content_width"); }, nullptr},
    // ── 树 ──
    //
    // `expanded` 写是「展开全部 / 收起全部」（一个开关覆盖整棵树），读是
    // 「现在是不是全展开」——单行状态走 `set_expanded` 风格的方法没有意义，
    // 脚本真正要的只有「全展开」与「按 selected 展开到那一行」两种。
    AIPY_UI_PROP("expanded"),
    AIPY_UI_PROP("indent"),
    // 目录三角的尺寸与是否用矢量路径绘制（0 表示跟随字号）。
    AIPY_UI_PROP("chevron_size"),
    AIPY_UI_PROP("vector_chevrons"),
    // 「还没加载的目录」的文本后缀（默认 `"/"`）。置空之后「有子节点」完全
    // 靠「下一行更深」判断，绕开「文件名以斜杠结尾被当成目录」那条误判。
    AIPY_UI_PROP("dir_suffix"),
    // 点一行要不要顺带折叠（默认 True）。导航型树（点行 = 进这一层）关掉它，
    // 折叠只由箭头负责。
    AIPY_UI_PROP("toggle_on_press"),
    {"visible_count",
     [](const Value& self) { return readViewProp(self, "visible_count"); }, nullptr},
    // ── 标签页 ──
    AIPY_UI_PROP("tab_height"),
    // 页签文字列表（只读）：与子视图的 `text` 一一对应，改它请改那个页。
    {"tabs", [](const Value& self) { return readViewProp(self, "tabs"); }, nullptr},
    {"tab_box", [](const Value& self) { return readViewProp(self, "tab_box"); },
     nullptr},
    // 输入框的尾部图标（搜索框那个放大镜）与密码模式。
    //
    // 为什么要在这里补：`Input::setProperty` 早就认这三个名字，XML 也早就
    // 能写——但**脚本读不到**，因为属性表里没有它们。症状是
    // `field.tail_icon_size` 抛 AttributeError，而设值那边一切正常。
    // 一张表漏一条，就等于「这个属性只写不读」，那与「它不存在」在使用者
    // 看来没有区别。
    AIPY_UI_PROP("tail_icon"),
    AIPY_UI_PROP("tail_icon_size"),
    AIPY_UI_PROP("tail_icon_gap"),
    AIPY_UI_PROP("password"),
    AIPY_UI_PROP("multiline"),
    // ── 看图控件 ──
    //
    // 读写都在 `PhotoView::setProperty/getProperty`：`zoom` / `rotation` /
    // `fit` 写进去会走与工具栏按钮同一条路径（带动画），读回来是当前值。
    // 名字存在但语义层不认识时 `setProperty` 返回 false，属性表这一层不
    // 兜底——漏一条的症状是 AttributeError，而不是静默不生效。
    AIPY_UI_PROP("zoom"),
    // 最大放大倍数：默认 256（放到最大），调用方可以收紧。
    AIPY_UI_PROP("max_zoom"),
    AIPY_UI_PROP("rotation"),
    AIPY_UI_PROP("fit"),
    AIPY_UI_PROP("pan_x"),
    AIPY_UI_PROP("pan_y"),
    AIPY_UI_PROP("grid_zoom"),
    AIPY_UI_PROP("animation_ms"),
    AIPY_UI_PROP("wheel_step"),
    AIPY_UI_PROP("zoom_badge"),
    AIPY_UI_PROP("fit_upscale"),
    AIPY_UI_PROP("interactive"),
    // ── 状态栏字段 ──
    //
    // `StatusBar` 有容器与字段两种形态，这里补的是字段那一套。名字与原版
    // `StatusFields` / `StatusStyle` 同名：`left` 路径、`tag` + `badges` 胶囊、
    // `right` 右侧统计。漏登记的症状是「赋值抛 AttributeError」——而控件那边
    // 早就认这些名字。
    AIPY_UI_PROP("left"),
    AIPY_UI_PROP("tag"),
    AIPY_UI_PROP("right"),
    AIPY_UI_PROP("badges"),
    AIPY_UI_PROP("show_home"),
    AIPY_UI_PROP("pad_x"),
    AIPY_UI_PROP("tag_pad_x"),
    AIPY_UI_PROP("tag_height"),
    AIPY_UI_PROP("tag_radius"),
    // 图片内容走 `image` 属性：一段图片字节（`fs.open(p,"rb").read()`）。
    // 设 None 等于清空。
    AIPY_UI_PROP("image"),
    {"has_image", [](const Value& self) { return readViewProp(self, "has_image"); },
     nullptr},
    {"image_width",
     [](const Value& self) { return readViewProp(self, "image_width"); }, nullptr},
    {"image_height",
     [](const Value& self) { return readViewProp(self, "image_height"); }, nullptr},
    {"rotated_width",
     [](const Value& self) { return readViewProp(self, "rotated_width"); },
     nullptr},
    {"rotated_height",
     [](const Value& self) { return readViewProp(self, "rotated_height"); },
     nullptr},
    {"animating", [](const Value& self) { return readViewProp(self, "animating"); },
     nullptr},
    {"grid_visible",
     [](const Value& self) { return readViewProp(self, "grid_visible"); }, nullptr},
    {"grid_alpha",
     [](const Value& self) { return readViewProp(self, "grid_alpha"); }, nullptr},
    {"image_alpha",
     [](const Value& self) { return readViewProp(self, "image_alpha"); }, nullptr},
    // 只读：选区与选中文字。为什么单独列出来——这两个名字只在 `Input`
    // 上存在，而属性表是全库共用的；`getProperty` 里没有的命令会让
    // `selected` 抛 AttributeError（属性表决定「这个名字存在吗」，语义在
    // 控件的 getProperty 里）。
    AIPY_UI_PROP("selection"),
    AIPY_UI_PROP("selected"),
    // 只读：每个码点的插入点 x（相对文本起点）。为什么暴露它——
    // 「打字时已输入的字会不会动」这件事脚本层验不了像素（没有截图能力），
    // 能断言的是插入点表本身：追加一个字符后，**前面已有的插入点必须不变**。
    // 早先这张表取自字形框右缘，随串长累积漂移（实测 40 个 'w' 落后 3px），
    // 于是每加一个字整串都挪一点。现在它取自前缀推进量，只由前文决定。
    {"caret_offsets",
     [](const Value& self) {
       auto* input = dynamic_cast<Input*>(viewOf(self).get());
       if (input == nullptr) return Value();
       Value::List out;
       for (int x : input->caretOffsetsSnapshot()) {
         out.push_back(Value(static_cast<long long>(x)));
       }
       return Value::list(std::move(out));
     },
     nullptr},
    // 只读：插入点的**字节下标**（不是像素）。
    //
    // 为什么需要它：`selection` 只在有选区时非 None，所以「光标停在哪」在
    // 脚本层完全不可见——探针挪完光标再读 `selection` 永远拿到 None，看起来
    // 像按键没生效。而它是排查「光标压着字」这类问题唯一的读数。
    AIPY_UI_PROP("caret"),
    // ── 代码编辑器（CodeEditor）──
    // 语言、只读、行号与高亮规则都可从脚本配置；颜色字典走全局覆盖，
    // 每个语言方案也可用 set_highlight 单独覆盖并继承 base。
    AIPY_UI_PROP("language"),
    AIPY_UI_PROP("read_only"),
    AIPY_UI_PROP("readonly"),
    AIPY_UI_PROP("line_numbers"),
    AIPY_UI_PROP("show_line_numbers"),
    AIPY_UI_PROP("highlight"),
    AIPY_UI_PROP("highlight_colors"),
    AIPY_UI_PROP("line_height"),
    AIPY_UI_PROP("tab_size"),
    // 双栏控件的 left / right 沿用已有属性名。
    AIPY_UI_PROP("mode"),
    AIPY_UI_PROP("git_path"),
    {"git_error", [](const Value& self) { return readViewProp(self, "git_error"); }, nullptr},
    AIPY_UI_PROP("split_ratio"),
    AIPY_UI_PROP("sync_scroll"),
    {"splitter", [](const Value& self) { return readViewProp(self, "splitter"); },
     nullptr},
    // ── 对比视图（DiffView / CompareView）──
    AIPY_UI_PROP("before"),
    AIPY_UI_PROP("after"),
    AIPY_UI_PROP("before_title"),
    AIPY_UI_PROP("after_title"),
    AIPY_UI_PROP("unified"),
    {"removed_lines",
     [](const Value& self) { return readViewProp(self, "removed_lines"); },
     nullptr},
    {"added_lines",
     [](const Value& self) { return readViewProp(self, "added_lines"); },
     nullptr},
    {"line_count_before",
     [](const Value& self) { return readViewProp(self, "line_count_before"); },
     nullptr},
    {"line_count_after",
     [](const Value& self) { return readViewProp(self, "line_count_after"); },
     nullptr},
    {"line_count",
     [](const Value& self) { return readViewProp(self, "line_count"); },
     nullptr},
    {"cached_lines",
     [](const Value& self) { return readViewProp(self, "cached_lines"); },
     nullptr},
    {"recycled_lines",
     [](const Value& self) { return readViewProp(self, "recycled_lines"); },
     nullptr},
    {"rendered_first",
     [](const Value& self) { return readViewProp(self, "rendered_first"); },
     nullptr},
    {"rendered_last",
     [](const Value& self) { return readViewProp(self, "rendered_last"); },
     nullptr},
    {"max_scroll",
     [](const Value& self) { return readViewProp(self, "max_scroll"); },
     nullptr},
    {"max_scroll_x",
     [](const Value& self) { return readViewProp(self, "max_scroll_x"); },
     nullptr},
    {"languages",
     [](const Value& self) { return readViewProp(self, "languages"); }, nullptr},
    {"highlight_spans",
     [](const Value& self) { return readViewProp(self, "highlight_spans"); },
     nullptr},
    AIPY_UI_PROP("node_pad_x"),
    AIPY_UI_PROP("node_pad_y"),
    AIPY_UI_PROP("node_gap"),
    // 首段左侧的图标（应用图标）。收名字，不收 Icon 对象。
    AIPY_UI_PROP("lead_icon"),
    // ── 面包屑条上的返回按钮与搜索框 ──
    // 原版 `BreadcrumbBar` 把它们画在同一条里；脚本侧要能把它们打开、
    // 改提示语、读回搜索内容。
    AIPY_UI_PROP("show_back"),
    AIPY_UI_PROP("back_enabled"),
    AIPY_UI_PROP("back_icon"),
    AIPY_UI_PROP("show_search"),
    AIPY_UI_PROP("search_cue"),
    AIPY_UI_PROP("search_text"),
    AIPY_UI_PROP("search_width"),
    // ── 分组框 / 标签 / 卡片 / 按钮条 / 侧栏 ──
    AIPY_UI_PROP("title"),
    AIPY_UI_PROP("title_height"),
    AIPY_UI_PROP("inset"),
    AIPY_UI_PROP("tag_height"),
    AIPY_UI_PROP("detail"),
    AIPY_UI_PROP("card_radius"),
    AIPY_UI_PROP("card_icon_size"),
    AIPY_UI_PROP("pad_y"),
    // MarkdownPreview 专属：是否允许选中、选中底色、只读纯文本、渲染样式字典。
    AIPY_UI_PROP("selectable"),
    AIPY_UI_PROP("selection_color"),
    AIPY_UI_PROP("auto_height"),
    AIPY_UI_PROP("max_width"),
    AIPY_UI_PROP("render_style"),
    AIPY_UI_PROP("image_sources"),
    {"plain_text",
     [](const Value& self) { return readViewProp(self, "plain_text"); }, nullptr},
    {"links", [](const Value& self) { return readViewProp(self, "links"); },
     nullptr},
    {"tables", [](const Value& self) { return readViewProp(self, "tables"); },
     nullptr},
    {"tasks", [](const Value& self) { return readViewProp(self, "tasks"); },
     nullptr},
    {"layout_lines",
     [](const Value& self) { return readViewProp(self, "layout_lines"); },
     nullptr},
    AIPY_UI_PROP("edge_pad"),
    AIPY_UI_PROP("centered"),
    AIPY_UI_PROP("collapsed"),
    AIPY_UI_PROP("expanded_width"),
    // ── 图片 ──
    AIPY_UI_PROP("fit"),
    AIPY_UI_PROP("placeholder"),
    // ── 音频播放器 ──
    AIPY_UI_PROP("source"),
    AIPY_UI_PROP("title"),
    AIPY_UI_PROP("playing"),
    AIPY_UI_PROP("position"),
    AIPY_UI_PROP("duration"),
    AIPY_UI_PROP("peaks"),
    AIPY_UI_PROP("channels"),
    AIPY_UI_PROP("sample_rate"),
    AIPY_UI_PROP("wave_failed"),
    AIPY_UI_PROP("normalized"),
    AIPY_UI_PROP("pcm_mode"),
    AIPY_UI_PROP("pcm_channels"),
    AIPY_UI_PROP("pcm_sample_rate"),
    AIPY_UI_PROP("play_icon"),
    AIPY_UI_PROP("pause_icon"),
    // 行数 / 选中项（只读）——脚本遍历时常拿它，免得自己数列表。
    {"count", [](const Value& self) { return readViewProp(self, "count"); },
     nullptr},
    {"popup_open",
     [](const Value& self) { return readViewProp(self, "popup_open"); },
     nullptr},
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
    // ── 列表数据源（RecyclerView 的 adapter / item 工厂）──
    //
    // 它们是**函数值**，但形状与 `Handler` 不同（有返回值），所以走单独的
    // 包装（见 ui.h 里 `CountSource` 那段）。只写不读：脚本读回「当前绑定
    // 的是哪个函数」几乎没有用处，还会让每条属性多存一份 Value。
    {"count_source", nullptr,
     [](const Value& self, const Value& value) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         list->countSource = wrapCount(value);
         list->notifyDataSetChanged();
       }
     }},
    {"item_source", nullptr,
     [](const Value& self, const Value& value) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         list->itemSource = wrapItem(value);
         list->notifyDataSetChanged();
       }
     }},
    {"row_factory", nullptr,
     [](const Value& self, const Value& value) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         list->rowFactory = wrapRowFactory(value);
         list->notifyDataSetChanged();
       }
     }},
    // 此刻真正存在的行视图数。判据「回收真的发生了」：一千条数据下它必须
    // 远小于 count，而一个「每行都建一个视图」的实现会让它等于 count。
    {"live_rows", [](const Value& self) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         return Value(static_cast<long long>(list->liveRowViews()));
       }
       return Value(0LL);
     },
     nullptr},
    // 这一帧真正铺了选中色的可见行号（-1 = 没有）。
    //
    // 判据是「选的与画的是同一行」。`selected` 读回来正确、底色却落在别的
    // 行上，这种缺陷在状态里看不出来——树里 `selected` 是 items 下标、绘制
    // 循环里是可见行号，两套下标分叉时就是这样。
    {"selected_row_painted",
     [](const Value& self) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         return Value(static_cast<long long>(list->selectedRowPainted()));
       }
       return Value(-1LL);
     },
     nullptr},
    // 指针当前悬停的可见行号（-1 = 不在任何项上）。
    {"hover_row",
     [](const Value& self) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         return Value(static_cast<long long>(list->hoveredRow()));
       }
       return Value(-1LL);
     },
     nullptr},
    // 适配器对象：`lst.adapter = Mine()`（`Mine` 是 `ui.adapter()` 的子类）。
    //
    // 只写不读：读完回「当前挂的是哪个对象」没有用处，而保存一份 Value 会
    // 让列表替脚本持有那个对象（引用计数不归零，适配器永远不会被回收）。
    // 五根线在赋值那一刻铺好，之后列表按回调走。
    {"adapter", nullptr,
     [](const Value& self, const Value& value) {
       if (auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get())) {
         attachAdapter(list, value);
       }
     }},
    // ── 事件属性 ──
    AIPY_UI_HANDLER_PROP("on_click"),
    AIPY_UI_HANDLER_PROP("on_mouse_down"),
    AIPY_UI_HANDLER_PROP("on_mouse_up"),
    AIPY_UI_HANDLER_PROP("on_mouse_move"),
    AIPY_UI_HANDLER_PROP("on_mouse_leave"),
    AIPY_UI_HANDLER_PROP("on_key"),
    AIPY_UI_HANDLER_PROP("on_wheel"),
    AIPY_UI_HANDLER_PROP("on_double_click"),
    AIPY_UI_HANDLER_PROP("on_right_click"),
    AIPY_UI_HANDLER_PROP("on_paint"),
    // 值变化 / 选择 / 打开 / 文本编辑。放在同一张表里是因为它们都走
    // `setViewHandler` 的类型分派——控件类型不对就在那里返回 false，
    // 报错文案与其他属性一致（`ui: slider 没有属性 'on_click'`）。
    AIPY_UI_HANDLER_PROP("on_change"),
    AIPY_UI_HANDLER_PROP("on_select"),
    // 面包屑条上的返回箭头与内嵌搜索框（原版 `BreadcrumbBar` 的
    // `onBack` / `onSearch`）。
    AIPY_UI_HANDLER_PROP("on_back"),
    AIPY_UI_HANDLER_PROP("on_search"),
    AIPY_UI_HANDLER_PROP("on_activate"),
    // 列表行拖出（包内条目拖到资源管理器自动解压）：回调返回路径列表。
    AIPY_UI_HANDLER_PROP("on_drag_start"),
    // 树专属：一行第一次被展开时通知一次（懒加载子项）。
    AIPY_UI_HANDLER_PROP("on_expand"),
    // 列表的数据源与回收（RecyclerView 的 onBindViewHolder / onViewRecycled）。
    AIPY_UI_HANDLER_PROP("on_bind"),
    AIPY_UI_HANDLER_PROP("on_recycle"),
    AIPY_UI_HANDLER_PROP("on_hover"),
    AIPY_UI_HANDLER_PROP("on_input"),
    AIPY_UI_HANDLER_PROP("on_submit"),
    AIPY_UI_HANDLER_PROP("on_link"),
    AIPY_UI_HANDLER_PROP("on_scroll"),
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

// `view.view_at(x, y)`：窗口坐标 → 那个位置最深的视图（没有则 None）。
//
// 命中链最底层的叶子才有意义：压在卡片上的图片、文字各自绑了同一个回调，
// 而脚本要的是「整张卡片代表第几项」——所以返回的若是叶子，脚本再顺着
// `value` 读它（卡片上设过的那一份）。叶子上通常没设 `value`，所以这里
// 从叶子往上找到**第一个设过 value 的**，把它带回去更实用。
Value viewAt(const Value& self, const Value* args, int count) {
  if (count < 2) return Value();
  ViewPtr view = viewOf(self);
  if (!view) return Value();
  ViewPtr hit = view->hitTest(static_cast<int>(args[0].toInt()),
                              static_cast<int>(args[1].toInt()));
  // 往上找第一个带 value 的祖先（卡片自己设了，图片与文字没设）。
  // 用 -1 当「没设过」：0 是合法的项号（第一项）。
  for (View* probe = hit.get(); probe != nullptr; probe = probe->parent()) {
    if (probe->tagValue >= 0) return Value(static_cast<long long>(probe->tagValue));
  }
  return Value();
}

// ── 看图控件专属方法 ──
//
// 这三个都是「算一个值回来」，不是「发生了一件事」——所以是方法而不是回调。
// 挂在共用方法表上、按类型分派，与输入框那组（`select_all` 等）同一个做法：
// 脚本拿到的都是同一个 View 句柄，类型不对时返回空值。
Value photoMousePixel(const Value& self, const Value*, int) {
  auto* photo = dynamic_cast<PhotoView*>(viewOf(self).get());
  if (photo == nullptr) return Value();
  int x = 0;
  int y = 0;
  if (!photo->mousePixel(&x, &y)) return Value();
  Value::List out;
  out.push_back(Value(static_cast<long long>(x)));
  out.push_back(Value(static_cast<long long>(y)));
  return Value::list(std::move(out));
}

Value photoCenterPixel(const Value& self, const Value*, int) {
  auto* photo = dynamic_cast<PhotoView*>(viewOf(self).get());
  if (photo == nullptr) return Value();
  int x = 0;
  int y = 0;
  photo->centerPixel(&x, &y);
  Value::List out;
  out.push_back(Value(static_cast<long long>(x)));
  out.push_back(Value(static_cast<long long>(y)));
  return Value::list(std::move(out));
}

Value photoZoomBy(const Value& self, const Value* args, int count) {
  auto* photo = dynamic_cast<PhotoView*>(viewOf(self).get());
  if (photo == nullptr || count < 1) return Value(false);
  photo->zoomBy(args[0].toFloat());
  return Value(true);
}

Value photoZoomNow(const Value& self, const Value* args, int count) {
  auto* photo = dynamic_cast<PhotoView*>(viewOf(self).get());
  if (photo == nullptr || count < 1) return Value(false);
  photo->setZoomNow(args[0].toFloat());
  return Value(true);
}

Value photoRotate(const Value& self, const Value* args, int count) {
  auto* photo = dynamic_cast<PhotoView*>(viewOf(self).get());
  if (photo == nullptr || count < 1) return Value(false);
  photo->rotate(static_cast<int>(args[0].toInt()));
  return Value(true);
}

Value audioPlay(const Value& self, const Value*, int) {
  auto* audio = dynamic_cast<AudioPlayer*>(viewOf(self).get());
  if (audio == nullptr) return Value(false);
  audio->play();
  return Value(true);
}

Value audioPause(const Value& self, const Value*, int) {
  auto* audio = dynamic_cast<AudioPlayer*>(viewOf(self).get());
  if (audio == nullptr) return Value(false);
  audio->pause();
  return Value(true);
}

Value audioStop(const Value& self, const Value*, int) {
  auto* audio = dynamic_cast<AudioPlayer*>(viewOf(self).get());
  if (audio == nullptr) return Value(false);
  audio->stop();
  return Value(true);
}

// ── 列表的适配器接口 ──
//
// `notify` 是 Android 的 `notifyDataSetChanged()`：脚本改了适配器背后的数据
// 之后必须喊一声——库这边只回答「第 n 条是什么」，判断不出内容变没变。
//
// `row_view` / `row_bound` 是「回收真的发生了」的判据：一万条数据下能查到的
// 行视图只有视口里那几个，而且滚走之后原来那个行号上就没有视图了。
Value listNotify(const Value& self, const Value*, int) {
  auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get());
  if (list == nullptr) return Value(false);
  list->notifyDataSetChanged();
  return Value(true);
}

Value listRowView(const Value& self, const Value* args, int count) {
  auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get());
  if (list == nullptr || count < 1) return Value();
  return wrapView(list->rowViewAt(static_cast<int>(args[0].toInt())));
}

Value listRowBound(const Value& self, const Value* args, int count) {
  auto* list = dynamic_cast<RecyclerView*>(viewOf(self).get());
  if (list == nullptr || count < 1) return Value(false);
  return Value(list->rowViewAt(static_cast<int>(args[0].toInt())) != nullptr);
}

// `tree.item_of_row(row)`：可见行号 → items 下标。
//
// 树的 `selected` 与 `items` 用下标，而 `row_view` / `row_bound` 用可见行号，
// 折叠时两者不同。脚本要「看第 row 个可见行绑的是哪条数据」时必须能做这个
// 换算——否则只能自己去重算一遍折叠，而那正是库该负责的事。
Value treeToggle(const Value& self, const Value* args, int count) {
  auto* tree = dynamic_cast<TreeView*>(viewOf(self).get());
  if (tree == nullptr || count < 1) return Value(false);
  tree->toggleItem(static_cast<int>(args[0].toInt()));
  return Value(true);
}

Value treeItemOfRow(const Value& self, const Value* args, int count) {
  auto* tree = dynamic_cast<TreeView*>(viewOf(self).get());
  if (tree == nullptr || count < 1) return Value(-1LL);
  return Value(static_cast<long long>(
      tree->itemIndexOfRow(static_cast<int>(args[0].toInt()))));
}

// ── 输入框的选区操作 ──
//
// 这三条不只服务快捷键：脚本做右键菜单（复制 / 剪切 / 粘贴 / 全选）时需要的
// 正是它们，而快捷键那侧走的是同一条实现。
// 统一入口的选择、滚动与高亮方法作用于当前主栏，双栏时主栏是左侧。
ViewPtr primaryView(const Value& self) {
  ViewPtr view = viewOf(self);
  if (auto* code = dynamic_cast<CodeView*>(view.get())) {
    return code->mode() == CodeView::Mode::Preview ? code->rightPane() : code->leftPane();
  }
  return view;
}

Value diffSetTexts(const Value& self, const Value* args, int count) {
  auto* diff = dynamic_cast<DiffView*>(viewOf(self).get());
  if (!diff || count < 2 || count > 3) return Value(false);
  diff->setTexts(args[0].toString(), args[1].toString(),
                 count == 3 ? args[2].toString() : std::string());
  return Value(true);
}

Value diffLoadGit(const Value& self, const Value* args, int count) {
  auto* diff = dynamic_cast<DiffView*>(viewOf(self).get());
  if (!diff) return Value(false);
  const Value path = count ? args[0] : diff->getProperty("git_path");
  return Value(diff->loadGit(path.toString()));
}

Value inputSelectAll(const Value& self, const Value*, int) {
  ViewPtr view = primaryView(self);
  if (auto* field = dynamic_cast<Input*>(view.get())) {
    field->selectAll();
    return Value(true);
  }
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    editor->selectAll();
    return Value(true);
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    preview->selectAll();
    return Value(true);
  }
  return Value(false);
}

Value inputCopy(const Value& self, const Value*, int) {
  ViewPtr view = primaryView(self);
  if (auto* field = dynamic_cast<Input*>(view.get())) {
    return Value(field->copySelection());
  }
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->copySelection());
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    return Value(preview->copySelection());
  }
  return Value(false);
}

Value inputCut(const Value& self, const Value*, int) {
  ViewPtr view = primaryView(self);
  if (auto* field = dynamic_cast<Input*>(view.get())) {
    return Value(field->cutSelection());
  }
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->cutSelection());
  }
  return Value(false);
}

Value inputPaste(const Value& self, const Value*, int) {
  ViewPtr view = primaryView(self);
  if (auto* field = dynamic_cast<Input*>(view.get())) {
    return Value(field->pasteClipboard());
  }
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->pasteClipboard());
  }
  return Value(false);
}

Value editorSelectRange(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 2) return Value(false);
  const long long begin = args[0].toInt();
  const long long end = args[1].toInt();
  const std::size_t a = begin < 0 ? 0 : static_cast<std::size_t>(begin);
  const std::size_t b = end < 0 ? 0 : static_cast<std::size_t>(end);
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    editor->selectRange(a, b);
    return Value(true);
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    preview->selectRange(a, b);
    return Value(true);
  }
  return Value(false);
}

Value editorScrollTo(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 1) return Value(false);
  const int offset = static_cast<int>(args[0].toInt());
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    editor->scrollTo(offset);
    return Value(true);
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    preview->scrollTo(offset);
    return Value(true);
  }
  return Value(false);
}

Value editorScrollXTo(const Value& self, const Value* args, int count) {
  auto* editor = dynamic_cast<CodeEditor*>(primaryView(self).get());
  if (editor == nullptr || count < 1) return Value(false);
  editor->scrollToX(static_cast<int>(args[0].toInt()));
  return Value(true);
}

Value editorSetHighlight(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 2) return Value(false);
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->setHighlight(args[0].toString(), args[1]));
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    return Value(preview->setHighlight(args[0].toString(), args[1]));
  }
  return Value(false);
}

Value editorGetHighlight(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 1) return Value();
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return editor->getHighlight(args[0].toString());
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    return preview->getHighlight(args[0].toString());
  }
  return Value();
}

Value editorResetHighlight(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 1) return Value(false);
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->resetHighlight(args[0].toString()));
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    return Value(preview->resetHighlight(args[0].toString()));
  }
  return Value(false);
}

Value editorLoadLanguage(const Value& self, const Value* args, int count) {
  ViewPtr view = primaryView(self);
  if (count < 1) return Value(false);
  if (auto* editor = dynamic_cast<CodeEditor*>(view.get())) {
    return Value(editor->loadLanguageFile(args[0].toString()));
  }
  if (auto* preview = dynamic_cast<MarkdownPreview*>(view.get())) {
    return Value(preview->loadLanguageFile(args[0].toString()));
  }
  return Value(false);
}

MarkdownPreview* previewOf(const Value& self) {
  ViewPtr view = viewOf(self);
  if (auto* code = dynamic_cast<MarkdownCodeView*>(view.get())) view = code->rightPane();
  return dynamic_cast<MarkdownPreview*>(view.get());
}

// MarkdownPreview 的渲染样式接口：与 CodeEditor 的高亮配置同形
// （set/get/reset + 从 JSON 文件加载），但对象是单个样式的颜色/字号/间距。
Value previewSetStyle(const Value& self, const Value* args, int count) {
  auto* preview = previewOf(self);
  if (preview == nullptr || count < 1) return Value(false);
  return Value(preview->setStyle(args[0]));
}

Value previewGetStyle(const Value& self, const Value*, int) {
  auto* preview = previewOf(self);
  if (preview == nullptr) return Value();
  return preview->getStyle();
}

Value previewResetStyle(const Value& self, const Value*, int) {
  auto* preview = previewOf(self);
  if (preview == nullptr) return Value(false);
  return Value(preview->resetStyle());
}

Value previewLoadStyle(const Value& self, const Value* args, int count) {
  auto* preview = previewOf(self);
  if (preview == nullptr || count < 1) return Value(false);
  return Value(preview->loadStyleFile(args[0].toString()));
}

const MethodEntry kViewMethods[] = {
    {"add", &viewAdd},
    {"remove", &viewRemove},
    {"clear", &viewClear},
    {"find", &viewFind},
    // 命中测试：窗口坐标 → 那个位置最深的视图。
    //
    // ── 为什么需要它 ──
    // `on_click` 只给坐标、不给「点了哪个视图」，因为回调绑在**被点中的
    // 那个视图**上。但脚本拼出来的列表需要知道「这是第几项」——那只有脚本
    // 知道（写在 `view.value` 里）。
    //
    // 早先的替代方案是按 y 反算下标，而 `view.bounds` 是**父容器局部**坐标、
    // 事件是**窗口**坐标，两者相减永远落在第一项。症状是「点哪张缩略图都
    // 只回到第一张」，而第一张通常就是当前图 → 看起来像没反应。
    {"view_at", &viewAt},
    {"on", &viewOn},
    {"invalidate", &viewInvalidate},
    {"child_count", &viewChildCount},
    // 列表的适配器接口（RecyclerView 的 notifyDataSetChanged）。
    {"notify", &listNotify},
    {"row_view", &listRowView},
    {"row_bound", &listRowBound},
    // 树专属：可见行号 → items 下标（`selected` 用的是后者）。
    {"item_of_row", &treeItemOfRow},
    {"toggle", &treeToggle},
    // 输入框专属。挂在 View 上而不是另建一张表：脚本拿到的都是同一个 View
    // 句柄，类型不对时返回 False（与属性表的做法一致——属性表也只有一份）。
    {"select_all", &inputSelectAll},
    {"copy", &inputCopy},
    {"cut", &inputCut},
    {"paste", &inputPaste},
    // 代码编辑器专属：选区、滚动与自定义高亮方案。
    {"select_range", &editorSelectRange},
    {"scroll_to", &editorScrollTo},
    {"scroll_x_to", &editorScrollXTo},
    {"set_highlight", &editorSetHighlight},
    {"get_highlight", &editorGetHighlight},
    {"reset_highlight", &editorResetHighlight},
    {"load_language", &editorLoadLanguage},
    {"load_git", &diffLoadGit},
    {"set_texts", &diffSetTexts},
    // MarkdownPreview 专属：渲染样式字典与 JSON 文件。
    {"set_style", &previewSetStyle},
    {"get_style", &previewGetStyle},
    {"reset_style", &previewResetStyle},
    {"load_style", &previewLoadStyle},
    // 看图控件专属：像素读数与两个动作。`zoom` / `rotation` / `fit` 走属性表
    // （它们有「值」的语义，脚本会读回来判断状态），这三个是纯动作/查询。
    {"mouse_pixel", &photoMousePixel},
    {"center_pixel", &photoCenterPixel},
    {"zoom_by", &photoZoomBy},
    // 立即落位（不动画）。自检与「恢复上次状态」要的是终态，中间那 180ms
    // 的插值只会让判据读到中途值。
    {"zoom_now", &photoZoomNow},
    {"rotate", &photoRotate},
    {"play", &audioPlay},
    {"pause", &audioPause},
    {"stop", &audioStop},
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
  } else if (name == "drop") {
    window->onDrop = handler;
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
    AIPY_UI_WINDOW_PROP("transparent"),
    AIPY_UI_WINDOW_PROP("icon"),
    AIPY_UI_WINDOW_PROP("resizable"),
    AIPY_UI_WINDOW_PROP("minimizable"),
    AIPY_UI_WINDOW_PROP("maximizable"),
    AIPY_UI_WINDOW_PROP("enabled"),
    AIPY_UI_WINDOW_PROP("center_on_screen"),
    AIPY_UI_WINDOW_PROP("fit_work_area"),
    AIPY_UI_WINDOW_PROP("width"),
    AIPY_UI_WINDOW_PROP("height"),
    AIPY_UI_WINDOW_PROP("min_width"),
    AIPY_UI_WINDOW_PROP("min_height"),
    // 只写：宿主窗口（owned window）。读回来没有用处——脚本自己那边就有那个
    // 窗口对象；而在这里存一份引用会让宿主被弹窗延长寿命。
    {"owner", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       writeWindowProp(self, "owner", value);
     }},
    {"close", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isCallable(value) && !value.isNone()) {
         diagnose("ui: window.close 需要一个函数");
         return;
       }
       setWindowHandler(window, "close", value);
     }},
    {"resize", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isCallable(value) && !value.isNone()) {
         diagnose("ui: window.resize 需要一个函数");
         return;
       }
       setWindowHandler(window, "resize", value);
     }},
    {"key", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isCallable(value) && !value.isNone()) {
         diagnose("ui: window.key 需要一个函数");
         return;
       }
       setWindowHandler(window, "key", value);
     }},
    {"drop", nullptr,
     [](const Value& self, const Value& value) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return;
       if (!isCallable(value) && !value.isNone()) {
         diagnose("ui: window.drop 需要一个函数");
         return;
       }
       setWindowHandler(window, "drop", value);
     }},
    // 只读：这个窗口此刻真的显示着吗。
    //
    // 为什么需要它：`create_hidden` 之后窗口是「建了但没露脸」。判据只能是
    // 系统真的怎么答（`IsWindowVisible`），而不是「有没有调用过 show」——
    // 「一键动作不该带出主界面」这件事就只能用它验。
    {"is_visible",
     [](const Value& self) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return Value(false);
       return Value(window->isVisible());
     },
     nullptr},
    // 只读：光标闪烁定时器开着吗。为什么把它露出来——「失焦后不该继续每
    // 530ms 重画整窗」是性能约束，脚本层没法计时，能断言的只有这个状态位。
    {"caret_blinking",
     [](const Value& self) {
       std::shared_ptr<Window> window = windowOf(self);
       if (!window) return Value(false);
       return Value(window->caretBlinking());
     },
     nullptr},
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

// `win.present()` —— 建窗口并立即显示，不进消息循环。
//
// 对话框用它把自己作为独立小窗挂到主窗口的消息循环里；关掉它不会带走主窗口
// （平台的 `loopAnchor`）。没有它的话，脚本只能用 `create()`，而 `create()`
// 建的窗口要等 `markReady` 才显示——那条只在 `create()` 末尾调，脚本拿不
// 到，于是窗口永远不出现。
Value windowPresent(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->present());
}

// `win.create_hidden()` / `win.show_hidden()` / `win.reveal()`
//
// 三个一起才成立：「建但不显示 → 在它上面跑循环 → 需要时再显示」。
// 本程序要用的场景是「一键动作只弹进度框，做完不留主界面」。
Value windowCreateHidden(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->createHidden());
}

Value windowShowHidden(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  return Value(window->showHidden());
}

Value windowReveal(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->reveal();
  return Value();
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
  // 与 `on_click` 等回调同一份判据：绑定方法（`self.animate`）也算函数值。
  if (!isCallable(args[1])) {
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

// `win.process_messages()` —— 同步长任务里让界面喘口气。
//
// 解压/压缩是同步跑的：脚本阻塞时消息循环派发不到 `WM_PAINT`，进度框
// 连显示都做不到。进度回调里每轮调一次它，进度条才会动、取消才点得动。
Value windowProcessMessages(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (window) window->processMessages();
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

// `win.wants_pointer(x, y)` —— 这一点上有没有要交互的控件。
//
// ── 为什么要单独暴露 ──
//
// 原生命中测试是两步：先问视图树「你声明了什么系统行为」（`hit_test` 就是
// 这一步），再问「这上面有没有要点的控件」；有就留成客户区，否则才用
// 声明值。第二步决定的是「按钮点不点得动」，而它在 `hit_test` 里完全看不
// 出来——两者一起才是脚本能断言的全部。
//
// 典型的诊断场景：把工具栏放进 `dragable` 的标题栏之后，如果工具栏里的
// 某个子容器意外报告「我要交互」，整条工具栏就再也不能拖窗口，而 `hit_test`
// 仍然老实回答 `caption`。
Value windowWantsPointer(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  const int x = static_cast<int>(args[0].toInt());
  const int y = static_cast<int>(args[1].toInt());
  return Value(window->wantsPointer(x, y));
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
  // 第三个参数是可选的 Shift：`win.mouse_down(x, y, True)` = Shift+点击。
  // 自动化环境里没有键盘，而「Shift+点击扩展选区」必须能被断言。
  const bool shift = count >= 3 && args[2].toBool();
  window->mouseDown(static_cast<int>(args[0].toInt()),
                    static_cast<int>(args[1].toInt()), shift);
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

Value windowMouseLeave(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(false);
  window->pointerLeftWindow();
  return Value(true);
}

// `win.wheel(x, y, delta)` —— 滚轮。`delta` 正向表示向上滚（与
// `WM_MOUSEWHEEL` 的符号一致），一格 120。
//
// 为什么必须能从脚本喂：滚轮是**唯一**能证明「列表/树真的能滚」的入口。
// 只设 `scroll` 属性验的是 setter，走不到「命中链 → dispatchWheel → 滚动」
// 那条路——而那条路的每一环（平台消息、坐标换算、冒泡）都可能断。
Value windowWheel(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 3) return Value(false);
  return Value(window->wheel(static_cast<int>(args[0].toInt()),
                             static_cast<int>(args[1].toInt()),
                             static_cast<int>(args[2].toInt())));
}

// `win.double_click(x, y)` —— 双击。输入框靠它全选，而自动化环境里没有
// 鼠标，所以必须能从脚本喂进来。返回是否有人消费。
Value windowDoubleClick(const Value& self, const Value* args, int count) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window || count < 2) return Value(false);
  return Value(window->doubleClick(static_cast<int>(args[0].toInt()),
                                   static_cast<int>(args[1].toInt())));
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

// `win.dpi()` → 96 / 120 / 144 …
//
// 为什么脚本需要这个：所有设计值（`width = 300`、`font_size = 14`）都是
// 96 DPI 下的数，实际像素是它乘 `dpi/96`。所以「这个控件有几像素宽」这类
// 断言**必须**按这个比例换算，否则只在 100% 缩放的机器上成立。
//
// 暴露它而不是让测试去量别的东西：DPI 是唯一能解释「同一份代码在 150%
// 屏幕上大了 1.5 倍」的那个数。没有它，测试只能把期望值钉死在某个缩放上
// ——而那正是这条测试红过一次的原因。
Value windowDpi(const Value& self, const Value*, int) {
  std::shared_ptr<Window> window = windowOf(self);
  if (!window) return Value(static_cast<long long>(96));
  return Value(static_cast<long long>(window->dpi()));
}

const MethodEntry kWindowMethods[] = {
    {"set_content", &windowSetContent},
    {"find", &windowFind},
    {"show", &windowShow},
    {"create", &windowCreate},
    {"present", &windowPresent},
    {"create_hidden", &windowCreateHidden},
    {"show_hidden", &windowShowHidden},
    {"reveal", &windowReveal},
    {"close", &windowClose},
    {"on", &windowOn},
    {"after", &windowAfter},
    {"invalidate", &windowInvalidate},
    // 同步长任务（解压/压缩）里让界面喘口气：不调它，进度框连显示都做不到。
    {"process_messages", &windowProcessMessages},
    {"client_size", &windowClientSize},
    {"hit_test", &windowHitTest},
    // 「这一点上有没有要交互的控件」。与 hit_test 一起才是原生命中测试的
    // 全部两步：前者答「声明了什么系统行为」，后者答「那个声明是否被控件
    // 否决」。见 windowWantsPointer 的注释。
    {"wants_pointer", &windowWantsPointer},
    // 非客户区四条边：hit_test 只走视图树，看不见原生边框，所以「无标题栏
    // 但边框还在」这条只能问它。窗口没建时返回 [0, 0, 0, 0]。
    {"frame_insets", &windowFrameInsets},
    // 最大化状态：`role="maximize"` 的图标跟着它变。脚本能读到它，
    // 测试才能断言「点了最大化之后图标真的换了」。
    {"maximized", &windowMaximized},
    {"toggle_maximize", &windowToggleMaximize},
    // 当前缩放（96 / 120 / 144 …）。设计值到物理像素的换算比例，测断言用。
    {"dpi", &windowDpi},
    {"layout", &windowLayout},
    // 事件注入：自动化与无障碍工具走这里（平台层用的是同一批函数）。
    {"mouse_down", &windowMouseDown},
    {"mouse_up", &windowMouseUp},
    {"mouse_move", &windowMouseMove},
    {"mouse_leave", &windowMouseLeave},
    // 滚轮：可滚动控件的唯一可断言入口（见 `windowWheel` 的注释）。
    {"wheel", &windowWheel},
    {"double_click", &windowDoubleClick},
    {"key_down", &windowKeyDown},
    {"text_input", &windowTextInput},
    {nullptr, nullptr},
};

const MethodTable kWindowTable = {kWindowMethods, kWindowProperties};

void destroyWindowBox(void* host) { delete static_cast<WindowBox*>(host); }

// ── Painter ──
//
// 坐标全部是**本视图的局部坐标**，原点在左上角。所以「铺满自己」就是
// `p.fill_rect(0, 0, p.width, p.height)`。
//
// 全部参数按 (x, y, w, h, ...) 给而不是 (left, top, right, bottom)：脚本里
// 想写「宽 120 高 32」的时候，(x, y, w, h) 不用先算加法。
//
// ── 数值是设计值，按当前 DPI 换算 ──
//
// 与 `View` 的 `width` / `font_size` 同一套语义：脚本写 14，150% 屏上画出来
// 是 21 像素。`p.width` / `p.height` 例外，它们是物理像素（见头文件里的注释）
// ——脚本拿它们铺满自己，必须与画布坐标系一致。
//
// 早先这些参数被直接当物理像素用，于是 `p.text(..., 14)` 在 150% 屏上比正文
// 小一圈：同一个「14 号字」，控件里走 `scale(14)`，on_paint 里却是 14 像素。

Painter* painterOf(const Value& self) {
  PainterBox* box = boxOf<PainterBox>(self);
  if (box == nullptr || !box->painter) return nullptr;
  return box->painter.get();
}

Rect rectOf(const Value* args, int offset, const Painter* painter) {
  // 每一维单独按 DPI 换算。不能用 `dpi / 96` 当倍数：144/96 的整数除法是 1，
  // 150% 屏上就完全不缩放了。
  const auto px = [painter](const Value& v) {
    const int design = static_cast<int>(v.toInt());
    return painter != nullptr ? painter->scale(design) : design;
  };
  const int x = px(args[offset + 0]);
  const int y = px(args[offset + 1]);
  const int w = px(args[offset + 2]);
  const int h = px(args[offset + 3]);
  return Rect{x, y, x + w, y + h};
}

Value painterFillRect(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 5) return Value();
  canvas->fillRect(rectOf(args, 0, painter), colorFromValue(args[4]));
  return Value();
}

Value painterFillRoundRect(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 6) return Value();
  canvas->fillRoundRect(rectOf(args, 0, painter),
                        painter->scale(static_cast<int>(args[4].toInt())),
                        colorFromValue(args[5]));
  return Value();
}

Value painterStrokeRoundRect(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 7) return Value();
  canvas->strokeRoundRect(rectOf(args, 0, painter),
                          painter->scale(static_cast<int>(args[4].toInt())),
                          painter->scale(static_cast<int>(args[5].toInt())),
                          colorFromValue(args[6]));
  return Value();
}

Value painterLine(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 6) return Value();
  canvas->drawLine(
      painter->scale(static_cast<int>(args[0].toInt())),
      painter->scale(static_cast<int>(args[1].toInt())),
      painter->scale(static_cast<int>(args[2].toInt())),
      painter->scale(static_cast<int>(args[3].toInt())),
      painter->scale(static_cast<int>(args[4].toInt())), colorFromValue(args[5]));
  return Value();
}

Value painterEllipse(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 5) return Value();
  canvas->fillEllipse(rectOf(args, 0, painter), colorFromValue(args[4]));
  return Value();
}

// `p.text(value, x, y, w, h, size, color, align[, bold])` —— w/h 给文本框，`align`
// 用 "left" / "center" / "right"；`bold` 可选，默认 false。为什么不复用 View
// 的字段：painter 是「现在画一次」，不该读控件的长期状态。
//
// `size` 是**设计值**，与 `font_size` 同一套语义（见上面的注释）。
Value painterTextImpl(const Value& self, const Value* args, int count,
                      bool bold) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 3) return Value();
  const std::string value = args[0].toString();
  const Rect box = count >= 5
                       ? rectOf(args, 1, painter)
                       : Rect{painter->scale(static_cast<int>(args[1].toInt())),
                              painter->scale(static_cast<int>(args[2].toInt())), 0, 0};
  const int size =
      painter->scale(count >= 6 ? static_cast<int>(args[5].toInt()) : 14);
  const Color color = count >= 7 ? colorFromValue(args[6]) : 0xFF202020;
  const std::string align = count >= 8 ? args[7].toString() : "left";
  const int mode = align == "center" ? 1 : (align == "right" ? 2 : 0);
  canvas->drawText(value, box, color, size, bold, mode);
  return Value();
}

Value painterText(const Value& self, const Value* args, int count) {
  return painterTextImpl(self, args, count, false);
}

// 粗体是独立方法而不是第 9 个参数：脚本层的方法调用上限是 8 个参数。
Value painterTextBold(const Value& self, const Value* args, int count) {
  return painterTextImpl(self, args, count, true);
}

Value painterPushClip(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 4) return Value();
  canvas->pushClip(rectOf(args, 0, painter));
  return Value();
}

Value painterPopClip(const Value& self, const Value*, int) {
  Canvas* canvas = canvasOf(self);
  if (canvas != nullptr) canvas->popClip();
  return Value();
}

// `p.draw_image(icon, x, y, w, h, turns, nearest)` —— 把一张位图画进给定矩形，
// 可旋转 90° 的整数倍、可关掉插值。
//
// ── 为什么参数是 Icon 而不是字节或路径 ──
//
// 脚本拿到的「一张图」就是 `ui.picture(...)` / `ui.icon(...)` 的返回值，它们
// 是同一类值。让这个方法再认路径，等于把「解码」与「绘制」两件事粘在一起：
// 解码只在换图时发生一次，绘制每帧一次，粘起来就是每帧解码一遍。
//
// 后三个参数可选：不写 `turns` 就是不转，不写 `nearest` 就是平滑采样。
Value painterDrawImage(const Value& self, const Value* args, int count) {
  Painter* painter = painterOf(self);
  Canvas* canvas = canvasOf(self);
  if (canvas == nullptr || painter == nullptr || count < 6) return Value();
  const IconPtr icon = unwrapIcon(args[0]);
  if (!icon) return Value();
  const Rect box = rectOf(args, 1, painter);
  const int turns = count >= 7 ? static_cast<int>(args[6].toInt()) : 0;
  const bool nearest = count >= 8 ? args[7].toBool() : false;
  icon->drawRotated(*canvas, box, turns, nearest);
  return Value();
}

const MethodEntry kPainterMethods[] = {
    {"fill_rect", &painterFillRect},
    {"fill_round_rect", &painterFillRoundRect},
    {"stroke_round_rect", &painterStrokeRoundRect},
    {"line", &painterLine},
    {"ellipse", &painterEllipse},
    {"text", &painterText},
    {"text_bold", &painterTextBold},
    {"push_clip", &painterPushClip},
    {"pop_clip", &painterPopClip},
    {"draw_image", &painterDrawImage},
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
    // 当前缩放（96 / 120 / 144…）。`p.width` 与回调里写的坐标、字号都是
    // 设计值，需要自己换算物理像素（对齐到 1px 网格之类）时按它乘。
    //
    // 名字不是 `dpi`：`Window` 上那个是**方法**，脚本里写 `win.dpi()`；
    // 同一张表里再放一个同名属性，用户会写 `p.dpi` 然后得到「它是方法」。
    {"scale", 
     [](const Value& self) {
       PainterBox* box = boxOf<PainterBox>(self);
       if (box == nullptr || !box->painter) return Value(96LL);
       return Value(static_cast<long long>(box->painter->dpi()));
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

// `icon.pixel(x, y)` —— 读一个像素的颜色（0xAARRGGBB）。
//
// 为什么是方法而不是属性：它要两个下标，且每次读的都是不同位置。放成属性
// 只能得到「某一个固定点」，而那个点恰好在纯色区之外时，断言就失去了意义。
Value iconPixel(const Value& self, const Value* args, int count) {
  IconBox* box = boxOf<IconBox>(self);
  if (box == nullptr || !box->icon) return Value();
  if (count < 2) return Value();
  std::uint32_t color = 0;
  if (!box->icon->pixel(static_cast<int>(args[0].toInt()),
                        static_cast<int>(args[1].toInt()), &color)) {
    // 读不到就返回 None，不返回 0：0 是一个合法的颜色（全透明黑），
    // 用一个合法值表示失败会让调用方分不清「这里是黑的」与「读不到」。
    return Value();
  }
  return Value(static_cast<long long>(color));
}

// `pic.pixels(x, y, w, h)` —— 一次读一块像素，返回 bytes（每像素 4 字节，
// 行优先，顺序是 ARGB）。
//
// ── 为什么返回 bytes 而不是列表 ──
// 一屏可能是 200×200 个像素。列表要造 4 万个 Value（每个 16 字节，还要装箱
// 每个整数），而字节串是一次 `std::string` 分配。调用方按 `i * 4` 取四个
// 通道，比 `pixels[i]` 再拆位还直接。
//
// ── 为什么宽高由返回值决定，不由参数决定 ──
// 传进来的框常超出图片边界半格（可见区域是浮点反解再取整）。库会裁到图内，
// 所以实际读到的块可能比请求的小——`len(data) // 4 // height` 才是真正的宽。
// 调用方按「请求的宽」当下标会越界，这正是要避免的那类静默错误。
Value iconPixels(const Value& self, const Value* args, int count) {
  IconBox* box = boxOf<IconBox>(self);
  if (box == nullptr || !box->icon || count < 4) return Value();
  const int x = static_cast<int>(args[0].toInt());
  const int y = static_cast<int>(args[1].toInt());
  const int w = static_cast<int>(args[2].toInt());
  const int h = static_cast<int>(args[3].toInt());
  std::vector<std::uint32_t> pixels;
  if (!box->icon->pixels(x, y, w, h, &pixels)) return Value();

  // 按小端写成 BGRA 之外的 ARGB：脚本侧按 `data[i*4]` 取到的是 A，与
  // `pixel()` 返回的整数 `0xAARRGGBB` 同序。用固定字节序而不是 memcpy，
  // 是因为整数本身是主机序，直接拷会让「第 0 个字节是哪个通道」取决于 CPU。
  std::string raw;
  raw.resize(pixels.size() * 4);
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    raw[i * 4 + 0] = static_cast<char>((pixels[i] >> 24) & 0xFF);
    raw[i * 4 + 1] = static_cast<char>((pixels[i] >> 16) & 0xFF);
    raw[i * 4 + 2] = static_cast<char>((pixels[i] >> 8) & 0xFF);
    raw[i * 4 + 3] = static_cast<char>(pixels[i] & 0xFF);
  }
  return Value::bytes(std::move(raw));
}

const MethodEntry kIconMethods[] = {
    {"pixel", &iconPixel},
    {"pixels", &iconPixels},
    {nullptr, nullptr},
};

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
    // 矢量是描边还是填充（非矢量恒为 False）。
    //
    // 这一条是为「`fill="none"` 写在根元素上」那个真实缺陷加的：脚本拿不到
    // 像素，而那份 SVG 画出来是一个实心黑块——文件没错，错在解析漏了根元素
    // 上的 fill。有了它就有一个与渲染环境无关的判据。
    {"stroke",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(false);
       return Value(box->icon->stroke());
     },
     nullptr},
    // 矢量是否填充（纯填充或填充+描边）。与 `stroke` 一起看，可以区分
    // 「纯描边」「纯填充」「填充+同色描边」三种模式。
    {"filled",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(false);
       return Value(box->icon->filled());
     },
     nullptr},
    // 系统字形码点（非字形为 0）。
    //
    // 图标名对了、尺寸也对，码点仍可能指到另一个图形上——`extract` 与
    // `extract-all` 就这么错过一次。画面上只是「这个按钮与原版不一样」，
    // 而判据要能逐项对着原版 `AiUI::IconId` 表比。
    {"codepoint",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(0LL);
       return Value(static_cast<long long>(box->icon->codepoint()));
     },
     nullptr},
    // 位图里是否有透明像素。壳图标（`ui.icon("folder")`）从 HICON 转过来，
    // 透明区一度被写成不透光的黑——画面上是「图标贴了一张黑底」，而
    // `source` 仍是 `bitmap`、尺寸也对，只有这一条能钉住那种退化。
    {"transparent",
     [](const Value& self) {
       IconBox* box = boxOf<IconBox>(self);
       if (box == nullptr || !box->icon) return Value(false);
       return Value(box->icon->transparent());
     },
     nullptr},
    {nullptr, nullptr, nullptr},
};

const MethodTable kIconTable = {kIconMethods, kIconProperties};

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

std::shared_ptr<Window> unwrapWindow(const Value& value) {
  const ObjectData* data = value.asObject();
  if (data == nullptr || data->table != &kWindowTable) return std::shared_ptr<Window>();
  auto* box = static_cast<WindowBox*>(data->host);
  if (box == nullptr) return std::shared_ptr<Window>();
  return box->window;
}

// ── 数据源回调的定义 ──
//
// 放在这里是因为行工厂 / 绑定回调要把 View 包成脚本对象，而 `wrapView`
// 在文件下半部分（它属于 `ui` 命名空间，不是内部链接）。所以这里重新
// 打开匿名命名空间：声明与定义必须同属内部链接，否则链接器找不到。
namespace {

CountSource wrapCount(const Value& fn) {
  if (!isCallable(fn)) return CountSource();
  return [fn]() { return static_cast<int>(callScript(fn, {}).toInt()); };
}

ItemSource wrapItem(const Value& fn) {
  if (!isCallable(fn)) return ItemSource();
  return [fn](int index) {
    return callScript(fn, {Value(static_cast<long long>(index))});
  };
}

// 行工厂：`(index) → View`。返回的不是 view 时当作「造不出来」。
//
// 报出来而不是静默返回空：静默的后果是列表一整片空白，而使用者会去查
// 适配器条数（那里完全正确），却看不出工厂返回了 None。
RowFactory wrapRowFactory(const Value& fn) {
  if (!isCallable(fn)) return RowFactory();
  return [fn](int index) {
    const Value produced = callScript(fn, {Value(static_cast<long long>(index))});
    ViewPtr view = viewOf(produced);
    if (!view) {
      diagnose("ui: list 的行工厂没有返回 view（第 " + std::to_string(index) +
               " 条）");
    }
    return view;
  };
}

RowBinder wrapRowBinder(const Value& fn) {
  if (!isCallable(fn)) return RowBinder();
  return [fn](const ViewPtr& view, int index, const Value& item) {
    // 行视图包装成脚本对象：它与树里那个是同一个实例（`ViewBox` 持有
    // shared_ptr），所以在这里设属性会立刻作用到画面上。
    callScript(fn, {wrapView(view), Value(static_cast<long long>(index)), item});
  };
}

RowRecycler wrapRowRecycler(const Value& fn) {
  if (!isCallable(fn)) return RowRecycler();
  return [fn](const ViewPtr& view, int index) {
    callScript(fn, {wrapView(view), Value(static_cast<long long>(index))});
  };
}

// 拖拽起点：`(row) → 路径列表`。返回单个字符串也收（只拖一项时更顺手），
// 空值/空列表表示不拖。路径必须是磁盘上真实存在的绝对路径——OLE 的
// CF_HDROP 只认这个。
DragPathSource wrapDragPathSource(const Value& fn) {
  if (!isCallable(fn)) return DragPathSource();
  return [fn](int row) {
    const Value produced = callScript(fn, {Value(static_cast<long long>(row))});
    std::vector<std::string> paths;
    if (produced.type() == Value::Type::kList) {
      for (const Value& item : produced.asList()) {
        const std::string path = item.toString();
        if (!path.empty()) paths.push_back(path);
      }
    } else if (produced.type() == Value::Type::kString) {
      const std::string path = produced.toString();
      if (!path.empty()) paths.push_back(path);
    }
    return paths;
  };
}

// 适配器对象（`ui.Adapter` 的子类实例）→ 五个回调属性。
//
// 为什么在 C++ 这一侧接线：脚本只能写 `lst.adapter = Mine()`，而要把它的
// 方法挂到五个回调字段上，得先能「按名字取一个绑定方法」——那是
// `host::Env::getAttr`（沿 MRO 查、绑 self）。取到的绑定方法直接交给下面
// 那几个 wrap*，于是**之后的调用路径与手写五条赋值完全相同**：没有多一层
// 分派，也没有「适配器模式慢一点」这种隐藏代价。
//
// 方法名与 Android 的 `RecyclerView.Adapter` 对齐：`get_count` /
// `get_item` / `create_view` / `bind_view` / `recycle_view`。不用
// `getItemCount` 那种驼峰：本语言的方法与属性一律蛇形（`row_height`、
// `on_select`），照抄 Android 会造出两套命名。
void attachAdapter(RecyclerView* list, const Value& adapter) {
  if (list == nullptr) return;
  if (!isInstance(adapter)) {
    diagnose("ui: adapter 需要一个适配器对象（ui.adapter() 的子类实例）");
    return;
  }
  const vm::Program* program = vm::currentProgram();
  if (program == nullptr) return;
  const host::Env env(*program);

  // 取一个方法。取不到就报出来——静默跳过会让「方法名拼错」退化成
  // 「列表空白」，而那个症状会把人引向数据源。
  auto method = [&env, &adapter](const char* name) -> Value {
    const host::Outcome found = env.getAttr(adapter, name);
    if (!found.ok() || !isCallable(found.value)) {
      diagnose(std::string("ui: 适配器没有可调用的方法 '") + name + "'");
      return Value();
    }
    return found.value;
  };

  const Value count = method("get_count");
  if (isCallable(count)) list->countSource = wrapCount(count);
  const Value item = method("get_item");
  if (isCallable(item)) list->itemSource = wrapItem(item);
  const Value factory = method("create_view");
  if (isCallable(factory)) list->rowFactory = wrapRowFactory(factory);
  const Value binder = method("bind_view");
  if (isCallable(binder)) list->rowBinder = wrapRowBinder(binder);
  const Value recycler = method("recycle_view");
  if (isCallable(recycler)) list->rowRecycler = wrapRowRecycler(recycler);
  list->notifyDataSetChanged();
}

}  // namespace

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
  if (kind == "code_editor" || kind == "codeeditor" || kind == "richtext") {
    return std::make_shared<CodeEditor>();
  }
  if (kind == "diff_view" || kind == "diffview" || kind == "compare_view" ||
      kind == "compareview") {
    return std::make_shared<DiffView>();
  }
  if (kind == "code_view") return std::make_shared<MarkdownCodeView>();
  if (kind == "markdown_preview" || kind == "markdownpreview") {
    return std::make_shared<MarkdownPreview>();
  }
  if (kind == "checkbox" || kind == "radio") return std::make_shared<OptionView>();
  if (kind == "radio_group") return std::make_shared<RadioGroup>();
  if (kind == "progress") return std::make_shared<ProgressBar>();
  if (kind == "slider") return std::make_shared<Slider>();
  if (kind == "combo") return std::make_shared<ComboBox>();
  if (kind == "groupbox") return std::make_shared<GroupBox>();
  if (kind == "tag") return std::make_shared<Tag>();
  if (kind == "divider") return std::make_shared<Divider>();
  if (kind == "image") return std::make_shared<ImageView>();
  if (kind == "photo" || kind == "photoview") return std::make_shared<PhotoView>();
  if (kind == "audio_player" || kind == "audioplayer") {
    return std::make_shared<AudioPlayer>();
  }
  if (kind == "choice") return std::make_shared<ChoiceCard>();
  if (kind == "breadcrumb") return std::make_shared<Breadcrumb>();
  if (kind == "list") return std::make_shared<ListView>();
  if (kind == "grid") return std::make_shared<GridView>();
  // 裸的 `RecyclerView` 没有默认项视图形状（`createRowView` 是纯虚的），
  // 所以脚本里只能拿到 `list` / `grid` / `tree` 这三个具体形态。
  if (kind == "tree") return std::make_shared<TreeView>();
  if (kind == "tabview" || kind == "tab") return std::make_shared<TabView>();
  if (kind == "scroll" || kind == "scrollview") return std::make_shared<ScrollView>();
  if (kind == "statusbar") return std::make_shared<StatusBar>();
  if (kind == "buttonbar") return std::make_shared<ButtonBar>();
  if (kind == "sidepanel") return std::make_shared<SidePanel>();
  return ViewPtr();
}

std::shared_ptr<Window> createWindow() { return std::make_shared<Window>(); }

}  // namespace ui
}  // namespace aipy
