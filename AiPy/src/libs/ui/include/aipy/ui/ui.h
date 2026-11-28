// `ui` pylib 的对外契约：一棵 View 树 + 一个原生窗口 + 属性驱动的系统行为。
//
// ── 为什么这里可以有 View / Window，而别处不行 ──
//
// 铁律一禁止的是**核心**认识界面：`include/` 与 `src/` 顶层不许有界面符号，
// 这样 AiPy 单独拿走时永远是「Python 语义 + C++ 速度」，不带一个窗口系统。
//
// 这个目录是**能力**，不是语言。它与 fs / os / threading 同一个身份：一个
// 可插拔的 pylib，不 import 就不进产物。所以这里出现 View 是对的——错的是
// 让 `src/vm/` 认识它。
//
// 与 AiUI 的关系：模型照着 AiUI 的设计走（View 树、单窗口、自绘），但
// **一行代码都不共享**。这里没有 `#include "AiUI/..."`。
//
// ── 与 AiUI 最本质的差别：行为是属性，不是子类 ──
//
// AiUI 里「能拖窗口」是 `View::setDragWindow`，「最大化按钮悬停弹吸附」是
// 标题栏类内部硬编码的三个按钮之一。结果是：想要一个长得不一样的标题栏，
// 你得写一个新的 C++ 类。
//
// 这里反过来——**任何 View 都可以靠属性获得系统行为**：
//
//     bar.dragable = True      # 这块区域按标题栏处理：拖动、双击最大化
//     box.role = "maximize"    # 系统识别为最大化按钮：悬停弹贴靠浮层
//     edge.resize = "left"     # 这块区域交给系统缩放
//
// 于是一个「标题栏」只是「一个 dragable 的容器，里面放几个按钮」，用脚本拼
// 出来即可。系统行为不与控件类型绑定，所以换布局、换顺序、换外观都不需要
// 碰 C++。这是本库存在的全部理由。
//
// ── 布局：View 是 Frame，GroupView 是 Linear ──
//
// 两层就够。`View` 把子视图叠在各自的位置上（Android 的 FrameLayout），
// `GroupView` 按主轴顺序排（LinearLayout）。两者都能装子视图，所以「容器」
// 与「控件」不是两种东西——那是数据，不是类型。
#pragma once

#include "aipy/value.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aipy {
namespace ui {

// ── 几何 ──
//
// 与 AiUI 的 Rect 同形（右下开区间），但**不复用**它的头：两个库各自演进，
// 共用类型会让「升级 UI 库」变成「升级 AiPy 核心」。
struct Rect {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;

  int width() const { return right - left; }
  int height() const { return bottom - top; }
  bool isEmpty() const { return right <= left || bottom <= top; }
  bool contains(int x, int y) const {
    return x >= left && x < right && y >= top && y < bottom;
  }
  Rect moved(int dx, int dy) const {
    return Rect{left + dx, top + dy, right + dx, bottom + dy};
  }
  Rect inset(int l, int t, int r, int b) const {
    return Rect{left + l, top + t, right - r, bottom - b};
  }
  Rect intersect(const Rect& o) const {
    Rect out{left > o.left ? left : o.left, top > o.top ? top : o.top,
             right < o.right ? right : o.right,
             bottom < o.bottom ? bottom : o.bottom};
    if (out.isEmpty()) return Rect{};
    return out;
  }
};

struct Size {
  int width = 0;
  int height = 0;
};

// 折线/多边形的顶点。为什么不用 `std::vector<Rect>` 或「一串 x,y 交错」：
// 前者表达不了任意形状，后者在 C++ 侧每次都要按 2 取模——脚本侧交错是不得已
// （没有元组），C++ 侧就该给它一个真类型。
struct Point {
  int x = 0;
  int y = 0;
};

// ── 路径 ──
//
// 图标与自定义绘制要它。坐标是 float：图标按 24 单位的网格设计，缩放到 16px
// 时每个单位只有 0.67 像素，取整会让线条抖动；而路径只在绘制那一刻有值，
// 不参与布局，所以不必为了整数丢掉精度。
//
// 只暴露四种段：直线、二次、三次、闭合。圆弧（SVG 的 `A`）在解析时先拆成
// 三次贝塞尔——那一步只在加载图标时做一次，而 Canvas 接口因此少一个方法。
struct Path {
  struct Command {
    enum class Kind : std::uint8_t { kMove, kLine, kQuad, kCubic, kClose };
    Kind kind = Kind::kMove;
    // kMove/kLine 用 x1,y1；kQuad 用控制点 (x1,y1) + 终点 (x2,y2)；
    // kCubic 用两个控制点 + 终点。
    float x1 = 0.0f;
    float y1 = 0.0f;
    float x2 = 0.0f;
    float y2 = 0.0f;
    float x3 = 0.0f;
    float y3 = 0.0f;
  };

  std::vector<Command> commands;

  void moveTo(float x, float y);
  void lineTo(float x, float y);
  void quadTo(float cx, float cy, float x, float y);
  void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
  void close();
  bool empty() const { return commands.empty(); }

  // 缩放到边长为 side 的正方形，再整体平移到 (dx, dy)。
  // 为什么缩放放在路径上而不是 Canvas 里：图标是「几何 + 一个比例」，
  // 在绘制时缩放会把每一次描边线宽也一起缩，而线宽应当独立于尺寸。
  Path scaled(float factor, float dx, float dy) const;
  // 几何包围盒（用于把设计网格居中到目标矩形）
  Rect boundsF() const;
};

// 32 位 ARGB；0 表示「不画」（不是黑色）
using Color = std::uint32_t;
constexpr Color kNoColor = 0;

// 尺寸字段的两个负值。脚本侧也认这两个数（`v.width = -2`），所以它们是契约。
// 为什么不用枚举：脚本里最自然的写法是 `width = "match"` 或 `width = -2`，
// 前者靠字符串解析，后者必须是一个约定的整数。
constexpr int kWrapSize = -1;
constexpr int kMatchSize = -2;

// 颜色解析：支持 "#RRGGBB"、"#AARRGGBB"、"r,g,b"、"r,g,b,a" 与少量颜色名。
// 解析失败返回 kNoColor——调用方据此保持原值，不静默变黑。
Color parseColor(const std::string& text);
std::string formatColor(Color color);
// 属性赋值用：接受字符串色值与整数色值（整数原样当 ARGB）。
// 为什么不在脚本侧统一成整数：`background = "#202020"` 好读，而
// `0xFF202020` 要写成 4279500832，完全没法看。
Color colorFromValue(const Value& value);

// ── 系统行为（属性驱动的核心） ──
//
// 命中测试的结果：窗口过程据此把坐标交给系统（拖动 / 缩放 / 吸附）还是留给
// 视图树。名字与语义对齐 WM_NCHITTEST，但不暴露那些常量。
enum class Hit {
  kClient,   // 客户区：正常投递给控件
  kCaption,  // 标题栏：拖动、双击最大化、右键系统菜单
  kLeft,
  kRight,
  kTop,
  kBottom,
  kTopLeft,
  kTopRight,
  kBottomLeft,
  kBottomRight,
  // 最大化按钮：交给系统后，悬停会弹出贴靠浮层（Snap Layouts）
  kMaximizeButton,
};

// 布局主轴方向 / 交叉轴对齐
enum class Orientation { kVertical, kHorizontal };
enum class Align { kStart, kCenter, kEnd };

// `Hit` 的脚本侧名字（"client" / "caption" / "left" / ... / "maximize"）。
// 为什么需要它：`win.hit_test(x, y)` 是验证「属性真的接管了系统行为」的唯一
// 入口——自动化测试点不动鼠标，但它可以问「这个坐标现在归谁」。脚本调试
// 自己的标题栏时也用得上。
const char* hitName(Hit hit);

// ── 绘制 ──
//
// 视图只通过这个抽象画东西，所以 `view.cpp` / `window.cpp` 里没有一行 Win32。
// 后端在 `native_gdiplus.cpp`（GDI+）。脚本自定义绘制也用同一个接口。
//
// ── 为什么这里只有「画什么」，没有「怎么画」──
//
// 每个方法的参数都是**后端的语言**：矩形、颜色、路径、字号。没有 `HPEN`、
// 没有 `GraphicsPath`、没有画刷对象。换一个图形 API（Cairo / Skia / Core
// Graphics）时，这个头一个字都不用改——那正是「绘制方式跨平台」的唯一判据。
//
// ── 位图为什么不在这里定义 ──
//
// 解码 PNG / SVG / ICO 是平台的事（Windows 用 WIC + GDI+），而 `Image` 只要
// 「能被画、能问尺寸、能变成窗口图标」。所以它是一个前向声明的类型，定义在
// `native.h`——即**契约在本文件、实现在后端**。这比把 GDI+ 的 `Bitmap*`
// 摆进对外头多一层间接，换来 `icon.cpp`（矢量图标、系统字形、缓存）完全
// 不必知道图形 API 是谁。
struct Image;

class Canvas {
 public:
  virtual ~Canvas() = default;

  virtual void fillRect(const Rect& area, Color color) = 0;
  virtual void fillRoundRect(const Rect& area, int radius, Color color) = 0;
  virtual void strokeRoundRect(const Rect& area, int radius, int thickness,
                               Color color) = 0;
  virtual void drawLine(int x1, int y1, int x2, int y2, int thickness,
                        Color color) = 0;
  // align: 0 左、1 居中、2 右；垂直方向恒居中。
  virtual void drawText(const std::string& utf8, const Rect& box, Color color,
                        int fontSize, bool bold, int align) = 0;
  virtual void fillEllipse(const Rect& area, Color color) = 0;

  // ── 任意路径 ──
  //
  // 图标需要它：一个「叉」「齿轮」都是若干折线与曲线。为什么不在 Canvas 上
  // 再加 fillPolygon / strokePolyline：多段闭合路径中间带洞（字母 O、齿轮
  // 中心孔）用单轮廓多边形填不出来。路径 + 后端的奇偶填充规则是唯一能表达
  // 它的形状，而后者只多两个方法。
  virtual void fillPath(const Path& path, Color color) = 0;
  virtual void strokePath(const Path& path, int thickness, Color color) = 0;

  // ── 位图 ──
  //
  // 整张图画进 area（不等比；等比与居中由 Icon 算好后传一个正方形容器）。
  // 缩放交给后端：GDI+ 的高质量插值在图标这种小图上比脚本里手算像素更好。
  virtual void drawImage(const Image& image, const Rect& area) = 0;

  // ── 系统图标字形 ──
  //
  // 最小化 / 最大化 / 关闭这些符号，Windows 自己画在标题栏上。它们的**唯一
  // 权威来源**是系统字体（Win10 的 "Segoe MDL2 Assets"，Win11 的
  // "Segoe Fluent Icons"）——手搓矢量线在 100% 缩放下看着还行，到 150% 就
  // 与原生的粗细对不上。所以这里按码点画一个字，字体由后端挑。
  //
  // 返回 false 表示「这个后端画不了这个码点」（系统没装图标字体、或者换了
  // 一个完全没有这种字体的平台）。调用方据此退回内置矢量几何——**这条返回值
  // 是「图标永远画得出来」的唯一保证**。
  virtual bool drawGlyph(int codepoint, const Rect& box, Color color,
                         int pixelSize) = 0;

  virtual void pushClip(const Rect& area) = 0;
  virtual void popClip() = 0;
  // 把原点平移到 (dx, dy)。子视图绘制前用它，配合 pushClip 实现局部坐标。
  // 为什么不给每个绘制方法加 offset 参数：那会让签名各多两个参数，而「平移」
  // 本来就该是一个可嵌套的状态。
  virtual void translate(int dx, int dy) = 0;
};

// 文本测量不在这个头里：它只有布局在用，属于 `src/native.h` 的内部契约。
// 放进对外头会让人以为脚本也能量字，而脚本侧的 `bounds` 已经把答案给了。

class View;
class Window;
class Painter;
class Icon;

using ViewPtr = std::shared_ptr<View>;
// 图标在脚本里是一个对象（`ui.icon("close")`），可以赋给按钮与窗口。
// 用 shared_ptr<const>：图标造出来之后不变，多个控件共用一个实例。
using IconPtr = std::shared_ptr<Icon>;

// 事件回调。参数按形状分（脚本侧只看得到这个）：
//   坐标事件 → [x, y]      （`def on_click(ev): ev[0] / ev[1]`）
//   按键事件 → [name]      （"Backspace" / "Return" / "Escape" ...）
//   无参事件 → None
using Handler = std::function<void(const Value&)>;

// ── Painter：脚本自定义绘制的入口 ──
//
// 包一层而不是把绘制方法挂到 View 上：两条属性表会撞名字（都有 width），
// 而 `def paint(p): p.fill_rect(...)` 这种写法必须一眼看出画的是「当前视图」。
//
// 只在 `on_paint` 回调期间有效；回调返回后 `canvas()` 变成 nullptr，方法全部
// 空操作。脚本把 painter 存进全局变量、下次重画再用就会撞上这条——那种写法
// 本来就该失效，因为画布随帧重建。
//
// 它同时带着**自己的尺寸**（`width` / `height` 属性）。为什么不是让脚本读
// `view.bounds` 再相减：那要求脚本在回调里记得住「当前视图是谁」，于是写成
// 一个全局变量，而那个变量在回调之外就过期了。`p.width` / `p.height` 是
// 「我正在画的这块有多大」，天然属于回调，没有过期问题。
class Painter {
 public:
  Painter(Canvas& canvas, const Rect& area)
      : canvas_(&canvas), width_(area.width()), height_(area.height()) {}
  Canvas* canvas() const { return alive_ ? canvas_ : nullptr; }
  int width() const { return width_; }
  int height() const { return height_; }
  void retire() { alive_ = false; }

 private:
  Canvas* canvas_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  bool alive_ = true;
};

// 包装成脚本对象。持有一份 shared_ptr：脚本可能把 painter 存起来，而画布在
// 回调返回后就随帧销毁了——`retire()` 之后所有方法变成空操作。
Value wrapPainter(const std::shared_ptr<Painter>& painter);

// ── View ──
//
// 所有控件的基类，同时也是一个「叠放容器」（Frame）：子视图按各自的 x/y
// 叠在同一个坐标系里。叶子控件只覆盖 `measureSelf` 与 `drawSelf`。
//
// **属性是数据，行为是解释**：`dragable` / `role` / `resize` 三个字段本身不
// 做事，由 `resolveHit` 读它们。所以加一种系统行为 = 加一个字段 + 在命中测试
// 里读它，不需要新控件类型。
class View : public std::enable_shared_from_this<View> {
 public:
  View();
  virtual ~View();

  View(const View&) = delete;
  View& operator=(const View&) = delete;

  // 脚本侧的类型名（报错文案与 `type(v)` 用）
  virtual const char* kind() const { return "view"; }
  // 点进来是否要拿键盘焦点。只有能打字的东西返回 true。
  virtual bool takesFocus() const { return false; }
  // 拿到焦点的那一刻。默认什么都不做；输入框在这里放光标。
  // 参数是本视图的局部横坐标——窗口知道点击位置，但「光标该落在第几个字」
  // 只有控件自己算得出来。
  virtual void focusAt(int localX) { (void)localX; }

  // ── 树 ──
  void add(const ViewPtr& child);
  bool remove(const ViewPtr& child);
  void clearChildren();
  const std::vector<ViewPtr>& children() const { return children_; }
  View* parent() const { return parent_; }
  // 按 id 深度优先找后代（含自身）
  ViewPtr find(const std::string& id) const;

  // ── 几何 ──
  const Rect& bounds() const { return bounds_; }
  // 窗口坐标系里的矩形。脚本读到的 `bounds` 是这一个——布局里关心的是
  // 「屏幕上在哪」，相对坐标只在父容器内部有意义。
  Rect absoluteBounds() const;
  Rect localRect() const { return Rect{0, 0, bounds_.width(), bounds_.height()}; }
  int dpi() const;

  // ── 布局 / 绘制 ──
  virtual Size measure(const Size& available);
  virtual void layout(const Rect& rect);
  void draw(Canvas& canvas);
  // 「我需要重画」。不做脏区，见 view.cpp 顶部。
  void requestLayout();
  void invalidate();

  // ── 命中 ──
  ViewPtr hitTest(int windowX, int windowY);
  // 最深一个「声明了系统行为」的视图说了算。
  Hit resolveHit(int windowX, int windowY) const;
  // 该点是否有视图要鼠标（有点击回调、有系统按钮角色、能拿焦点）。窗口过程
  // 用它决定「交给系统拖动」还是「留给控件」——这是自绘按钮能点的前提。
  bool wantsPointer(int windowX, int windowY);

  // ── 事件（窗口坐标）──
  bool dispatchMouseDown(int windowX, int windowY);
  bool dispatchMouseUp(int windowX, int windowY);
  void dispatchMouseMove(int windowX, int windowY);
  void dispatchMouseLeave();
  virtual bool dispatchKey(const std::string& key);
  virtual bool dispatchText(const std::string& utf8);
  // 清掉整棵树的键盘焦点（窗口在别的视图上按下时调）
  void clearFocus();

  // ── 属性（脚本可见，实现见 view.cpp 的 switch）──
  //
  // 返回 false 表示没有这个属性。绑定层据此报 AttributeError，而不是静默
  // 吞掉——拼错的属性名必须当场看见。
  //
  // 为什么不用 `MethodTable::properties` 直接指到字段：字段是直接成员，属性
  // 赋值要**做点事**（比如 `width = "wrap"` 要解析成 kWrapSize，改了要
  // requestLayout）。表里只放名字，语义留在这里。
  //
  // virtual 是给「子类拦自己的键」留的：`Button` 用它把 `role` 的默认外观
  // 补齐。表里仍然只有一份（`kViewProperties`），子类拦下来处理自己的键、
  // 其余交给基类。
  virtual bool setProperty(const std::string& name, const Value& value);
  virtual Value getProperty(const std::string& name) const;

  // ── 字段（属性表直接读写，所以是 public）──
  std::string id;
  std::string text;
  // 设计值（96 DPI）；kWrapSize = 按内容、kMatchSize = 撑满父容器
  int width = kWrapSize;
  int height = kWrapSize;
  int minWidth = 0;
  int minHeight = 0;
  // 显式定位。设了 x 或 y 后仍参与 GroupView 的流式布局？——不。见 group 的
  // 注释：设了位置的子视图被跳过，所以「定位」与「排队」是互斥的两种意图。
  int x = 0;
  int y = 0;
  bool hasPosition = false;

  int marginLeft = 0;
  int marginTop = 0;
  int marginRight = 0;
  int marginBottom = 0;
  int paddingLeft = 0;
  int paddingTop = 0;
  int paddingRight = 0;
  int paddingBottom = 0;
  // 线性布局里分剩余空间的权重；0 表示不参与
  float weight = 0.0f;

  Orientation orientation = Orientation::kVertical;
  Align crossAlign = Align::kStart;

  Color background = kNoColor;
  Color foreground = 0xFF202020;
  Color borderColor = kNoColor;
  int borderWidth = 0;
  int borderRadius = 0;
  int fontSize = 14;
  bool bold = false;
  // 文本水平对齐：0 左、1 中、2 右
  int textAlign = 0;

  // ── 图标 ──
  //
  // 叶子控件画内容时用它，文本控件把它放在文字左边/上边。为什么是 View 的
  // 字段而不是 Button 的：`icon` 是一个**外观**，任何控件都可能有——一个
  // 带图标的标签、一个带齿轮的输入框右端。挂在基类上，加控件不必重抄一遍。
  IconPtr icon;
  // 图标尺寸（设计值，0 = 跟随字号）。图标与文字的间距由 iconGap 给。
  int iconSize = 0;
  int iconGap = 6;
  // 图标相对文字的位置：0 只画图标、1 左、2 上、3 右。
  // 为什么不用枚举字符串：它在脚本里是 `icon_placement = "left"`，但 C++
  // 侧要在一个 switch 里用，整数最省事；字符串解析在 setProperty 收敛。
  int iconPlacement = 1;

  bool visible = true;
  bool enabled = true;
  // 悬停 / 按下（事件分发维护；控件绘制时读）
  bool hovered = false;
  bool pressed = false;
  // 悬停时换成这个前景色（0 = 不换，用 foreground）。
  //
  // 为什么需要它：底色一变，前景色可能就看不清了。最典型的是关闭按钮——
  // 平时透明底 + 深色图标，悬停时红底，而深色图标压在红底上几乎看不见
  // （对比度不足）。这种「底色换了、前景也得跟着换」的搭配只能显式声明，
  // 算不出来：从 `#C42B1C` 反推「配白字」需要一组视觉规则，而那不该藏在
  // 绘制代码里。
  //
  // 与 `background` 的悬停色都走「用户没设过才补」这条规矩，所以
  // `<Button role="close" hover_foreground="#000000"/>` 仍然说了算。
  Color hoverForeground = kNoColor;
  // 键盘焦点（只有 takesFocus() 为真的视图会拿到）
  bool focused = false;

  // ── 系统行为 ──
  // 这块区域按标题栏处理：按住拖动窗口、双击最大化、右键系统菜单。
  // **任何 View 都能开**，不限「标题栏」这种类型。
  bool dragable = false;
  // 边缘交给系统缩放："" / "left" / "right" / "top" / "bottom" /
  // "top-left" / "top-right" / "bottom-left" / "bottom-right"
  std::string resize;
  // 系统按钮角色："" / "minimize" / "maximize" / "close"。
  // "maximize" 交给系统处理（悬停弹贴靠浮层）；另外两个在点击时由窗口执行。
  std::string role;

  // ── 回调 ──
  Handler onClick;
  Handler onMouseDown;
  Handler onMouseUp;
  Handler onMouseMove;
  Handler onMouseLeave;
  Handler onKey;
  // 自定义绘制：参数是 Painter
  Handler onPaint;

  Window* window() const { return window_; }
  bool hasWindow() const { return window_ != nullptr; }

  // 挂到窗口（由 Window 递归调用；脚本不该直接调）
  void attach(Window* window);
  void detach();

 protected:
  // 画自己（局部坐标；底色与边框已由 draw 处理）
  virtual void drawSelf(Canvas& canvas);
  // 画完子树之后的浮层（光标等）
  virtual void drawOverlay(Canvas& canvas);
  // 内容期望尺寸，不含 padding
  virtual Size measureSelf(const Size& available);
  // 摆放子视图；content 已去掉 padding，是局部坐标
  virtual void layoutChildren(const Rect& content);
  // 点击是否算命中本控件（按钮可在松开时确认仍在内部）
  virtual bool acceptsClick(int localX, int localY) const;
  // `role` 被赋成一个系统按钮角色之后的外观补偿。
  //
  // 为什么放在这里而不是让脚本自己写：一个「最小化按钮」的全部意义就是
  // 「长得像系统的最小化按钮、点了会最小化」。前半句不该由用户重复三遍
  // （图标 + 只用图标 + 透明底 + 去掉内边距…），否则 `role` 就只是一半的
  // 属性——**声明了行为，却把外观留给每个人自己拼**。
  //
  // 只补「用户没设过的」：已经给了 `icon` 的不会被盖掉，所以
  // `role="close" icon="my.svg"` 仍然画自己的图。
  virtual void applyRoleDefaults();
  // 把「由窗口状态决定的外观」同步到字段上，在每次绘制前调一次。
  //
  // 目前只有一件事：`role="maximize"` 的按钮图标要随窗口在「最大化 / 恢复」
  // 之间切。放成一个勾子而不是写在 `Button::drawSelf` 里，是因为它是
  // 「状态 → 外观」这一类的通例（将来还有「窗口失活时标题变灰」之类）。
  virtual void syncWindowState();
  // 这一帧真正会用来画文字与图标的颜色。
  //
  // 抽出来不只是为了复用：它同时是**可断言的形式**。悬停变色这种事，
  // 脚本层拿不到屏幕像素（没有截图能力），能手断言的只有「状态位对不对」
  // 与「算出来的颜色对不对」。这里暴露后者——`drawSelf` 画的就是它，
  // 不是另算一遍。
  virtual Color effectiveForeground() const;

  Rect contentRect() const;
  // 扣掉 padding 后的可用空间
  Size contentSize(const Size& available) const;
  // 设计值 → 物理像素
  int scale(int designValue) const;

  std::vector<ViewPtr> children_;

 private:
  ViewPtr self();
  void attachTree(Window* window);
  void detachTree();
  void drawChildren(Canvas& canvas);

  Rect bounds_{};
  View* parent_ = nullptr;
  Window* window_ = nullptr;
  Size measured_{};
};

// ── GroupView：按主轴顺序排子视图（Linear）──
//
// 只有它做「流式布局」。`View` 是 Frame（子视图叠在各自位置），两者的差别
// 只有 `layoutChildren`——这也是「容器与控件不是两种东西」的具体含义。
class GroupView : public View {
 public:
  GroupView();
  const char* kind() const override { return "group"; }

  Size measureSelf(const Size& available) override;
  void layoutChildren(const Rect& content) override;
};

// ── Icon：一个能画出来的符号 ──
//
// ── 三种来源，一个类型 ──
//
// 1. **系统字形**（`ui.icon("close")`）：最小化 / 最大化 / 还原 / 关闭。
//    这些符号 Windows 自己画在标题栏上，唯一权威来源是系统图标字体
//    （Win10 "Segoe MDL2 Assets"、Win11 "Segoe Fluent Icons"）。手搓矢量
//    在 100% 缩放下看着像，到 150% 就与原生的粗细对不上——而标题栏按钮恰好
//    是用户对照「原生窗口」最直接的那一处。
//
// 2. **位图**（`ui.icon("logo.png")`）：PNG / JPG / BMP / ICO。打包时进
//    `assets/`，运行时从资源区读出来解码。这是用户自己图形的通道。
//
// 3. **矢量**（`ui.icon("gear.svg")`）：SVG 的路径子集（`M L H V C S Q T Z`
//    与 `A`，拆成三次贝塞尔）。为什么手写解析器：SVG 是文本格式，需要的那
//    一小组命令不到两百行，而拖进一个完整 SVG 引擎（几十万行 + 一整套
//    CSS）只为画一个图标不划算——与 `json` 自己做编解码同一个判断。
//
// ── 为什么三种要合成一个类型 ──
//
// 脚本写 `b.icon = ui.icon("close")`，不该关心它是字形还是位图。`drawInto`
// 里一个 switch 把三种情况收敛掉，于是「给按钮加图标」「给窗口设任务栏
// 图标」是同一件事的两种用法。
class Icon {
 public:
  enum class Source : std::uint8_t {
    kGlyph,    // 系统字体里的一个码点
    kBitmap,   // 解码好的位图
    kVector,   // 一组路径（SVG 或内置几何）
  };

  Icon();
  ~Icon();
  Icon(const Icon&) = delete;
  Icon& operator=(const Icon&) = delete;

  // ── 造 ──
  // 名字对应的内置图标。认得的名字见 `iconNames()`；不认识返回空。
  // 这里只造内置几何与系统字形，不碰资源——所以失败是「拼错名字」而不是
  // 「资源没打进产物」，两种错分开说。
  static IconPtr builtin(const std::string& name);
  // 从打包产物里的资源造。`name` 是资源名（`assets/` 相对路径去扩展名）。
  // 失败时 `error` 说明是「没这个资源」还是「解码失败」。
  static IconPtr fromResource(const std::string& name, std::string* error);
  // 按文件名后缀选：认得的图片/SVG 后缀走解码，其余当内置名字。
  // `ui.icon("close")` 与 `ui.icon("logo.png")` 共用这一个入口。
  static IconPtr create(const std::string& name, std::string* error);
  // 从几何直接造（SVG 解析、测试、以及将来从代码生成图标）。
  // `gridWidth`/`gridHeight` 是这些路径坐标所在的网格，绘制时按它等比缩放。
  static IconPtr fromVector(std::vector<Path> paths, float gridWidth,
                            float gridHeight, bool stroke);
  // 从解码好的位图造。`image` 由平台层给（`native::loadImage`），
  // 内在尺寸从它那里问。
  static IconPtr fromImage(std::shared_ptr<Image> image);

  // ── 问 ──
  Source source() const { return source_; }
  // 造它时用的名字（`"close"` / `"logo.svg"`）。空表示不是按名字造的
  // （`fromVector` / `fromImage`）。
  //
  // 为什么要记它：`role="maximize"` 的按钮要在「最大化 / 恢复」之间换图标，
  // 而「当前画的是哪一个」是脚本与测试唯一能断言的证据——`source` 都是
  // `glyph`，光看它分不出方框与叠层方框。
  const std::string& name() const { return name_; }
  // 内在尺寸（位图是像素，矢量/字形是设计网格）。位图用它算等比缩放。
  Size intrinsicSize() const { return intrinsic_; }
  // 脚本侧的来源名："glyph" / "bitmap" / "vector"。
  const char* sourceName() const;

  // ── 画 ──
  // 把图标等比缩放进 area 并居中。为什么不等比拉满：图标被拉成椭圆比留白
  // 难看得多，而留白在按钮里本来就由 padding 控制。
  void drawInto(Canvas& canvas, const Rect& area, Color tint) const;
  // 造平台图标句柄（给窗口的任务栏图标）。失败返回 nullptr。
  void* platformHandle() const;

 private:
  friend class Window;

  void drawVector(Canvas& canvas, const Rect& area, Color tint,
                  const std::vector<Path>& paths, bool stroke) const;
  // 目标矩形里按内在比例居中后的正方形区域。
  Rect squareIn(const Rect& area) const;

  Source source_ = Source::kGlyph;
  // 造它时用的名字（`fromVector` / `fromImage` 造的是空）。
  std::string name_;
  Size intrinsic_{};
  // 矢量路径所在的网格尺寸（绘制时缩放基准）。与 intrinsic_ 分开是因为
  // 位图的内在尺寸就是像素，而矢量/字形有「设计网格」这一层。
  float gridWidth_ = 24.0f;
  float gridHeight_ = 24.0f;
  // kGlyph：系统图标字体里的码点
  int codepoint_ = 0;
  // kVector：设计网格里的路径（尚未缩放）
  std::vector<Path> paths_;
  // kVector 的描边还是填充。系统符号都是细线（描边），内置图形用填充。
  bool stroke_ = true;
  // kBitmap：后端的不透明位图
  std::shared_ptr<Image> image_;
  // 字形画不出来时的兜底几何（同一码点对应的手搓矢量）。
  // 为什么存在 Icon 里而不是绘制时现造：它不是「每次重画算一遍」的东西，
  // 而是这个图标的第二形态——只在系统缺字体时启用，造一次就够。
  std::vector<Path> fallback_;
  bool fallbackStroke_ = true;
};

// 名字 → 内置图标。`ui.icons()` 返回这个列表，报错时也用它列「认得的」。
std::vector<std::string> iconNames();
// `Icon::Source` 的脚本可见名字
const char* iconSourceName(Icon::Source source);

// ── 叶子控件 ──

// 纯文本。`text` 里的 "\n" 换行（每行独立测宽，取最大）。
class Label : public View {
 public:
  Label();
  const char* kind() const override { return "label"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
};

// 按钮：悬停变亮/变暗。点击在「按下与松开都在内部」时算数。
class Button : public View {
 public:
  Button();
  const char* kind() const override { return "button"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  void applyRoleDefaults() override;
  void syncWindowState() override;
  Color effectiveForeground() const override;

 private:
  // 用户是否**显式**设过这两项。`role` 的默认外观只补没设过的，
  // 所以 `<Button icon="x.svg" role="close"/>` 与
  // `<Button role="close" icon="x.svg"/>` 结果相同——两种顺序都该赢的
  // 是用户写的那个值。
  bool iconSet_ = false;
  bool backgroundSet_ = false;
  bool placementSet_ = false;
  // 用户是否**显式**把底色设成透明（`background = "transparent"`）。
  //
  // 这与「background == kNoColor」不是同一件事：`role` 补出来的透明底是为了
  // 让系统按钮平时不画底，而用户显式设成 transparent 是「别给我任何底色」。
  // 两者在绘制上必须分开——前者悬停时该浮出一层覆盖（那是系统按钮的行为），
  // 后者连悬停都不该画。
  bool explicitTransparent_ = false;
  // 用户是否显式设过 `hover_foreground`。`role="close"` 会补白色前景，
  // 但用户自己指定的颜色必须赢。
  bool hoverForegroundSet_ = false;
  // 悬停底色是否由系统按钮的规矩给（close 红、其余灰），而不是从当前
  // background 的明暗推。`role` 补出透明底时它才为真——用户自己设了
  // 底色的按钮，悬停仍按那个底色的明暗走。
  bool systemHover_ = false;
  // `role="maximize"` 专用的图标：两个都预先造好，按窗口状态换着用。
  //
  // 为什么不每次画的时候造一个：`Icon::builtin` 要查符号表、建兜底几何，
  // 而绘制每帧都发生。两个按钮各存一份，代价只是几百字节。
  IconPtr maximizeIcon_;
  IconPtr restoreIcon_;
  // 上一次同步时窗口是否最大化。只在状态变化时才换 icon，避免每帧都
  // 走一遍 `applyRoleDefaults` 里的 requestLayout。
  bool lastMaximized_ = false;
  bool maximizeStateKnown_ = false;
};// 单行输入框。真的能收字符、能显示并移动光标——「能打字」是输入框唯一的
// 判据，一个只画方框的假输入框在示例里会立刻露馅。
class Input : public View {
 public:
  Input();
  const char* kind() const override { return "input"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool dispatchKey(const std::string& key) override;
  bool dispatchText(const std::string& utf8) override;

  // 光标放到离 (localX, localY) 最近的位置（点进来时调）
  void placeCaretAt(int localX);
  void setCaretToEnd();
  void insertText(const std::string& utf8);
  void backspace();
  void eraseForward();
  // takesFocus() 为真时，窗口在点中后调它放光标
  void focusAt(int localX) override { placeCaretAt(localX); }

 private:
  // 文本实际占的像素宽度（按当前字号）
  int textWidth(const std::string& value) const;
  // 光标在第 byteIndex 字节处时的像素位置（相对文本起点）
  int caretOffset(std::size_t byteIndex) const;
  // 保证光标在可视区内（推进 scroll_）
  void ensureCaretVisible();
  // 删掉 [begin, end) 的字节
  void eraseRange(std::size_t begin, std::size_t end);

  // 光标位置（UTF-8 字节下标）
  std::size_t caret_ = 0;
  // 文本比框宽时，文本整体左移的像素数
  int scroll_ = 0;
};

// ── Window ──
//
// 一个窗口 = 一个原生 HWND + 一棵 View 树。消息循环在 `show()` 里跑（阻塞），
// 与 `os.tray.run()` 同一个模型：脚本最后一句是 `win.show()`，之后一切由
// 回调驱动。
//
// **一个进程一个窗口。** 脚本模型里没有「哪个窗口」的概念（事件坐标不带窗口
// 身份），多窗口需要先设计那件事。要同时开两个界面，起两个进程。
class Window : public std::enable_shared_from_this<Window> {
 public:
  Window();
  ~Window();

  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  // ── 内容 ──
  void setContent(const ViewPtr& root);
  ViewPtr content() const { return content_; }
  ViewPtr find(const std::string& id) const;

  // ── 外观（字段，属性表直接读写）──
  std::string title = "AiPy";
  Color background = 0xFFF3F3F3;
  // 是否隐藏**系统标题栏**（不是去掉边框）。
  //
  // ── 这两个概念必须分开，它们是完全不同的两件事 ──
  //
  // `system_frame = False` 只是「标题栏那一条不要，客户区自己画」。**边框、
  // 圆角、投影、贴边吸附、八向缩放全部保留**——那些是 DWM 画的，只要
  // `WS_CAPTION | WS_THICKFRAME` 还在，它们就还在。
  //
  // 早先这里把 `system_frame = False` 实现成了 `WS_POPUP`（真的无边框），
  // 那会连带丢掉投影、圆角与缩放，而用户想要的只是「标题栏我自己画」。
  // 判据：Windows 上「无边框」是靠 `WS_POPUP` 达成的，「无标题栏」是靠
  // `WM_NCCALCSIZE` 把标题栏那条收回客户区——后者与边框无关。
  //
  // 所以现在的语义：True = 系统标题栏（显示标题文字与系统按钮）；
  // False = 隐藏系统标题栏，客户区从窗口最顶端开始，由任意 `dragable`
  // 容器自己画。
  bool systemFrame = true;
  // 无边框窗口：真的去掉 WM_CAPTION/WS_THICKFRAME（全屏、弹窗、启动画面）。
  // 与 systemFrame 正交：`edgeless = True` 时边框与标题栏都没了，拖动与
  // 缩放只能靠 dragable / resize 属性——那时用户不知道边界在哪，所以这是
  // 需要显式声明的少数场景。
  bool edgeless = false;
  bool resizable = true;
  bool minimizable = true;
  bool maximizable = true;
  // 初始尺寸与最小尺寸（设计值）
  int initialWidth = 900;
  int initialHeight = 620;
  int minWidth = 320;
  int minHeight = 220;

  // 窗口图标（任务栏 / Alt+Tab / 标题栏左侧）。空表示用 launcher 自带的
  // 那个默认图标——也就是完全不碰，让系统按 exe 的嵌入资源决定。
  IconPtr icon;

  // ── 生命周期 ──
  // 建窗口并跑消息循环；返回时窗口已关闭。返回 false 表示创建失败。
  bool show();
  // 只建窗口，不进消息循环。
  bool create();
  void close();
  bool isOpen() const;

  Size clientSize() const;
  int dpi() const;
  // 非客户区四条边的宽度（物理像素）。边框还在时左/右/下有值；隐藏系统
  // 标题栏时上为 0，其余三条不变——这是「无标题栏 ≠ 无边框」的可验证形式。
  // 窗口没建时返回全 0。
  Rect frameInsets() const;
  // 立即排布一次（没有窗口也能算坐标）。
  //
  // 为什么要它：`bounds` 只有在排布之后才有值，而排布原本只发生在 WM_SIZE
  // 与绘制前。于是「show() 之前读 bounds」会得到一串 0，测试里也没法量布局。
  // 与其让脚本记这个时序，不如给一个明确的入口。
  void layoutNow();

  void invalidate();
  void requestLayout();

  // 定时器：窗口显示后开始计时，到点调 fn 一次。脚本写
  // `win.after(500, tick)`。拖动窗口时消息循环照常跑，所以它同时是「延时任务」
  // 与「动画帧」——不需要另造一套。
  void after(int milliseconds, const Handler& fn);
  // 取消全部未触发的定时器（关窗时调，避免回调打到已销毁的窗口上）
  void cancelTimers();

  // ── 事件 ──
  Handler onClose;
  Handler onResize;
  Handler onKey;

  // ── 平台层入口（native_win32.cpp 调用；测试也直接调）──
  Hit hitTest(int windowX, int windowY);
  ViewPtr hitView(int windowX, int windowY);
  bool wantsPointer(int windowX, int windowY);
  void mouseDown(int windowX, int windowY);
  void mouseUp(int windowX, int windowY);
  void mouseMove(int windowX, int windowY);
  void mouseLeave();
  bool keyDown(const std::string& key);
  bool textInput(const std::string& utf8);
  // 系统按钮动作（role 属性触发）
  void performRole(const std::string& role);
  void toggleMaximize();
  void minimize();
  // 窗口当前是否最大化。`role="maximize"` 的按钮靠它决定画哪个图标。
  bool isMaximized() const;
  void dispatchClose();
  void dispatchResize(int width, int height);
  // 到点的定时器；平台层在 WM_TIMER 里调
  void timerFired(unsigned id);
  // 排布（若需要）并画进 canvas
  void paintInto(Canvas& canvas);
  // 窗口创建后把积压的定时器挂上（`after` 可能在 create 之前调）
  void flushTimers();

  void* nativeHandle() const { return handle_; }
  void setNativeHandle(void* handle) { handle_ = handle; }

  // 属性读写（脚本可见）。表在 objects.cpp，语义在这里——与 View 同一分工。
  bool setProperty(const std::string& name, const Value& value);
  Value getProperty(const std::string& name) const;

 private:
  void layoutIfNeeded();

  struct Impl;
  std::unique_ptr<Impl> impl_;
  ViewPtr content_;
  void* handle_ = nullptr;
};

// ── 脚本侧对象 ──
//
// 把 View / Window / Icon 包成 kObject（带方法表与属性表）。包装对象持有一份
// shared_ptr，所以父子树与脚本变量共享同一个实例。
Value wrapView(const ViewPtr& view);
Value wrapWindow(const std::shared_ptr<Window>& window);
Value wrapIcon(const IconPtr& icon);
// 从脚本对象取回 View / Icon。类型不对（或是 None）返回空。
ViewPtr unwrapView(const Value& value);
IconPtr unwrapIcon(const Value& value);

// ── 构造控件（`ui.label("hi")` 这一步）──
//
// 返回裸 ViewPtr，包装留给调用方：工厂函数要先把构造参数（文字、id）填进去，
// 再包成脚本对象——先包再写属性会白白多一次 requestLayout。
ViewPtr createView(const std::string& kind);
std::shared_ptr<Window> createWindow();

}  // namespace ui
}  // namespace aipy
