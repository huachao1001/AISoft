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
#include <unordered_map>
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
  // 向外扩（负数是向内收）。阴影、聚焦光晕要画在自己边界之外时用它。
  Rect inflated(int dx, int dy) const {
    return Rect{left - dx, top - dy, right + dx, bottom + dy};
  }
  Rect inflated(int all) const { return inflated(all, all); }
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

// ── 颜色的算术 ──
//
// 控件的分层色不该写死：描边要跟着底色走（浅底叠淡墨、深底叠淡白），悬停要
// 在底色上叠一层。写死一组灰时，换一个底色就会露出「这条边界与背景同色」
// 或「深色底上一条刺眼的白线」——而那两处正是「边框像被截掉」的常见原因。
//
// 全部 inline：它们只在绘制时用，跨编译单元调用在本项目（关 /GL）无法内联，
// 而每帧每个控件都要算几次。
inline int colorRed(Color color) {
  return static_cast<int>((color >> 16) & 0xFFu);
}
inline int colorGreen(Color color) {
  return static_cast<int>((color >> 8) & 0xFFu);
}
inline int colorBlue(Color color) { return static_cast<int>(color & 0xFFu); }
inline int colorAlpha(Color color) {
  return static_cast<int>((color >> 24) & 0xFFu);
}
inline Color makeColor(int r, int g, int b, int a = 0xFF) {
  return (static_cast<Color>(a & 0xFF) << 24) |
         (static_cast<Color>(r & 0xFF) << 16) |
         (static_cast<Color>(g & 0xFF) << 8) | static_cast<Color>(b & 0xFF);
}
// base 上叠 over，ratio 是 over 的浓度（0 = 全是 base，1 = 全是 over）。
inline Color blendColor(Color base, Color over, float ratio) {
  if (ratio <= 0.0f) return base;
  if (ratio >= 1.0f) return over;
  auto mix = [ratio](int b, int o) {
    return static_cast<int>(static_cast<float>(b) +
                            (static_cast<float>(o) - static_cast<float>(b)) * ratio +
                            0.5f);
  };
  return makeColor(mix(colorRed(base), colorRed(over)),
                   mix(colorGreen(base), colorGreen(over)),
                   mix(colorBlue(base), colorBlue(over)),
                   colorAlpha(base));
}

// 依底色明暗派生描边色：浅底叠淡墨、深底叠淡白。
//
// 为什么控件不该写死描边色：换主题、换宿主底色时，固定灰要么糊进背景
// （「边框像被截掉了」），要么在深底上刺眼。percent 是叠上去的墨色浓度。
inline Color edgeOn(Color background, int percent = 18) {
  const int luma = (colorRed(background) * 299 + colorGreen(background) * 587 +
                    colorBlue(background) * 114) /
                   1000;
  const Color ink = luma < 128 ? 0xFFFFFFFF : 0xFF000000;
  return blendColor(background, ink, static_cast<float>(percent) / 100.0f);
}

// ── 主题：一棵视图树共用的调色板 ──
//
// ── 为什么要有它 ──
//
// 早先每个控件各写一组灰（`#E8E8E8` / `#C8C8C8` / `#202020`）。三种症状随之
// 出现，而且都不是「某个值不好看」能修的：
//
//   1. 同一排控件深浅不一：输入框的描边、下拉框的描边、单选圈的描边各挑
//      了一个相近的灰，放在一行里肉眼就能看出不是一套。
//   2. 换深色要改 N 个文件，而漏掉一个的症状是「那一块白得发光」。
//   3. 悬停色只能从底色的明暗推，推出来的灰与系统里任何一个按钮都不一样。
//
// 所以颜色按**用途**命名（body / text / controlBorder / accent…），控件只
// 认名字。换主题 = 换一份取值，绘制代码一行不动。
struct Theme {
  // ── 底色 ──
  Color body = 0xFFF3F4F6;
  Color tool = 0xFFF7F8FA;
  Color pane = 0xFFFFFFFF;

  // ── 分隔线 ──
  Color line = 0xFFDDDDDD;
  Color lineSoft = 0xFFF3F4F6;
  Color lineHead = 0xFFE5E7EB;
  Color headerBg = 0xFFF9FAFB;

  // ── 文字 ──
  // 正文取 #202020：这是本库一直以来的默认前景，主题沿用同一个值，
  // 脚本里已有的 `foreground = "#202020"` 不会因为引入主题而突然变浅。
  Color text = 0xFF202020;
  Color textHead = 0xFF555555;
  Color textMuted = 0xFF666666;
  Color textFaint = 0xFFAAAAAA;
  Color ink = 0xFF444444;

  // ── 链接 / 选中 / 悬停 ──
  Color link = 0xFF2563EB;
  Color linkHover = 0xFFE8F0FE;
  Color currentBg = 0xFFEFF6FF;
  Color selBg = 0xFFDBEAFE;
  Color rowHover = 0xFFF7F8FA;
  Color hover = 0xFFF3F4F6;
  Color activeInk = 0xFF1D4ED8;

  // ── 按钮 ──
  Color btnHoverBg = 0xFFF0F4F9;
  Color btnDownBg = 0xFFE4EBF3;
  Color btnDisBg = 0xFFF8F8F8;

  // ── 状态栏标签 ──
  Color tagBg = 0xFFCFE2FF;
  Color tagInk = 0xFF084298;

  // ── 对话框底色 ──
  Color dialogBg = 0xFFF0F7FC;

  // ── 输入类控件 ──
  Color inputBg = 0xFFFFFFFF;
  // 输入框聚焦时那圈描边。**它就是 accent，不是另一个蓝。**
  //
  // 早先这里是 #60A5FA（比 accent 浅两档）。单个控件看着没问题，但一屏里
  // 进度条、滑块、选中卡、主按钮都是 accent —— 于是同一份配色出现两种蓝，
  // 用户的原话是「输入框边框的蓝色要深一些，参考 AiZip 的配色」。
  //
  // AiZip 的生成主题（`aiui_themes.cpp`）只覆盖了 controlBorder / accent 那
  // 一组，把强调色收到 #2563EB，而 inputFocus 留在浅色的默认值上——两条路
  // 就分叉了。这里不再给它一个独立取值：**改 accent 时它跟着变**，那才是
  // 「一套配色」的意思。
  Color inputFocus = 0xFF2563EB;
  // 控件默认描边：输入框、下拉框、单选/复选、分组框共用同一支。各控件仍可
  // 单独覆盖，但默认外观要对齐，否则同一排控件会深浅不一。
  Color controlBorder = 0xFFD0D5DD;

  // ── 强调色 ──
  // 主行动（确定按钮）、输入光标、聚焦描边、进度条共用。改这一处就能整体
  // 换色，不要让各控件各自挑一个相近的蓝。
  Color accent = 0xFF2563EB;
  Color accentHover = 0xFF1D4ED8;
  Color accentDown = 0xFF1A43BD;
  Color accentInk = 0xFFFFFFFF;

  // ── 标题栏 ──
  Color titleBg = 0xFFFFFFFF;
  Color titleBgInactive = 0xFFFFFFFF;
  Color titleText = 0xFF1A1A1A;
  Color titleTextInactive = 0xFF999999;
  Color titleButtonHover = 0xFFE8E8E8;
  Color titleButtonDown = 0xFFD8D8D8;
  // Windows 自己的关闭按钮是品牌红 #C42B1C（不是 #E81123——那是更早的
  // 设计稿）。本库一直用 #C42B1C，主题沿用它。
  Color closeHover = 0xFFC42B1C;
  Color closeDown = 0xFFB02318;
  Color closeInk = 0xFFFFFFFF;
  Color titleLine = 0xFFE5E5E5;

  // ── 面包屑 / 分隔符 ──
  Color separator = 0xFF9CA3AF;
  Color currentInk = 0xFF111111;

  // ── 图标 ──
  Color iconMuted = 0xFF6B7280;

  // ── 滚动条（浮层）──
  //
  // 取自 AiUI `ScrollBarStyle` 的中性灰。放在主题里而不是写死在
  // `ScrollBarStyle` 的默认值上：深色主题下那两个浅灰会亮得像一条白杠。
  Color scrollThumb = 0xFFC4C8D0;
  Color scrollThumbHover = 0xFFA8AEB8;
};

// 没挂到任何视图树时用的兜底色（布局阶段还没建窗、或视图是孤立的）。
const Theme& defaultTheme();
// 主题名：`view.theme = "dark"`。认不出的名字返回空指针（调用方报错，
// 不静默退回浅色——拼错 `theme = "drak"` 的症状会变成「设了没生效」）。
const Theme* themeByName(const std::string& name);
// 主题名列表（`ui.themes()`，报错时也用它列「认得的」）。
std::vector<std::string> themeNames();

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
  // 指定字体族；family 为空或后端不用时退回 drawText。
  virtual void drawTextStyled(const std::string& utf8, const Rect& box,
                              Color color, int fontSize, bool bold, int align,
                              const std::string& family) {
    (void)family;
    drawText(utf8, box, color, fontSize, bold, align);
  }
  virtual void fillEllipse(const Rect& area, Color color) = 0;

  // ── 编辑类文本：一次排版，按排版原点画 ──
  //
  // `drawText` 走的是 GDI+ 的 `DrawString`，它在文字左侧自带 em/6 的排版
  // 留白。那个留白对「一段居中/右对齐的文字」是有益的，但对**输入框**是
  // 致命的：字形从 box.left + 2 开始，而插入点按前缀推进量算，于是光标永远
  // 比字靠左几个像素——用户看到的就是「输入框里的光标位置不对」。
  //
  // `drawRun` 去掉那层留白：字形从 box.left 开始，纵向与 `drawText` 一样
  // 居中。它与 `native::advanceText` / `native::runOffsets` 共用同一套排版
  // 格式，所以「画在哪」与「插入点在第几像素」天然一致。
  virtual void drawRun(const std::string& utf8, const Rect& box, Color color,
                       int fontSize, bool bold) = 0;
  // 逐个字形画在 `offsets[i]` 处（相对 `originX`，垂直方向以 `box` 居中）。
  //
  // ── 为什么不直接用上面的整串 `drawRun` ──
  //
  // `ClearTypeGridFit` 会按**整串**重新分摊亚像素推进量：字符串一变长，
  // 分摊结果就变，前面每个字都可能动 1px。实测「末尾多一个字母」时，
  // 24 次里有 7 次前面的字形像素变了——用户看到的就是「打一个字，前面的字
  // 轻微后挪」。换成逐字按固定原点绘制后是 0 次。
  //
  // 所以输入框走这条路：插入点表（`native::runOffsets`，前缀推进量）既是
  // 光标位置，也是每个字形的绘制原点。一个字符画在哪，只取决于它前面有多少
  // 字，与它后面有几个字无关。这条是「打字时已输入的字不动」的**唯一**保证。
  virtual void drawRunAt(const std::string& utf8, const std::vector<int>& offsets,
                         int originX, const Rect& box, Color color, int fontSize,
                         bool bold) = 0;

  // ── 等宽字体的同源入口 ──
  //
  // 代码编辑器必须等宽，否则行号、选区、Tab 与插入点会互相错位。这里保留
  // 独立的入口而不是改 drawRun / drawRunAt 的签名：旧调用方（Input）与任何
  // 外部 Canvas 实现都不必跟着改；后端没实现时默认退回比例字体。
  virtual void drawRunMono(const std::string& utf8, const Rect& box, Color color,
                           int fontSize, bool bold) {
    drawRun(utf8, box, color, fontSize, bold);
  }
  // 指定字体族与斜体的同源入口；family 为空退回默认族，后端不支持时退回普通 drawRun。
  virtual void drawRunStyled(const std::string& utf8, const Rect& box,
                             Color color, int fontSize, bool bold,
                             bool italic, const std::string& family) {
    (void)italic;
    (void)family;
    drawRun(utf8, box, color, fontSize, bold);
  }
  virtual void drawRunMonoStyled(const std::string& utf8, const Rect& box,
                                 Color color, int fontSize, bool bold,
                                 bool italic, const std::string& family) {
    (void)italic;
    (void)family;
    drawRunMono(utf8, box, color, fontSize, bold);
  }
  virtual void drawRunAtMono(const std::string& utf8,
                             const std::vector<int>& offsets, int originX,
                             const Rect& box, Color color, int fontSize,
                             bool bold) {
    drawRunAt(utf8, offsets, originX, box, color, fontSize, bold);
  }

  // ── 任意路径 ──
  //
  // 图标需要它：一个「叉」「齿轮」都是若干折线与曲线。为什么不在 Canvas 上
  // 再加 fillPolygon / strokePolyline：多段闭合路径中间带洞（字母 O、齿轮
  // 中心孔）用单轮廓多边形填不出来。路径 + 后端的奇偶填充规则是唯一能表达
  // 它的形状，而后者只多两个方法。
  virtual void fillPath(const Path& path, Color color) = 0;
  virtual void strokePath(const Path& path, int thickness, Color color) = 0;
  // 线宽带小数。
  //
  // ── 为什么需要这一条 ──
  // 图标线宽来自「1.5 个网格单位 × 缩放系数」：24 网格画到 28px 时是 1.75px。
  // 整数接口只能取 1 或 2，而 2 会整条盖满两行像素、没有抗锯齿灰边——同一排
  // 图标看起来就比原版粗一档、黑一档（实测深色像素占比 0.0451 vs 0.0279）。
  //
  // GDI+ 的 `Pen` 本来就收浮点宽度，整数那条反而是损失精度的封装。
  virtual void strokePathF(const Path& path, float thickness, Color color) = 0;

  // ── 位图 ──
  //
  // 整张图画进 area（不等比；等比与居中由 Icon 算好后传一个正方形容器）。
  // 缩放交给后端：GDI+ 的高质量插值在图标这种小图上比脚本里手算像素更好。
  virtual void drawImage(const Image& image, const Rect& area) = 0;

  // ── 带角度、可选采样方式的位图 ──
  //
  // 看图类应用（用户拿着照片放大到 200% 凑近看）与图标是两个需求：
  //
  //   * **按 90° 旋转**：看图要能把照片转过来。旋转只改变绘制变换、不重采样，
  //     所以来回转几次不掉画质。
  //   * **最近邻采样**：放大到 3 倍以上还走双三次，看到的是被抹平的色块；
  //     用户想看到的是「一个源像素 = 一方块屏幕像素」。
  //
  // 两者都只在这一层有意义（后端知道 GDI+ 怎么设置插值模式），所以给
  // `Canvas` 加一个独立入口，而不是把 `drawImage` 改成带一堆默认参数。
  //
  // `quarterTurns` 是顺时针 90° 的圈数，取值 0..3。绕 `center` 旋转：
  // 图片与旋转都要对齐到同一个视口中心，绕 (0,0) 转会把图甩到屏幕外。
  virtual void drawImageRotated(const Image& image, const Rect& area,
                                int quarterTurns, bool nearest) = 0;

  // ── 看图要的那一种：任意角度 + 源子矩形 + 透明度 ──
  //
  // 上面那条只够「整张图转 90° 的整数倍」。看图控件要的是三件它表达不了的
  // 事，而三件都只能在**后端**做（都在 GDI+ 的绘制状态里）：
  //
  //   * **任意角度**：旋转动画中途角度不是 90 的倍数。若只画整档，用户看到的
  //     是「转一下就到了」，而原版是连续转过去的。坐标变换必须由后端做，
  //     在画布上自己算意味着每个像素都要重新采样。
  //   * **源子矩形**：两万像素见方的图整张画一遍是几百万像素的重采样。放大
  //     到 1000% 时屏幕只覆盖几十个源像素，把那几十个挑出来画，代价才与
  //     屏幕大小成正比而不是与图片大小成正比。同理，>2 亿像素的 dst 矩形
  //     会让 GDI+ 直接什么都不画（旋转动画时画面空白就是这么来的）。
  //   * **alpha**：平滑 → 最近邻的交叉淡化要同一张图画两遍、各带一个权重，
  //     否则跨过阈值那一帧锐度会跳一下。
  //
  // `source` 是**原图像素的整数矩形**（右下开区间），`destination` 是它该
  // 落在的视图矩形（相对当前变换原点）。`degrees` 绕 `destination` 中心
  // 顺时针。`alpha` 为 0..1。
  virtual void drawImageRegion(const Image& image, const Rect& source,
                               const Rect& destination, float degrees,
                               bool nearest, float alpha) = 0;

  // 棋盘格：半透明图片的衬底。
  //
  // 为什么是画布的一条原语而不是循环 `fillRect`：一屏 1600×1000 在 12px
  // 格子下是 11000 多次填充调用，每帧一次。后端一次 `FillRectangle` 就能
  // 铺完一条纹理（GDI+ 里是 `TextureBrush`），而这个图案没有任何控件
  // 以外的含义——它就是「这里没有像素」的通用记号。
  //
  // `phaseX` / `phaseY` 是纹理偏移：格子锚在视图坐标系（拖图时格子不动），
  // 而 `area` 只有图片占的那一块，两者对齐靠它。
  virtual void fillCheckerboard(const Rect& area, Color light, Color dark,
                                int cell, int phaseX, int phaseY) = 0;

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
  //
  // 没有字号参数：字形大小完全由 `box` 决定。后端量出这个码点的墨迹占字号
  // 多大比例，再把字号放大到「墨迹刚好填满框」。早先多一个 `pixelSize`，
  // 而实现按墨迹缩放之后它一次都没被读过——留着它只会让人以为字号可以从
  // 外面调，实际改了没有效果。
  virtual bool drawGlyph(int codepoint, const Rect& box, Color color) = 0;

  virtual void pushClip(const Rect& area) = 0;
  // 圆角裁剪。容器有 `border_radius` 时子视图必须跟着被裁成圆角，否则
  // 「头部块铺满宽度」这类写法会在四个角上露出方角，看起来像圆角坏了。
  virtual void pushClipRound(const Rect& area, int radius) = 0;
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

// ── 列表的数据源回调 ──
//
// 与 `Handler` 分开放：`Handler` 是「发生了某件事」，而这几个是「问你要一个
// 值」。返回值让它们必须另立形状——`void(const Value&)` 表达不了「第 n 条
// 是什么」。
//
// 为什么不像 AiUI 那样定义一个 `RowAdapter` 抽象类：脚本里没有可实例化的
// 类（`class X(Activity)` 是另一条展开路径），所以适配器只能由 C++ 侧实现
// 或由几个函数值拼出来。函数值是脚本里唯一存在的「可调用对象」。
using CountSource = std::function<int()>;
using ItemSource = std::function<Value(int index)>;
using RowFactory = std::function<ViewPtr(int index)>;
using RowBinder =
    std::function<void(const ViewPtr& view, int index, const Value& item)>;
using RowRecycler = std::function<void(const ViewPtr& view, int index)>;

// 拖拽起点回调：参数是被按下的行号，返回要交给系统的磁盘路径列表。
// 空列表表示这次不拖（例如选中的是加密包但用户没给密码）。
// 与 `Handler` 分开是因为它必须带返回值——`void(const Value&)` 表达不了
// 「拖出去的是什么」。
using DragPathSource = std::function<std::vector<std::string>(int row)>;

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
  Painter(Canvas& canvas, const Rect& area, int dpi)
      : canvas_(&canvas), width_(toDesign(area.width(), dpi)),
        height_(toDesign(area.height(), dpi)), dpi_(dpi) {}

  Canvas* canvas() const { return alive_ ? canvas_ : nullptr; }
  // ── 这块有多大：**设计值**，不是物理像素 ──
  //
  // 与同一个回调里写的坐标、字号是同一套单位，脚本才能直接拿它铺满自己：
  // `p.fill_rect(0, 0, p.width, p.height)`。若这里给物理像素，那行的 0/0 是
  // 设计值、w/h 是像素——150% 屏上会画到 2/3 处就停。
  int width() const { return width_; }
  int height() const { return height_; }
  // 当前缩放（96 / 120 / 144…）。
  int dpi() const { return dpi_; }
  // 设计值 → 物理像素。
  int scale(int designValue) const {
    return static_cast<int>(static_cast<long long>(designValue) * dpi_ / 96);
  }
  void retire() { alive_ = false; }

 private:
  // 物理像素 → 设计值。四舍五入而不是截断：144 DPI 下 31 像素对应 20.67
  // 设计值，截断成 20 再乘回 1.5 得 30，铺满自己时会差一像素。
  static int toDesign(int pixels, int dpi) {
    if (dpi <= 96) return pixels;
    return static_cast<int>((static_cast<long long>(pixels) * 96 + dpi / 2) / dpi);
  }

  Canvas* canvas_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  int dpi_ = 96;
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
  // 需要二维落点的控件（多行输入）覆写这一条；默认仍只按横坐标定位。
  virtual void focusAtPoint(int localX, int localY) {
    (void)localY;
    focusAt(localX);
  }

  // ── 树 ──
  virtual void add(const ViewPtr& child);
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
  // 「我需要重画」。**只重画自己这一块**，不是整窗。
  //
  // ── 为什么现在做脏区 ──
  // 见 `view.cpp` 顶部那段注释：早先刻意整窗重画，理由是脏区写错的症状
  // （某个角落停在旧画面）极难复现。那条判断在「每帧画 20ms」面前不再成立
  // ——看图滚轮每帧都要重画一次，而侧栏九个控件与动画毫无关系。
  //
  // 这条脏区是**保守**的：只标一个矩形，绘制时仍走完整棵树（每个视图自己
  // 用 `canvas.pushClip` 裁），最后只把那一块 Blit 到窗口。所以「画错了」
  // 与「贴错了」是两件事，前者不受影响；后者只影响「这块之外有没有更新」，
  // 而那块之外本来就没变。
  void requestLayout();
  void invalidate();
  // 只标某一块（视图绝对坐标）。矩形为空时退化成整窗。
  void invalidateRect(const Rect& area);

  // ── 主题 ──
  //
  // 一棵树共用一份调色板：从本视图往上找第一个设过 theme 的祖先，都没有就
  // 用 defaultTheme()（浅色）。为什么不是每个控件各存一份：换主题要一次
  // 换整棵树，而「设了但子孙没跟着变」的症状是某些控件仍是旧配色。
  void setTheme(const Theme* theme);
  const Theme* themePtr() const { return theme_; }
  // 名字版：`v.theme = "dark"`。不认识的返回 false（调用方报错）。
  bool setThemeName(const std::string& name);
  // 这一帧真正会用的调色板（往上找，兜底浅色）。
  const Theme& theme() const;
  // 从某处向上找到的第一个显式背景色，都没有时用主题 body。
  Color resolvedBackground() const;

  // ── 图标 + 文字的排版结果（只读，供断言）──
  //
  // 「图标和文字挨得太远」在脚本层看不见：`icon_gap` 读回来是对的，画出来
  // 却是「图标贴左 + 文字在剩余区居中」留下的居中余量。所以把这一帧真正
  // 要用的两个矩形暴露出来——`textBox().left - iconBox().right` 就是肉眼
  // 看到的那段空白，它必须等于 `icon_gap`（缩放后）。
  //
  // 没图标时 `iconBox()` 为空；`icon_placement = "none"` 时 `textBox()` 为空。
  // 坐标系与 `bounds` 一致（相对本视图左上角）。
  Rect iconBox() const { return iconBox_; }
  Rect textBox() const { return textBox_; }

  // ── 命中 ──
  ViewPtr hitTest(int windowX, int windowY);
  // 最深一个「声明了系统行为」的视图说了算。
  Hit resolveHit(int windowX, int windowY) const;
  // 该点是否有视图要鼠标（有点击回调、有系统按钮角色、能拿焦点）。窗口过程
  // 用它决定「交给系统拖动」还是「留给控件」——这是自绘按钮能点的前提。
  bool wantsPointer(int windowX, int windowY);

  // ── 事件（窗口坐标）──
  //
  // 三个都是 virtual：可拖动的控件（滑块、列表、下拉）要在「按住」期间接管
  // 后续的 move/up，而基类只做「记录悬停/按下 + 冒泡给脚本回调」。
  virtual bool dispatchMouseDown(int windowX, int windowY);
  virtual bool dispatchMouseUp(int windowX, int windowY);
  virtual void dispatchMouseMove(int windowX, int windowY);
  // 双击。输入框用它全选；其余控件默认不消费。单独一条而不是靠
  // `dispatchMouseDown` 数次数：双击的判据（时间 + 距离）是系统的专业，
  // 自己数会在不同 DPI 与鼠标速度下与系统不一致。
  virtual bool dispatchDoubleClick(int windowX, int windowY);
  virtual bool dispatchRightClick(int windowX, int windowY);
  // 本视图是否处于「按下、等移动过阈值才开始拖出」的状态。
  //
  // 窗口层在指针移出客户区时仍要把这次 move 送进来：用户快速一甩把文件拖出
  // 窗口时，第一次 move 很可能已经落在客户区外；不送进来阈值就永远判不到，
  // 表现就是「拖不出去」。
  virtual bool hasArmedDrag() const { return false; }
  // 整棵子树里有没有等待拖出的视图。窗口层在指针移出客户区时问它。
  bool treeHasArmedDrag() const;

  // 指针离开本视图。virtual 是给滚动容器的：滚动条要延时隐藏（见 ScrollView）。
  virtual void dispatchMouseLeave();
  // 指针离开窗口时是否要打断进行中的手势，由控件按当前场景决定：
  // 拖选文字、拖滚动条/滑块等需要跨窗口持续；按钮按下、页签按下等默认打断。
  // 返回 true 表示当前有跨窗口持续的手势，窗口层继续投递 move/up 而不取消。
  // 脚本自绘控件（如 Codev 聊天表面）可设置 `hold_gesture = true`
  // 在按下/拖拽期间声明同样的跨窗口手势。
  virtual bool continuesGestureOutsideWindow() const { return holdGesture; }
  bool treeContinuesGestureOutsideWindow() const;
  virtual void cancelGesture() {}
  virtual bool dispatchKey(const std::string& key);
  virtual bool dispatchText(const std::string& utf8);
  // 滚轮：`delta` 正向表示向上滚。默认不消费（没有可滚的内容）。
  //
  // **带窗口坐标**，与按下 / 移动同一条规矩：滚轮是「指针底下那个控件」
  // 收的事件。早先它没有坐标、基类无条件向所有子树广播，于是鼠标停在空白处
  // 也会滚到某个列表去——三个列表同时动、鼠标在哪儿都一样。
  //
  // 为什么不做成「先记下指针位置再广播」：那个位置在两帧之间会过期（窗口
  // 被拖动、别的窗口盖上来），而过期位置的症状是「滚到了旁边那个」——比
  // 「滚不动」难查得多。坐标跟着事件走，不存在「当前指针在哪」这个额外状态。
  virtual bool dispatchWheel(int windowX, int windowY, int delta);
  // 清掉整棵树的键盘焦点（窗口在别的视图上按下时调）
  //
  // virtual 是给输入框的：失焦时要取消文本选区（见 `Input::clearFocus`）。
  // 系统输入框都是这个行为——焦点走了，那段高亮就不该还亮着，否则用户会以为
  // 「选中还留着，按 Ctrl+C 能复制到」。
  virtual void clearFocus();
  // 打断整棵树里进行中的手势（见 `cancelGesture`）。
  //
  // 由窗口层在指针**离开窗口**时调。这不只是清悬停：`pressed` 与各控件自己的
  // `selecting_` / `dragging_` 都必须一起清，否则会留下一个再也收不到松开的
  // 「按住」状态。
  void cancelGestures();
  // 把整棵树的悬停态全部拨掉（窗口指针离开时用）。
  //
  // 为什么单独一条而不是靠 `dispatchMouseLeave`：那条只清「自己本来 hovered」
  // 的节点，而拖动期间指针虽然出了客户区、`hovered` 却常常还是真（拖动中
  // 系统会抑制 `WM_MOUSELEAVE`）。窗口层在 `WM_MOUSELEAVE` 与
  // `WM_CAPTURECHANGED` 上都要叫一次，语义是「指针现在不在任何控件上」。
  void clearHover();
  // 光标闪烁的一次「翻面」。默认什么都不做：只有真的画光标的控件（目前是
  // `Input`）覆写它。窗口层用一个 530ms 的重复定时器驱动它。
  virtual void toggleCaretBlink() {}
  // 把闪烁翻面下发给整棵树里需要闪的视图。窗口层每 530ms 调一次。
  void toggleCaretBlinkAll();
  // 这个视图此刻需不需要一个会闪的光标。窗口据此决定闪烁定时器开不开——
  // 没有聚焦控件时还每 530ms 重画整窗，那是纯粹的白烧。
  virtual bool blinksCaret() const { return false; }
  // 把光标重置为「可见」。打字、移动光标之后调：系统输入框在按键时都会让
  // 光标重新亮起来，否则用户可能在按了一串键之后看到一个不闪的光标（相位
  // 刚好停在隐藏那一半）。
  void resetCaretBlink();
  bool anyCaretBlink() const;
  // 光标此刻可不可见（`Input` 的绘制直接看它）。
  bool caretVisible = true;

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
  // 视图自己携带的整数标记（脚本可读写，库不解释它）。
  //
  // ── 为什么需要 ──
  // `on_click` 只给坐标、不给「点了哪个视图」，因为回调是绑在**被点中的
  // 那个视图**上的——但脚本要的是「这是列表里的第几项」。列表是脚本拼的
  // （一行一个视图），项号只有脚本知道。
  //
  // 有了它，循环里写 `card.value = i`、回调里就答得出「点的是第几项」。
  // 早先的替代方案是按 y 反算下标，而 `bounds` 是父容器局部坐标、事件是
  // 窗口坐标，两者相减永远算出第一项——症状是「点哪张都是第一张」。
  //
  // 默认 -1 表示「没有标记」：0 是合法的项号（第一项），不能当哨兵。
  //
  // 成员名带 `Tag` 而非直接叫 `value`：所有控件的 `setProperty(name, value)`
  // 第二个参数都叫 `value`，同名会让编译器在 8 个控件里各报一条 C4458。
  long long tagValue = -1;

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
  // 未指定时跟随全局界面字体；指定后按族名绘制（失败自动回退）。
  std::string fontFamily;
  // 文本水平对齐：0 左、1 中、2 右
  int textAlign = 0;
  // 省略号截断：文本比可用宽度长时画 "…" 而不是被硬裁一半。
  // 列表行、下拉框、面包屑必须开——硬裁出来的半个字比省略号难看得多。
  bool ellipsis = false;

  // ── 主题角色 ──
  //
  // `kNoColor` 的 `background` 不等于「透明」：它只是「用户没指定」，此时
  // 该颜色由角色给出的主题字段决定（输入框 inputBg、面板 pane…）。角色是
  // **成员指针**而不是枚举，因为主题字段可以随便加，而枚举要同步维护。
  //
  // 用户一显式写 `background = "#..."`，角色就清掉——显式值永远赢。
  Color Theme::*backgroundRole = nullptr;
  Color Theme::*borderRole = nullptr;
  Color Theme::*textRole = nullptr;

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
  // 脚本自绘控件声明「当前手势需要跨窗口继续」；窗口移出时不取消手势，
  // 并把窗口外坐标继续交给 on_mouse_move。
  bool holdGesture = false;
  // 命中此视图时吸收鼠标移动、右键和滚轮，不再透传给下层的兄弟视图；
  // 用于弹出卡片/菜单，避免遮挡下面的链接仍然出现悬停效果。
  bool blocksMouse = false;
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
  // 悬停时的底色（transparent = 沿用主题 / role 推导）。支持 ARGB alpha：
  // 透明标题栏上的系统按钮可用半透明色，避免在深色背景上显成纯白块。
  Color hoverBackground = kNoColor;
  // 键盘焦点（只有 takesFocus() 为真的视图会拿到）
  bool focused = false;

  // ── 系统行为 ──
  // 这块区域按标题栏处理：按住拖动窗口、双击最大化、右键系统菜单。
  // **任何 View 都能开**，不限「标题栏」这种类型。
  bool dragable = false;
  // 边缘交给系统缩放："" / "left" / "right" / "top" / "bottom" /
  // "top-left" / "top-right" / "bottom-left" / "bottom-right"
  std::string resize;
  // `resize` 的触发带宽度（设计值，0 = 整个视图都算）。
  //
  // 为什么需要它：标题栏是**同一个**容器，用户既要能拖窗口又要能抓上边缘
  // 缩放。整块都算缩放，标题栏就没得拖；整块都不算，上边缘又抓不到（用户报
  // 的正是这个）。所以把「缩放」收窄成贴着那条边的一条带，其余部分仍按
  // `dragable` / 控件本身处理。
  //
  // ── 为什么是四边各一份，不是一个数 ──
  //
  // 顶部是特殊位置：系统的缩放带在非客户区，隐藏标题栏后那一条被划进了客户
  // 区，必须自己补；而左右下三边仍由系统在非客户区提供。所以顶部需要的宽度
  // 常常与左右不同（8px vs 4px），一个数表达不了。`resize_padding` 是「四边
  // 同值」的简写，单项设置请用 `resize_padding_top` 之类。
  //
  // 8 是系统标题栏边框的宽度，也是 Windows 自己给顶部缩放带的值。
  int resizePaddingLeft = 0;
  int resizePaddingTop = 0;
  int resizePaddingRight = 0;
  int resizePaddingBottom = 0;
  // 系统按钮角色："" / "minimize" / "maximize" / "close"。
  // "maximize" 交给系统处理（悬停弹贴靠浮层）；另外两个在点击时由窗口执行。
  std::string role;
  // 指针进入这块区域时的光标形状。"" 表示「不声明」，由平台给默认箭头。
  //
  // 为什么是一个属性而不是「哪类控件给哪种光标」的硬编码表：这就是本库
  // 「行为由属性声明」的一贯做法（`dragable` / `resize` / `role` 同理）。
  // 输入框在构造里给自己填 "text"——那是它的默认外观的一部分。
  //
  // 取值："" / "text" / "hand" / "arrow"。手型用于行内按钮（尾部图标、
  // 面包屑、链接式按钮），文本用于所有可编辑或可拖选的地方。
  std::string cursor;

  // ── 回调 ──
  Handler onClick;
  Handler onMouseDown;
  Handler onMouseUp;
  Handler onMouseMove;
  Handler onMouseLeave;
  Handler onKey;
  // 滚轮：参数是 `[delta, x, y]`（正数向上滚，与 `WM_MOUSEWHEEL` 同号）。
  //
  // 为什么在 `View` 上、而不是让每个控件自己解释：滚轮的事件链已经存在
  // （命中 → 沿父链找消费者），缺的只是「脚本可以接住它」。没有这一条时，
  // 任何「滚轮改变缩放」的控件都只能写成 C++。
  //
  // **坐标是必须的**，不是顺手给的：以指针为锚点缩放要求「滚轮那一刻指针在
  // 哪个像素上」。只给 delta 时脚本只能绕视图中心缩放——用户把鼠标指向某个
  // 细节滚滚轮，那个细节会往边上跑，这正是「锚点缩放」要解决的问题。
  // 坐标与 `on_mouse_down` 同一套（窗口坐标）。
  Handler onWheel;
  // 双击：参数是 `[x, y]`，与 `on_mouse_down` 同一套坐标。
  //
  // 系统双击由窗口类在 `WM_LBUTTONDBLCLK` 里判（时间 + 距离），这里只是把它
  // 交出去。早先只有 `dispatchDoubleClick` 这个 C++ 入口、脚本层没有对应
  // 属性，于是「双击在整图与原大之间切换」只能写成 C++ 控件。
  Handler onDoubleClick;
  Handler onRightClick;
  // 自定义绘制：参数是 Painter
  Handler onPaint;

  Window* window() const { return window_; }
  bool hasWindow() const { return window_ != nullptr; }

  // 挂到窗口（由 Window 递归调用；脚本不该直接调）
  void attach(Window* window);
  void detach();

  // ── 浮层 ──
  //
  // 「画在自己范围之外、盖住别的视图」的那一部分。分成两个入口：
  //   drawOverlay          裁到自己范围里画（光标、行内指示）
  //   drawOverlayAbsolute  用**窗口坐标**画、不裁剪、由 Window 在整棵树之后调
  //
  // 后者是下拉列表唯一可行的形态：列表比控件高，裁在自己范围里就看不见；
  // 混在子树里画又会被后面的兄弟视图盖住。窗口在 draw 完根视图之后把它调
  // 一次，于是列表永远在最上层。
  //
  // public 而不是 protected：调用方是 `Window`，它不是 View 的子类。
  virtual void drawOverlayAbsolute(Canvas& canvas) { (void)canvas; }

 protected:
  // 画自己（局部坐标；底色与边框已由 draw 处理）
  virtual void drawSelf(Canvas& canvas);
  // 只重画自己这一块（绝对坐标）。子类在「变化只影响自己」时用它替代
  // `invalidate()`——看图滚轮每帧一次，整窗重画会连侧栏一起重画。
  void invalidateSelf(const Rect& margin = Rect{});
  // 画完子树之后的浮层（光标等）
  virtual void drawOverlay(Canvas& canvas);
  // 内容期望尺寸，不含 padding
  virtual Size measureSelf(const Size& available);
  // 摆放子视图；content 已去掉 padding，是局部坐标
  virtual void layoutChildren(const Rect& content);
  // 点击是否算命中本控件（按钮可在松开时确认仍在内部）
  virtual bool acceptsClick(int localX, int localY) const;
  // 「按下/松开这一下有没有可见的反馈」——决定这个视图要不要接管鼠标按下。
  //
  // 只绑定 onMouseUp 也要记住按下，才能在拖出视图后收到自己的松开事件。
  // 按钮的按下态是**外观**，不该取决于脚本有没有绑事件：
  // 没绑 `on_click` 的按钮早先连按下态都进不去，画面上完全没反应——用户报的
  // 「按钮点击没有反馈」有一部分就是这条。可压的控件覆写它返回 true。
  virtual bool takesPress() const;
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
  // 这一帧真正用来画边框的颜色。
  //
  // 抽出来与 `effectiveForeground()` 同理：输入框聚焦时边框要变强调色，而
  // 那个颜色是「状态 × 主题」算出来的，不是字段。早先写在 `Input::drawSelf`
  // 里直接改 `borderRole` / `borderColor`，副作用是绘制会修改状态——重画一次
  // 之后字段就跟用户设的值不一样了，而「设了却被改掉」是最难查的一类。
  virtual Color effectiveBorderColor() const;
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

  // 图标与文字这一帧真正落的位置。由各控件在 drawSelf 开头清、画的时候填，
  // 所以「没画」读出来就是空矩形——断言用的判据必须是「这一帧真的落在哪」，
  // 而不是「按属性算出来应该在哪」。放在 protected：填它的是子类的
  // `drawSelf`，读它的是下面那两个只读访问器。
  mutable Rect iconBox_{};
  mutable Rect textBox_{};

 private:
  ViewPtr self();
  void attachTree(Window* window);
  void detachTree();
  void drawChildren(Canvas& canvas);
  bool wantsPointerInLayer(int windowX, int windowY);

  Rect bounds_{};
  View* parent_ = nullptr;
  Window* window_ = nullptr;
  Size measured_{};
  // 显式设过的调色板；nullptr 表示「跟随祖先」。
  const Theme* theme_ = nullptr;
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
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  // 主轴方向上相邻子视图之间的间距（设计值）。
  //
  // 为什么放在 GroupView 而不是让调用方给每个子视图加 margin：间距是
  // 「这一排/这一列」的属性（一处改、整排跟着变），而 margin 是子视图自己的。
  // 让每个子视图都写一遍 margin 时，加一个控件就得记得给前一个补 margin，
  // 那正是「按钮条看起来歪了一点」的来源。
  int gap = 0;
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
  // `stroke` 为真时描边，`fill` 为真时填充；两者都为真表示先填充再用
  // 同一前景色描边，选中态能保留与未选中态相同的轮廓粗细。
  static IconPtr fromVector(std::vector<Path> paths, float gridWidth,
                            float gridHeight, bool stroke, bool fill = false,
                            std::vector<Path> fillPaths = {});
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
  // 矢量是描边还是填充。非矢量（字形/位图）恒为 `false`。
  //
  // 为什么暴露成只读属性：脚本层画不出像素，而「这个 SVG 被判成描边还是
  // 填充」只有它能断言。`fill="none"` 写在根元素上被漏掉时，画面上是一个
  // 实心黑块——文件本身完全正确，看不出是解析的问题。
  bool stroke() const { return source_ == Source::kVector && stroke_; }
  // 矢量是否填充（纯填充或填充+描边）。非矢量恒为 `false`。
  bool filled() const { return source_ == Source::kVector && fill_; }
  // 系统字形码点（非字形恒为 0）。
  //
  // 为什么暴露它：图标写对了名字、尺寸也对，码点却可能指到另一个图形上
  // ——`extract` 与 `extract-all` 就是这么错过的，两个看着都像「一个箭头
  // 指向一张纸」。而画面上只是「这个按钮的图形与原版不一样」，
  // 脚本侧没有任何东西能指出是哪一项。有了码点，判据可以对着原版的
  // `AiUI::IconId` 表逐项比对。
  int codepoint() const { return source_ == Source::kGlyph ? codepoint_ : 0; }
  // 位图里是否有透明像素（alpha < 255）。非位图恒为 `false`。
  //
  // 为什么暴露它：壳图标从 HICON 转过来时，透明区一度被写成不透光的黑，
  // 画面上是「图标贴了一张黑底」。而 `source` 仍是 `bitmap`、尺寸也对，
  // 脚本侧完全看不出区别——只有这一条能把那种退化钉住。
  bool transparent() const;
  // 允许看图控件与已解码的图片共享位图，矢量和字形没有位图。
  std::shared_ptr<Image> bitmap() const { return image_; }
  // 读一个像素的颜色（ARGB，与脚本里的颜色整数同一套编码）。
  // 非位图、越界、或平台层读不出来时返回 false，`color` 不动。
  //
  // 为什么需要它：红蓝互换那类缺陷骗得过所有状态位——`source` 是 bitmap、
  // `transparent` 为真、尺寸也对，只有颜色错。脚本没有截图能力，所以
  // 「一个指定颜色的像素读回来还是那个颜色」是唯一能钉住它的判据。
  bool pixel(int x, int y, std::uint32_t* color) const;
  // 读一块矩形里的全部像素，按行优先写进 `out`（ARGB，`width * height` 个）。
  //
  // 与 `pixel` 的分工是**代价**：单点是「问一个问题」，一块是「要一整屏」。
  // 像素网格每帧要为可见的每一格显示 RGB，逐点调用会把帧率打到个位数
  // （每次都要锁一次位图）。裁剪到图内后按实际尺寸填 `out`——调用方给的框
  // 常超出边界半格，所以宽高要以 `out->size() / 实际行数` 为准。
  bool pixels(int x, int y, int width, int height,
              std::vector<std::uint32_t>* out) const;
  // 脚本侧的来源名："glyph" / "bitmap" / "vector"。
  const char* sourceName() const;

  // ── 画 ──
  // 把图标等比缩放进 area 并居中。为什么不等比拉满：图标被拉成椭圆比留白
  // 难看得多，而留白在按钮里本来就由 padding 控制。
  void drawInto(Canvas& canvas, const Rect& area, Color tint) const;
  // 造平台图标句柄（给窗口的任务栏图标）。失败返回 nullptr。
  void* platformHandle() const;

  // 把图标按 `quarterTurns` 旋转后画进 area，`nearest` 关掉插值。
  //
  // 看图要「转 90°」与「放大后看像素格」，图标要「等比缩小」。两者都需要
  // 底层位图与采样方式，但那两件事只有绘制后端知道——于是由 `Icon` 出一
  // 份实现，自己不认识旋转与插值。
  //
  // 只有位图有意义：矢量与字形转 90° 没有价值（图标本来就是正的），最近邻
  // 也会让细线断成台阶。所以非位图时退化成普通的 `drawInto`。
  void drawRotated(Canvas& canvas, const Rect& area, int quarterTurns,
                   bool nearest) const;

 private:
  friend class Window;

  void drawVector(Canvas& canvas, const Rect& area, Color tint,
                  const std::vector<Path>& paths, bool stroke,
                  bool fill) const;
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
  // 单独填充的路径（例如描边图标里被选中的圆点），先填充再描边。
  std::vector<Path> fillPaths_;
  // kVector 的描边 / 填充开关。系统符号都是细线（描边），内置图形用填充；
  // 两者同时为真时画「填充 + 同色描边」，例如侧栏选中态图标。
  bool stroke_ = true;
  bool fill_ = false;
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

// 解码一段图片字节（PNG / JPEG / BMP / GIF / TIFF / ICO / WEBP）。
//
// 为什么是自由函数而不是 `Icon` 的成员：`Icon` 是「一个能画的东西」，而解码
// 是它**之前**的一步。放在这里只为让脚本层不必为了解一张图去 include 平台
// 头——`Image` 在 `ui.h` 里是不完整类型。
//
// 失败返回空。这条是 `ui.picture(...)` 的唯一入口。
std::shared_ptr<Image> decodeImage(const void* bytes, std::size_t size, int maxEdge = 0);

// ── 叶子控件 ──

// 纯文本。`text` 里的 "\n" 换行（每行独立测宽，取最大）。
class Label : public View {
 public:
  Label();
  const char* kind() const override { return "label"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  Value getProperty(const std::string& name) const override;
 private:
  // 这一帧真正画出去的文本（已按 `ellipsis` 截断、按 `\n` 分行）。
  //
  // 为什么需要它：`ellipsis` 读回来永远是设的那个布尔值，「截了没有」在
  // 脚本侧完全不可见；而截断退化成硬裁时画面上只是「右边少半个字」，很难
  // 注意到。暴露这一帧的结果，判据才有东西可断言。
  mutable std::string paintedText_;
};

// 勾选框 / 单选钮。`radio = true` 时画成圆环 + 实心点。
//
// ── 为什么两者是一个类 ──
//
// 差别只有「盒子是方的还是圆的」与「点已选中的要不要取消」。拆成两个类会
// 让「同一排里混着放」变成两套测量逻辑，而它们的文字基线、盒子尺寸、行高
// 必须一致——不一致的表现是同一行里的控件上下错开一像素，非常明显。
class OptionView : public View {
 public:
  OptionView();
  const char* kind() const override { return "checkbox"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  bool dispatchMouseUp(int windowX, int windowY) override;

  // 切换选中态并通知（单选钮不会取消已选中的）。鼠标与键盘共用这一条，
  // 否则两条路径各写一份「什么时候该切换」，迟早分叉。
  void toggle();

  bool checked = false;
  bool radio = false;
  // 盒子边长与文字间距（设计值）
  int boxSize = 16;
  int gap = 7;

  // 选中态变化（参数是新值）。RadioGroup 靠它同步兄弟。
  Handler onChange;
  // RadioGroup 自己的同步钩子。
  //
  // 为什么另开一个字段而不是复用 onChange：`rg.add(r); r.on_change = fn`
  // 会把组同步覆盖掉（于是两个圈可以同时亮），而反过来 `r.on_change = fn`
  // 之后再 `rg.add(r)` 会把脚本的回调覆盖掉。两件事撞在一个槽里，谁生效
  // 取决于调用顺序——那是「有时对、有时不对」的 bug。
  Handler groupSync;
  // RadioGroup 用来避免递归：`syncFrom` 里改兄弟时不该再回调。
  bool notifyOnToggle = true;

 protected:
  void drawBox(Canvas& canvas, const Rect& box) const;
};

// RadioGroup：一组里同时只有一个选中。
//
// 为什么必须是一个容器而不是「让脚本自己取消兄弟」：XML 里写十行
// `<RadioButton>` 时没有地方放那十行同步代码，而「忘了取消兄弟」的症状是
// 两个圈同时亮着——用户一眼看到，脚本作者却很难想到是时序问题。
class RadioGroup : public GroupView {
 public:
  RadioGroup();
  const char* kind() const override { return "radio_group"; }
  void add(const ViewPtr& child) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  // 当前选中项的序号（-1 = 都没选）
  int checkedIndex() const;
  void setCheckedIndex(int index);

  // 整组的「选中项变了」（参数是新下标）。
  //
  // 为什么组上还要有一个：单选项自己的 `on_change` 只在**那一项**切换时响，
  // 而脚本常常只想知道「用户最后选了哪个」。让它去给每个子项挂同一个回调
  // 也能写，但那样一改动就得记着别把新加进来的项漏掉。
  Handler onChange;

 private:
  void syncFrom(int index);
  // 全组都没选时选第一个：XML 里不必写 checked 也能得到确定状态。
  void ensureInitialChoice();
  bool syncing_ = false;
  bool initialChoiceDone_ = false;
};

// 进度条：`value` 是 0..1。`indeterminate = true` 时画一条来回跑的色带。
class ProgressBar : public View {
 public:
  ProgressBar();
  const char* kind() const override { return "progress"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  double value = 0.0;
  bool indeterminate = false;
  int trackHeight = 6;
  // 动画相位（0..1）。indeterminate 时由定时器推进，见 src 里的注释。
  double phase = 0.0;

  // ── 可覆盖的两种颜色 ──
  //
  // 默认跟着主题走（轨道 `lineSoft`、填充 `accent`）。但进度对话框是一个
  // 特例：整窗就是一条进度条，文字叠在它上面——用主题强调色时文字压在
  // 深蓝上几乎看不清，而原版用的是极浅的蓝轨道 + 稍深的蓝填充。
  // 这类「一处特例」不值得改写整个主题，所以给它两个属性。
  //
  // 0 表示「不覆盖，跟主题」。
  std::uint32_t trackColor = 0;
  std::uint32_t fillColor = 0;
};

// 滑块：`value` 是 0..1，拖动改变它。
class Slider : public View {
 public:
  Slider();
  const char* kind() const override { return "slider"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  bool dispatchKey(const std::string& key) override;
  // 指针离开窗口：结束拖动（`dragging_`），否则回到窗口后还会继续跟随。
  bool continuesGestureOutsideWindow() const override;
  void cancelGesture() override;

  double value = 0.0;
  int trackHeight = 4;
  int thumbRadius = 7;
  Handler onChange;

 private:
  void applyValue(double next, bool notify);
  int thumbCenterX() const;
  void valueFromX(int localX);
  bool dragging_ = false;
};

// 下拉框：点开在窗口浮层上画列表。
//
// ── 为什么要浮层而不是在控件内部展开 ──
//
// 控件自己的矩形装不下列表（那正是「下拉」的意义）。而列表如果只是画在
// 自己的范围之外，就会被父容器的裁剪切掉、还会被兄弟视图盖住。所以它必须
// 画在整棵树的**最后**，并且优先收鼠标——那是 `Window::overlay` 的职责。
class ComboBox : public View {
 public:
  ComboBox();
  ~ComboBox() override;
  const char* kind() const override { return "combo"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  void drawOverlayAbsolute(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  void focusAt(int localX) override;

  // 列表展开时窗口要把鼠标先交给它。命中在浮层范围内返回 true。
  bool overlayHit(int windowX, int windowY) const;
  bool overlayPress(int windowX, int windowY);
  void overlayMove(int windowX, int windowY);
  void closePopup();

  std::vector<std::string> items;
  int selected = -1;
  std::string cue;
  int popupRowHeight = 30;
  Handler onChange;

  bool popupOpen = false;

 private:
  Rect popupRect() const;
  int rowAt(int windowX, int windowY) const;
  void openPopup();
  int hotRow_ = -1;
};

// 分组框：一条圆角边框 + 压在顶边上的标题。
//
// 与普通 View 的差别是**布局内缩**：边框要占位，标题要压在中线上，所以
// 内容区的上边距比别的容器多半个标题高。那件事必须由容器自己算，
// 否则每个用它的脚本都要手写一遍 padding。
class GroupBox : public View {
 public:
  GroupBox();
  const char* kind() const override { return "groupbox"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  void layoutChildren(const Rect& content) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  std::string title;
  int titleHeight = 22;
  int inset = 12;
};

// 标签 / 胶囊：短文字 + 底色。状态栏里的「已就绪」、列表里的计数用。
class Tag : public View {
 public:
  Tag();
  const char* kind() const override { return "tag"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  int padX = 8;
  int tagHeight = 20;
};

// 分隔线：一条 1px 的线。`orientation` 决定横还是竖。
class Divider : public View {
 public:
  Divider();
  const char* kind() const override { return "divider"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
};

// 图片：把位图/矢量图标等比画进自己。
//
// `fit`："contain"（默认，整张放得下）/"cover"（铺满，超出裁掉）/
// "stretch"（不等比拉满）。三种都是真实需求：图标要 contain，封面要 cover，
// 分隔用的纹理要 stretch。
class ImageView : public View {
 public:
  ImageView();
  const char* kind() const override { return "image"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  int fit = 0;  // 0 contain、1 cover、2 stretch
  // 占位底色（图片加载失败或还没设时露出来的那一块）
  Color placeholder = kNoColor;
};

// ── PhotoView：可缩放、平移、旋转的看图控件 ──
//
// 与 `ImageView` 的分工：`ImageView` 只做「等比塞进目标矩形」的静态展示；
// 看图要能放大到像素级、拖动看局部、转个方向，那些交互都收在这里。
//
// ── 为什么它是 C++ 控件，而不是脚本里的 `on_paint` ──
//
// 这是本库「自定义绘制只有 `on_paint` 一条路」的**唯一例外**，理由是可量
// 测的：脚本版每帧要算几何、再发出成百上千次 `fill_rect` / `draw_image`，
// 每一次都是一次跨语言调用。逐像素网格那种一屏上万格的场景实测掉到个位数
// 帧率，而滚轮动画是「每 16ms 一帧」——两边一乘就是肉眼可见的卡顿。
//
// 移植过来之后，一帧的全部工作是一次 C++ 遍历：几何、裁剪、网格、浮层都
// 在同一个栈上算完。脚本只剩「接线」（把工具栏按钮接到 `zoom_by`、
// 把 `on_change` 接到状态栏）。
//
// ── 变换模型：只有一条链 ──
//
//   V = 视图中心 + pan + Rot(图像坐标 × zoom − 原图宽高/2)
//
// 旋转固定是 90° 的整数倍（`rotation`）；`displayAngle` 是动画中途的连续
// 角度，落位后钉回整倍数。图像在「旋转前」的空间里永远是原始朝向——这一条
// 决定了所有裁剪与网格都在原图坐标里算，只有最后一步才套旋转。
class PhotoView : public View {
 public:
  PhotoView();
  ~PhotoView() override;
  const char* kind() const override { return "photo"; }

  // ── 加载 ──
  // 从一段图片字节加载（`fs.open(p, "rb").read()`）。解码失败返回 false 并
  // 清空当前图。
  //
  // 为什么收 bytes 而不是路径：读文件是 `fs` 的事，`ui` 不该也认识路径——
  // 与 `ui.picture` 是同一条边界。路径版本 `open_path` 由脚本经 `fs` 读好
  // 再交进来。
  bool loadBytes(const std::string& bytes);
  bool loadBitmap(std::shared_ptr<Image> loaded);
  void clearImage();

  bool hasImage() const { return image_ != nullptr; }
  Size imageSize() const { return sourceSize_; }

  // ── 缩放（1.0 = 一个图像像素对应一个设备像素）──
  double zoom() const { return zoom_; }
  void setZoom(double zoom);
  // 最大放大倍数。上限本来写死 256，改成属性之后调用方可以收紧它——
  // 一张 200×200 的图标不需要放到 25600%，那时屏幕上一个像素被拉成 256 像素，
  // 除了看锯齿没有别的用处。默认仍是 256，即「放到最大」。
  //
  // 下限不受它影响：下限由「短边至少 30 设备像素」反推，与上限是两件事。
  void setMaxZoom(double zoom);
  double maxZoom() const { return maxZoom_; }
  // 立即落位到某个倍数，**不做动画**。自检与「恢复上次状态」用它：
  // 那条路要的是终态，中间那 180ms 的插值只会让判据读到中途值。
  void setZoomNow(double zoom);
  void setZoomAt(double zoom, int anchorX, int anchorY);
  // 在当前倍数上乘 factor，围绕锚点
  void zoomBy(double factor);
  // 适应窗口：整张图放得下；默认不放大（小图拉伸会糊）
  void zoomToFit();
  // 缩放到 100%
  void zoomToActual();
  // 是否处于「跟随窗口」：此状态下视图尺寸变化时自动重算倍数，
  // 用户一旦自己缩放就退出
  bool fitToWindow() const { return fitToWindow_; }
  void setFitAllowsUpscale(bool allowed) { fitAllowsUpscale_ = allowed; }

  // ── 旋转：每调用一次转 90°，顺时针为正 ──
  void rotate(int quarterTurns);
  int rotation() const { return rotation_; }
  double displayAngle() const { return displayAngle_; }

  // ── 平移（设备像素；0 = 图像中心对齐视图中心）──
  int panX() const;
  int panY() const;
  void setPan(int x, int y);

  // ── 动画 ──
  bool isAnimating() const { return animKind_ != AnimKind::kNone; }
  void setAnimationDuration(int ms) { animMs_ = ms; }
  int animationDuration() const { return animMs_; }

  // ── 像素读数 ──
  // 视图中心处的图像像素坐标（状态栏用）
  void centerPixel(int* x, int* y) const;
  // 光标处的图像像素坐标；光标不图上返回 false
  bool mousePixel(int* x, int* y) const;
  // 视图点底下是否有图像像素（缩放锚点只看图上的点）
  bool isOnImage(int localX, int localY) const;
  // 视图点 → 原图像素坐标（已反旋转）。点在图外返回 false。
  bool sourcePixelAt(int localX, int localY, int* px, int* py) const;
  // 图像尺寸按当前旋转后的宽高
  Size rotatedSize() const;

  // ── 像素网格 / 棋盘格 / 浮层 ──
  bool pixelGridVisible() const;
  // 网格与采样的淡入程度 0..1（跨阈值时按时间渐变）
  double pixelGridFade() const;
  void setPixelGridZoom(double zoom) { gridZoom_ = zoom; }
  double pixelGridZoom() const { return gridZoom_; }
  // 图片是否含半透明像素：为真时在图片下铺棋盘格
  bool imageHasAlpha() const { return hasAlpha_; }
  void setZoomBadgeVisible(bool visible);
  bool zoomBadgeVisible() const { return badgeVisible_; }

  // ── 交互开关 ──
  void setInteractive(bool interactive);
  bool interactive() const { return interactive_; }
  void setWheelZoomStep(double step) { wheelStep_ = step > 1.0 ? step : 1.15; }
  double wheelZoomStep() const { return wheelStep_; }

  // ── 排版 / 绘制 / 事件 ──
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  void layout(const Rect& rect) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool dispatchWheel(int windowX, int windowY, int delta) override;
  bool dispatchDoubleClick(int windowX, int windowY) override;
  void cancelGesture() override;
  bool takesPress() const override { return interactive_; }

  // 视图状态变化（缩放/平移/旋转）后通知宿主刷新状态栏。
  Handler onChange;

 private:
  // 一次只跑一种动画：缩放与旋转互斥，新动画把旧的直接落位。
  //
  // 缩放动画不插值 pan：pan 每帧从「锚点下的像素钉住」这条不变式反解，
  // 这样动画全程光标底下那个像素都不动——缩放与锚定同时成立。
  enum class AnimKind { kNone, kZoom, kRotate };

  float zoomAnchorX() const;
  float zoomAnchorY() const;
  // 「适应窗口」在当前尺寸下的倍数（不放大）
  double fitZoomFor(int rotation) const;
  // 倍数钳制：上限固定，下限由「图像短边至少 30 设备像素」决定
  double clampZoom(double zoom) const;
  double minZoom() const;
  void clampPan();
  void applyFitNow();
  void applyZoomAt(double zoom, double anchorX, double anchorY);
  void dropPixelCache();
  void notifyChanged();

  void beginZoomTo(double zoom, double anchorX, double anchorY, int durationMs,
                   bool refit, bool follow);
  void beginRotate(int turns);
  void beginAnimation(AnimKind kind, int durationMs, double fromZoom,
                      double toZoom, double fromAngle, double toAngle,
                      double fromPanX, double fromPanY, double toPanX,
                      double toPanY, bool refit, bool follow);
  void tickAnimation();
  void tickFollow();
  void finishAnimation();
  void scheduleFrame();

  // 视图矩形覆盖到的原图像素范围（放大时只画这一块）
  Rect visibleSourceRectAt(const Rect& view, double angleDeg) const;
  // 旋转后坐标 → 原图坐标 / 原图坐标 → 旋转后坐标
  int64_t nowMs() const;

  void updateGridFade();
  bool tickGridFade();
  void updateBadgeFade();
  bool tickBadgeFade();
  double gridFade() const;
  double badgeFade() const;
  bool nearest() const;

  void paintPixelGrid(Canvas& canvas, const Rect& view, double alpha);
  void paintCellValues(Canvas& canvas, const Rect& view, double alpha);
  void paintAlphaBackdrop(Canvas& canvas, const Rect& view);
  void paintZoomBadge(Canvas& canvas, const Rect& view);

  // ── 图像 ──
  std::shared_ptr<Image> image_;
  Size sourceSize_;
  bool hasAlpha_ = false;

  double zoom_ = 1.0;
  // 处于「适应窗口」：视图尺寸变化时重算 zoom_
  bool fitToWindow_ = false;
  bool fitAllowsUpscale_ = false;
  // 90° 的整数倍，0..3
  int rotation_ = 0;
  // 绘制用的连续角度（旋转动画中途不等于 rotation_*90）
  double displayAngle_ = 0.0;
  // 平移量。浮点：动画逐帧反解出来的是小数，取整会让整幅图逐帧抖 ±1 像素
  double panX_ = 0.0;
  double panY_ = 0.0;

  bool dragging_ = false;
  double dragOriginX_ = 0.0;
  double dragOriginY_ = 0.0;
  double dragStartPanX_ = 0.0;
  double dragStartPanY_ = 0.0;

  // 上一次鼠标位置（局部坐标），滚轮与工具栏缩放都以它为锚
  double lastMouseX_ = 0.0;
  double lastMouseY_ = 0.0;
  bool hasLastMouse_ = false;

  // ── 动画状态（拆成字段而不是一个结构体：脚本侧要读其中几个）──
  AnimKind animKind_ = AnimKind::kNone;
  int64_t animStartMs_ = 0;
  int animDurationMs_ = 0;
  double animFromZoom_ = 1.0;
  double animToZoom_ = 1.0;
  double animFromAngle_ = 0.0;
  double animToAngle_ = 0.0;
  double animFromPanX_ = 0.0;
  double animFromPanY_ = 0.0;
  double animToPanX_ = 0.0;
  double animToPanY_ = 0.0;
  double animAnchorX_ = 0.0;
  double animAnchorY_ = 0.0;
  double animDeltaX_ = 0.0;
  double animDeltaY_ = 0.0;
  bool animRefit_ = false;
  bool animFollow_ = false;
  int64_t animLastTickMs_ = 0;
  int animMs_ = 180;
  bool framePending_ = false;

  // ── 像素缓存：网格只取可见那一块，一帧一次锁位图 ──
  std::vector<std::uint32_t> pixelCache_;
  int pixelCacheW_ = 0;
  int pixelCacheH_ = 0;
  Rect pixelCacheRect_;

  double gridZoom_ = 10.0;
  // 最大放大倍数。默认 256 就是原版的上限（见 photoview.cpp 的 kMaxZoom），
  // 调用方可以收紧它。
  double maxZoom_ = 256.0;
  double gridAlphaFrom_ = 0.0;
  double gridAlphaTo_ = 0.0;
  int64_t gridFadeStartMs_ = 0;
  bool gridFading_ = false;

  bool badgeVisible_ = true;
  double badgeAlphaFrom_ = 0.0;
  double badgeAlphaTo_ = 0.0;
  int64_t badgeFadeStartMs_ = 0;
  bool badgeFading_ = false;

  bool interactive_ = true;
  double wheelStep_ = 1.15;
};

// ── AudioPlayer：可复用的轻量音频控件 ──
// 控件提供统一的播放/暂停/停止界面和状态属性。平台支持的格式由宿主决定，
// Windows 下 WAV 可直接播放，其他格式可由宿主监听状态后接入解码器。
class AudioPlayer : public View {
 public:
  AudioPlayer();
  ~AudioPlayer() override;
  const char* kind() const override { return "audio_player"; }
  void play();
  void pause();
  void stop();
  void playFrom(int milliseconds);
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool takesPress() const override { return true; }
  Handler onChange;

 private:
  int buttonAt(int localX, int localY) const;
  void activateAt(int action);
  void ensureOpened();
  void closeMci();
  void scheduleTick();
  void syncPosition();
  Rect waveRect() const;
  Rect panelRect() const;
  Rect normalizeRect() const;
  std::string infoLabel() const;
  int seekTargetAt(int localX) const;
  std::string source_;
  std::string title_;
  bool playing_ = false;
  int position_ = 0;
  int duration_ = 0;
  int startPosition_ = 0;
  int lastDrawnPosition_ = 0;
  int anchorPosition_ = 0;
  unsigned long long anchorTime_ = 0;
  int pollCounter_ = 0;
  int tickCounter_ = 0;
  int channels_ = 0;
  int sampleRate_ = 0;
  int pcmChannels_ = 1;
  int pcmSampleRate_ = 16000;
  bool pcmMode_ = false;
  int openMenu_ = 0;
  int hoverMenuRow_ = -1;
  std::vector<float> peaks_;
  bool normalized_ = true;
  bool waveFailed_ = false;
  bool pressed_ = false;
  int pressedAction_ = 0;
  bool hoverActive_ = false;
  int hoverX_ = 0;
  int hoverButton_ = 0;
  bool mciOpened_ = false;
  bool tickScheduled_ = false;
  int pressedTime_ = 0;
  IconPtr playIcon_;
  IconPtr pauseIcon_;
};

// 选择卡：大图标 + 标题 + 说明的整块可选项。安装器的「修复 / 卸载」那种。
class ChoiceCard : public View {
 public:
  ChoiceCard();
  const char* kind() const override { return "choice"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  std::string detail;
  bool checked = false;
  bool radio = true;
  int cardRadius = 10;
  int padX = 16;
  int padY = 14;
  int cardIconSize = 44;
  int cardIconGap = 14;
  Handler onChange;
};

// 面包屑：一串路径节点，最后一个画成高亮。
//
// 节点宽度、省略、命中区都在内部算——脚本只给 `segments`（字符串列表）与
// 一个回调，回调参数是被点的序号。
class Breadcrumb : public View {
 public:
  Breadcrumb();
  const char* kind() const override { return "breadcrumb"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool dispatchText(const std::string& utf8) override;
  bool dispatchKey(const std::string& key) override;
  void clearFocus() override;

  std::vector<std::string> segments;
  int nodePadX = 7;
  int nodePadY = 4;
  int nodeGap = 8;
  // 首段左侧的图标（通常是应用图标）。空表示不画。
  //
  // ── 为什么挂在面包屑上而不是「首段文字加个 emoji」 ──
  // 文字里塞图标只能靠特殊字符，字体会替它挑颜色与大小；而离屏绘制里
  // 图标是位图、要按 DPI 取合适档位。两者是两种东西，必须分开。
  IconPtr leadIcon;
  Handler onSelect;

  // 造 `leadIcon` 时用的名字。只读暴露给脚本，用来断言「图标真的设上了」。
  //
  // ── 为什么不直接暴露 Icon 对象 ──
  // `lead_icon` 收的是字符串（XML 与脚本都写名字），而 `Icon` 是脚本层的
  // 对象类型、由 `kIconTable` 管。在这一层返回 Value 需要那套表，那是脚本
  // 层的私有物。存一个名字既够断言，又不把两层搅在一起。
  std::string leadIconName;

  // ── 返回按钮（最左）──
  //
  // 原版 `BreadcrumbBar` 把它和路径、搜索框画在同一条里：返回是导航动作，
  // 与「当前在哪」是同一件事的两面，放在一起用户一眼看到「能退、现在在哪」。
  // AiZip 原先把它塞进工具栏，于是它混在「对包做操作」那组按钮里。
  //
  // `backText` 为空表示不画这个按钮（某些界面不需要返回）。
  std::string backIcon = "arrow-back";
  bool showBack = false;
  bool backEnabled = false;
  Handler onBack;
  int backWidth = 30;
  int backHeight = 30;
  // 返回按钮与首段之间的间距。原版 `kBackGap = 6`。
  //
  // 为什么不能更小：返回图标有自己的墨迹留白，首段的胶囊也有 `nodePadX`，
  // 两者叠起来本来就是一段空白。再加一个 gap 才不会挤在一起——截图里
  // 箭头压到包名图标上，正是这一段只有 0 的时候。
  int backGap = 8;

  // ── 右侧搜索框 ──
  //
  // 原版把搜索框画在这条里而不是工具栏：它筛的是「当前这一层」，与工具栏
  // 那群「对整包操作」的动作不是一类。宽度 270（原版 `searchWidth`）。
  bool showSearch = false;
  int searchWidth = 270;
  int searchHeight = 34;
  // 搜索框里的提示语（与占位文字同一句：包里 / 包外不同）。
  std::string searchCue = "搜索文件或文件夹";
  // 搜索内容变化时回调（空串表示清空）。
  Handler onSearch;
  // 搜索框当前内容。脚本读它就可以自己过滤（与 `Input` 的 `text` 同义）。
  std::string searchText;
  // 搜索框左边图标与尾随图标（放大镜常驻右侧还是左侧由这个决定）。
  std::string searchLeadIcon = "search";

 private:
  struct Node {
    std::string text;
    Rect box;
  };
  // 算出每一段的矩形。**绘制与命中共用这一条**。
  //
  // 早先只在 drawSelf 里填一份成员缓存，于是没绘制过就点不中：窗口刚出现
  // 的那一瞬、以及自动化里完全不绘制的场景，「点面包屑没反应」。命中位置
  // 不该依赖「这一帧画过没有」——那是绘制副作用，不是布局。缓存也一起去掉
  // 了：一个「上一帧的矩形」在当前尺寸下必然是错的。
  std::vector<Node> buildNodes(int available) const;
  // 首段图标画多大（设计值）。与字号协调：不盖过文字，也不小到看不清。
  int leadIconSize() const { return fontSize + 2; }
  // 图标与首段之间的间隙。
  //
  // ── 为什么不复用 `nodeGap` ──
  // `nodeGap` 是**两个胶囊之间**的间距，胶囊自己还有 `nodePadX` 的内边距。
  // 图标不是胶囊，它紧贴着首段的胶囊边缘；用 nodeGap 会得到「图标 + 8 +
  // 7(胶囊内边距)」= 15，看起来图标孤零零漂在左边。
  //
  // 取 0：胶囊自己那 7px 内边距已经提供了视觉间距，再加一份就是双倍。
  int leadIconGap() const { return 0; }

  // 返回按钮的矩形（相对内容区）。`showBack == false` 时是空矩形。
  Rect backRect() const;
  // 搜索框的矩形（相对内容区）。`showSearch == false` 时是空矩形。
  Rect searchRect() const;
  // 路径区可以用的最大宽度：有搜索框时停在它左边，否则铺满。
  int pathLimit() const;
  bool backHot_ = false;
  bool searchHot_ = false;
  int pressedIndex_ = -1;
};

// ── ScrollView：一切可滚动视图的基类，滚动条自绘 ──
//
// ── 为什么滚动条要自己画 ──
//
// 整棵树共用一个原生窗口（`Window` 只有一个 HWND），所以没有 `WS_VSCROLL`
// 可言——加上去的是「那个窗口」的滚动条，它会横在整窗右边，与「这个列表
// 滚自己的行」完全不是一件事。
//
// ── 滚动条是浮层 ──
//
// 指针进入或内容正在滚动时显示。滑块仅在鼠标停在它上面时加粗。
//
// ── 子类只回答两个数 ──
//
// `contentHeight()` / `contentWidth()` 说「内容有多大」，滚动位置由基类管。
// 内容不溢出某个方向时，那个方向既不滚动也不画条。
struct ScrollBarStyle {
  // 轨道厚度；0 表示不画轨道
  int width = 8;
  // 滑块平时的厚度
  int thumbWidth = 6;
  // 鼠标停在滑块上时的厚度；只比平时略粗，太粗会盖住内容
  int hotThumbWidth = 8;
  // 滑块长度下限，太短的滑块不好拖
  int minThumbLength = 28;
  // 默认贴边，悬停时滑块向视图内部加粗。
  int margin = 0;
  // 两端是圆的，半径取厚度的一半；留开关便于将来改成直角
  bool rounded = true;
  Color track = kNoColor;  // kNoColor 表示不画轨道
  // `kNoColor` = 用主题里的那一对（`theme().scrollThumb` /
  // `scrollThumbHover`）。为什么不在这里写死 AiUI 的那两个中性灰：深色主题下
  // #C4C8D0 压在 #252526 上会亮得像一条白杠，而本库每个控件的样子都由主题
  // 决定（`background != kNoColor ? … : theme().*`）。要固定颜色就显式给。
  Color thumb = kNoColor;
  Color thumbHover = kNoColor;
  // 静止时，指针移出视图后额外保留的时间。默认立即隐藏。
  int hideDelayMs = 0;
};

// 每个可滚动视图独立计时，滚动不会修改悬停状态。
class ScrollBarVisibility {
 public:
  bool shown(const View& view) const;
  void showFor(View& view, int milliseconds = 200);

 private:
  std::weak_ptr<int64_t> deadline_;
};

class ScrollView : public View {
 public:
  ScrollView();
  const char* kind() const override { return "scroll"; }

  // ── 内容尺寸（物理像素）──
  //
  // 子类按行数 × 行高、最长文本等回答。默认按子视图排出来的外接矩形算，
  // 于是「往 ScrollView 里塞一棵比视口高的子树」不需要写任何 C++。
  virtual int contentHeight() const;
  virtual int contentWidth() const;

  // ── 视口 ──
  //
  // 「内容真正露出来的那一块」。默认是扣掉 padding 后的自身；有固定表头的
  // 子类把 `viewportTop()` 报成表头高度，滚动条就会从表头下沿开始。
  virtual int viewportTop() const;
  virtual int viewportLeft() const;
  virtual int viewportHeight() const;
  virtual int viewportWidth() const;

  int maxScroll() const;
  int maxScrollX() const;
  bool isScrollable() const;
  bool isScrollableX() const;

  // ── 方向开关：默认两个方向都开启 ──
  void setVerticalScrollEnabled(bool enabled);
  void setHorizontalScrollEnabled(bool enabled);
  bool isVerticalScrollEnabled() const { return verticalScroll_; }
  bool isHorizontalScrollEnabled() const { return horizontalScroll_; }

  // ── 滚动状态 ──
  int scrollOffset() const { return scroll_; }
  int scrollOffsetX() const { return scrollX_; }
  void setScrollOffset(int offset);
  void scrollBy(int delta);
  void setScrollOffsetX(int offset);
  void scrollByX(int delta);
  void scrollToTop() { setScrollOffset(0); }
  void scrollToBottom() { setScrollOffset(maxScroll()); }
  void scrollToLeft() { setScrollOffsetX(0); }
  void scrollToRight() { setScrollOffsetX(maxScrollX()); }

  // ── 滚动条 ──
  void setScrollBarStyle(const ScrollBarStyle& style);
  const ScrollBarStyle& scrollBarStyle() const { return scrollStyle_; }
  // 内容要避让的右边距。恒为 0：滚动条是浮层，叠在内容上而不占布局宽度
  // ——占位会让屏幕上多出一条永远空着的缝，而且「内容刚好溢出」时会跳一格。
  int scrollBarReserve() const;
  bool scrollBarVisible() const;
  bool hScrollBarVisible() const;
  Rect vTrackRect() const;
  Rect hTrackRect() const;
  Rect vThumbRect() const;
  Rect hThumbRect() const;
  // 短暂显示滚动条，连续调用延长显示时间。
  void revealScrollBar();

  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  void layoutChildren(const Rect& content) override;
  void drawOverlay(Canvas& canvas) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool dispatchWheel(int windowX, int windowY, int delta) override;
  bool continuesGestureOutsideWindow() const override;
  void cancelGesture() override;
  Size measureSelf(const Size& available) override;

 protected:
  // ── 滚动条交互的三个入口 ──
  //
  // 子类（列表 / 树）自己要处理「点在某一行上」，所以那些按下/移动/松开
  // 必须能先问一句「这一下是不是滚在滚动条上」。返回值只代表滚动条，不含
  // 基类的通用按下逻辑——否则子类分不清「滚了」与「按下了一个按钮」。
  bool scrollBarMouseDown(int windowX, int windowY);
  void scrollBarMouseMove(int windowX, int windowY);
  // 返回 true 表示这次松开是在结束一次滚动条拖动。
  bool scrollBarMouseUp();

  Rect viewportRect() const;
  // 滚轮一格对应的像素数（96 DPI 设计值）
  virtual int wheelStep() const { return 60; }
  // 滚动位置变了。默认要**重排**：子视图的位置含滚动量，光重画不会移动。
  // 自己画内容的子类（列表 / 树）覆写成只 `invalidate()`——它们没有子视图，
  // 每滚一格重排整棵树是白做。
  virtual void onScrollChanged();

  ScrollBarStyle scrollStyle_{};
  int scroll_ = 0;
  int scrollX_ = 0;
  // 两个方向默认都开启
  bool verticalScroll_ = true;
  bool horizontalScroll_ = true;
  // 内容总尺寸。`layoutChildren` 里量一次，绘制与命中共用。
  int contentHeight_ = 0;
  int contentWidth_ = 0;

 private:
  enum class Bar { kNone, kVertical, kHorizontal };

  Rect scrollBarArea() const;
  bool hitVThumb(Point local) const;
  bool hitHThumb(Point local) const;
  bool hitVTrack(Point local) const;
  bool hitHTrack(Point local) const;
  int scrollForVThumb(int thumbTop) const;
  int scrollForHThumb(int thumbLeft) const;
  int clampScroll(int offset) const;
  int clampScrollX(int offset) const;
  Bar dragging_ = Bar::kNone;
  bool vThumbHot_ = false;
  bool hThumbHot_ = false;
  ScrollBarVisibility scrollBarVisibility_;
  // 按下点到滑块起始边的距离，拖动时保持不变
  int dragGrab_ = 0;
};

// 列表：一列「由使用者定义的行」，可选中、可滚动，行视图循环复用。
//
// ── 为什么改成适配器 + 回收池（照 Android RecyclerView）──
//
// 早先这里收一个字符串数组，每行由 `drawSelf` 画一行文本。两种需求它都
// 满足不了：
//
//   * 「每行长得不一样」——头像 + 两行文字 + 右侧徽标，`items` 装不下；
//   * 「几万行」——字符串数组要整份持在内存里，而且每次都逐行量文本。
//
// RecyclerView 的答案是把「数据」与「行视图」分开：
//
//   * `countSource` / `itemSource` 回答「多少条」「第 n 条是什么」（只给数据，
//     不给视图）；
//   * `rowFactory` 造行视图（可以是 XML 建出来的一棵子树）；
//   * 列表只持有一屏能看见的那几个行视图，滚出视口就**回收换绑**下一条。
//
// 于是无论多少行，页面上同时存在的行视图都只有「视口高 / 行高 + 2」个。
//
// ── 行视图怎么被填数据 ──
//
// 工厂造出来的行视图只是一个空壳（比如 `<LinearLayout>` 里放了标签和图片）。
// 列表在绑定的时候调 `rowBinder`（脚本侧是 `on_bind(view, index, item)`），
// 由使用者自己把数据摊进去。**为什么不像 RecyclerView 那样约定 ViewHolder 类**：
// 脚本里没有可实例化的类，也没有函数值以外的泛型；给一个「绑定回调」是最小
// 且够用的形态，而它恰好也对齐 Android 的 `onBindViewHolder(holder, pos)`。
//
// ── 兼容「只有文字」的旧写法 ──
//
// 没有工厂时列表造一个 `Label` 当行视图，由基类负责绘制——而不是在
// `drawSelf` 里自己画文字。这条路径不是遗留包袱，它是「最简列表」的正当
// 形态：一行文字不该逼使用者写一个工厂加一个绑定。为什么统一成「每行总是
// 一个 View」：两套绘制路径最终一定会在某个细节上分叉（行内边距、省略号、
// 悬停底色），而分叉的症状是「有工厂的列表与没工厂的列表行高不一样」。
//
// ── RecyclerView：按可见窗口回收复用的项视图 ──
//
// 照 Android 的 `RecyclerView`，但**没有 LayoutManager 那一层**：轴向就是
// `orientation`，横向与纵向走同一份代码。
//
// 早先回收池长在 `ListView` 里，于是「横向列表」只能靠 `ScrollView` 拼一个
// 横排容器——内容一多就得整排都建出来，回收那套完全用不上。而回收与轴向
// 其实没有关系：一屏能看见几个，就只需要几个。所以池子上移到这一层，
// 轴向只影响三处几何（见 `itemExtent` / `windowStart` / `crossExtent`）。
//
// ── 与 Android 的对应 ──
//
//   countSource  → getItemCount()
//   itemSource   → getItem(position)
//   rowFactory   → onCreateViewHolder(parent, viewType)
//   rowBinder    → onBindViewHolder(holder, position)
//   rowRecycler  → onViewRecycled(holder)
//   notifyDataSetChanged() → notifyDataSetChanged()
//   orientation  → LinearLayoutManager 的朝向
//
// 差别只有一处：Android 的 ViewHolder 包着项视图，这里项视图本身就是那个
// holder——它已经带齐「一个 View 的全部能力」，再包一层只是多一层间接。
//
// ── 基类 `ui.adapter()` 是「一个类」，不是五个回调 ──
//
// 五个字段都留着（它们是底层，XML 与简单脚本直接用），但把它们收进一个
// 可继承的类值：`ui.adapter()` 返回 `ui.Adapter`，脚本写
//
//     class Mine(ui.Adapter):
//         def get_count(self): return len(self.rows)
//         def get_item(self, i): return self.rows[i]
//
//     lst.adapter = Mine()
//
// 就把五根线收成了一条。少写一个方法是**编译期看不到、运行期有默认值**的
// 情形，所以默认实现都必须是「无害」的：零条数据、绑定时写文本、回收时
// 什么也不做。见 `src/libs/ui/src/script/fn/fn_adapter.cpp`。
//
// 为什么这个类由 C++ 定义：它属于库，而脚本定义的基类只存在于写了它的
// 那份脚本里。为此语言层补了原生函数值——C++ 的一段代码也能当类成员表里的
// 方法，继承与绑定因此走脚本方法那条现成的路。
//
// ── 名字为什么还带 row ──
//
// `rowCount` / `rowRect` / `live_rows` 这些名字在 `ListView` 上已经是公开
// 约定（示例、测试、文档都在用）。横向时「一行」读起来别扭一点，但换一套
// 名字意味着同一件事有两个叫法，而使用者要在「列表的行」与「列表的项」之间
// 来回翻译。轴向是属性，词表不跟着变。
//
// ── 滚动交给 ScrollView ──
//
// 滚动量、滚动条、滚轮、悬停显隐全是 `ScrollView` 的；这里只剩「哪几项该在
// 池子里」与「点到第几项」。
class RecyclerView : public ScrollView {
 public:
  RecyclerView();
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  int contentHeight() const override;
  int contentWidth() const override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  // 双击 = 「再点一次同一项」。必须覆写：窗口类带 `CS_DBLCLKS`，系统会把
  // 第二次点击改判成 DBLCLK 并**吞掉 DOWN**，不覆写的话那一次点击完全丢失。
  bool dispatchDoubleClick(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  // 指针离开窗口/被抢走捕获时清掉「按下等拖出」的待命状态，否则下一次
  // 移动会莫名其妙开始拖出上一次按下的那一行。
  void cancelGesture() override;
  bool hasArmedDrag() const override { return dragArmed_; }
  bool dispatchKey(const std::string& key) override;
  // 子视图（项视图）的位置含滚动量，所以滚动时必须重排，不能只重画。
  void onScrollChanged() override;
  int wheelStep() const override;
  void layoutChildren(const Rect& content) override;

  // ── 数据源（适配器）──
  //
  // 两者都给时适配器赢。`items` 是「只有文字」的简写形态：设了它就等价于
  // 一个只回答条数的适配器。
  //
  // 为什么回调是这套类型而不是 `Handler`：`Handler` 是**事件**（`void(const
  // Value&)`），没有返回值。数据源必须回答「第 n 条是什么」，所以形状不同。
  std::vector<std::string> items;
  CountSource countSource;
  ItemSource itemSource;

  // 项视图工厂：`(index) → View`。为空时由子类造默认视图（`ListView` 造
  // 一个 Label、`TreeView` 造它自己的行）。
  //
  // 参数带 index 是刻意的：只造一次「模板」再复制能省一点，但脚本侧没有
  // clone，而「按 index 造」让「奇偶行底色不同」这类需求不必额外绕路。
  RowFactory rowFactory;
  // 绑定：`(view, index, item)`。每条数据被绑到某个项视图上时调一次。
  RowBinder rowBinder;
  // 项被回收（滚出视口）时的通知：`(view, index)`。清理「这条曾经显示过
  // 什么」用（比如取消一个还没回来的异步图标）。
  RowRecycler rowRecycler;

  // 主轴方向用基类的 `orientation`，**不要**在这里再声明一个同名成员：
  // 两个字段时脚本写 `orientation = "horizontal"` 设的是子类那份，而
  // `View::getProperty` 读的是基类那份——症状是「设了横向、读回来是纵向，
  // 但画面确实是横向的」。
  //
  // 横向时 `rowHeight` 是每项的**宽度**、`rowGap` 是项之间的间距——同一个
  // 属性名在两轴上是同一件事（沿主轴的项长），不必两套名字。
  int selected = -1;
  int rowHeight = 30;
  // 交叉轴上每项的留白（纵向列表里是左右内缩，横向列表里是上下内留）。
  int listPadX = 12;
  // 主轴方向项与项之间的间距。
  int rowGap = 0;
  Handler onSelect;
  Handler onActivate;
  // 指针进入 / 离开某一项时通知脚本：参数是可见行号，-1 表示不在任何项上。
  // 行内的悬停操作按钮（如 Git 面板的暂存 / 取消暂存）需要它。
  Handler onHover;
  // 按住某一行并拖出控件：参数是被按下的行号（与 `onRowPressed` 同一套
  // 下标）。回调返回磁盘路径列表；库随后交给系统 OLE 拖拽。
  //
  // 只在确实移动超过阈值后才触发，点一下不会误拖。
  DragPathSource onDragStart;
  // 一行**第一次**被展开时调一次：`(items 下标)`。
  //
  // 为什么需要它：树的 `items` 只是「缩进 + 名字」，库不知道 `C:\Users\me`
  // 下面有什么。要支持「点开目录才读盘」，展开那一刻必须有机会把子项插进
  // 数据——否则一个真实文件树只能启动时整棵扫完。
  Handler onExpand;

  // ── 回收池（照 RecyclerView 的「可见窗口」）──
  //
  // `rowCount()` 条数据，页面里只存在 `holders_` 里这几个项视图。滚动时
  // 视口外的池子成员换绑成新行号——对象的子视图与状态被复用，不再反复建树。
  int rowCount() const;
  // 某一项的数据（没有适配器时是 `items` 里那句文本）。
  Value itemAt(int index) const;
  // 此刻真正存在的项视图数（= 视口内可见项 + 两端各一个缓冲）。
  int liveRowViews() const { return static_cast<int>(holders_.size()); }
  // 这一帧真正铺了选中色的**可见行号**；没有选中项时为 -1。
  //
  // 为什么需要它：`selected` 是对的、但底色画在别的行上，这种缺陷在状态里
  // 完全看不出来（`selected` 读回来一直正确），只有「这一帧落在哪」能断言。
  // 与 `icon_box` / `text_box` 同一条思路。
  int selectedRowPainted() const { return selectedRowPainted_; }
  // 指针此刻落在第几项（可见行号）；-1 = 不在任何项上。
  int hoveredRow() const { return hoverRow_; }
  // 第 index 条数据此刻绑在哪个项视图上；没绑返回空。
  ViewPtr rowViewAt(int index) const;
  // 数据变了：条数可能变、内容可能需要重绑。
  void notifyDataSetChanged();
 protected:
  // ── 轴向几何 ──
  //
  // 三个函数把「纵向 / 横向」的差别收在一处，其余代码对轴向无感。一个
  // `if (horizontal)` 散落在十几处的话，加第三种轴向（网格）时每一处都要
  // 重新看一遍。
  bool horizontal() const { return orientation == Orientation::kHorizontal; }
  // 交叉轴上一条（排）里装几项。列表恒为 1；`GridView` 覆写成它的 `columns`。
  //
  // 网格没有第二套池子、也没有第二套轴向代码：所有几何都乘/除这一个数，
  // 它为 1 时与加网格之前逐字节相同。这就是「网格是列表的一个参数」而不是
  // 「另一个控件」的全部含义。
  virtual int columns() const { return 1; }
  // 交叉轴上每项占多长（列表是整条、网格是 `crossExtent / columns`）。
  int cellExtent() const;
  // 主轴方向有几排（列表 = 条数、网格 = ceil(条数 / columns)）。
  int rowsCount() const;
  // 视口在主轴上有多长（纵向是高度、横向是宽度）。
  int mainViewport() const;
  // 项在主轴上的长度（含 `rowGap`）。
  int itemPitch() const;
  // 项在交叉轴上的长度：纵向是行高、横向是视口宽度。
  int crossExtent() const;
  // 主轴坐标（不含视口起点）：项 i 的起点。
  int itemMainPos(int index) const;
  // 主轴方向的滚动量：纵向是 `scrollOffset()`、横向是 `scrollOffsetX()`。
  // 所有几何与窗口计算都必须走它，否则横向列表会拿纵向偏移去摆项（症状：
  // 横着拖不动，而 `scroll_x` 读回来明明在变）。
  int mainOffset() const { return horizontal() ? scrollOffsetX() : scrollOffset(); }
  void setMainOffset(int offset) {
    if (horizontal()) {
      setScrollOffsetX(offset);
    } else {
      setScrollOffset(offset);
    }
  }
  // 主轴方向可滚动的最大值（纵向 `maxScroll()`、横向 `maxScrollX()`）。
  int maxMainScroll() const { return horizontal() ? maxScrollX() : maxScroll(); }
  // 窗口坐标 → 主轴坐标（相对视口起点，含滚动量）。
  int mainCoordOf(int windowX, int windowY) const;
  // 交叉轴坐标（相对视口起点）。
  int crossCoordOf(int windowX, int windowY) const;

  // ── 项数据（给子类复用）──
  //
  // 树把「缩进字符串 → 可见行」摊平之后，用这同一套池子：它只覆写
  // `rowCountImpl` / `itemImpl` / 项视图的造法与绑定。
  virtual int rowCountImpl() const;
  virtual Value itemImpl(int index) const;
  // 项视图怎么造、怎么绑、回收时怎么清。基类不造——由子类决定默认形状。
  virtual ViewPtr createRowView(int index) = 0;
  virtual void bindRowView(const ViewPtr& view, int index, const Value& item);
  virtual void recycleRowView(const ViewPtr& view, int index);
  // 造出来的项视图在主轴上的长度（设计值）。默认给 `rowHeight`；子类要
  // 「一项更高」时覆写它，池子与内容长度都跟着走。
  virtual int itemExtentHint(int index) const;
  // 调 `on_bind` / `on_recycle` 时给脚本的那个下标，**也是「这一行代表
  // 哪一条数据」的唯一答案**。
  //
  // 默认就是可见行号（列表的行号与数据下标本来就是同一个）。树必须覆写成
  // items 下标，因为它有两套下标系统：`selected` / `items` / `text` 用
  // items 下标，`row_view` / `row_bound` 用可见行号。
  //
  // 三处必须一致地用它，否则症状各不相同但根因相同（两套下标串了）：
  //   * 绑定回调拿到可见行号 → 折叠后脚本查到别人的数据；
  //   * 选中底色比较可见行号 → 选中对、高亮错行；
  //   * 回收回调拿到可见行号 → 清到的不是那一行的状态。
  virtual int binderIndex(int row) const { return row; }
  // `selected` 此刻还指向一条真实数据吗。
  //
  // 默认判据是「数据下标在条数范围内」——列表里就是这个意思。树必须覆写成
  // 「它在 items 里就够了，不必可见」：树的 `selected` 是 items 下标，而
  // `rowCountImpl()` 是可见行数，折叠会让后者变小。用可见行数去夹它，折起
  // 一支子树就会把选中清掉，症状是「收起目录时选中莫名消失」。
  virtual bool selectionStillValid() const {
    return selected < rowCountImpl();
  }
  // 点在某项上返回下标（窗口坐标）；-1 = 不在任何项上。
  int rowAt(int windowX, int windowY) const;
  // 「第 index 项在内容坐标系里的矩形」。
  Rect rowRect(int index) const;

  // ── 点击的两半 ──
  //
  // 列表的语义是「按下记下这一项，松开时若还在同一项就选中」。树的语义不同
  // （点箭头折叠、点已展开的节点折叠），所以拆成两个可以覆写的钩子，而不是
  // 让子类再写一遍 `dispatchMouseDown`——那会重复焦点、滚动条、按下态的
  // 一堆细节，而漏掉其中一条的症状是「树点得动但滚动条不再出现」。
  //
  // 带窗口坐标：树的箭头判定要横坐标，而下标只说明「哪一项」。
  virtual void onRowPressed(int row, int windowX, int windowY);
  virtual void onRowReleased(int row, int windowX, int windowY);
  // 按下时的下标；-1 表示按在空白处。
  int pressedRow() const { return pressedRow_; }
  // 子类（树）在按下时自行决定「这一下要不要改选中」。
  void setPressedRow(int row) { pressedRow_ = row; }

  // 池子里的项视图（绘制顺序）。
  const std::vector<ViewPtr>& holders() const { return holders_; }
  // 让选中项滚进视口。子类（树）在折叠 / 键盘移动之后也要用它。
  //
  // virtual：树的 `selected` 是 items 下标，不是可见下标，算滚动位置要用
  // `visible_` 反查。
  virtual void ensureSelectedVisible();

  // 指针此刻落在第几项；-1 = 不在任何项上。
  int hoverRow() const { return hoverRow_; }

  // 项数据变了之后的重排入口（见 `onScrollChanged` 的注释）。
  void requestLayoutInternal();

 private:
  // 把项视图对齐到当前数据与滚动位置：不够就造、多了就回收。
  void syncRows();
  // 造一个项视图并套上列表给的尺寸约束。
  ViewPtr buildRow(int index);
  // 把项视图绑到第 index 条数据。
  void bindRow(const ViewPtr& view, int index);
  // 回收一个项视图（摘掉子树、放回空闲池）。
  void releaseRow(const ViewPtr& view);
  // 选中项移动一格（键盘用）。
  void moveSelection(int next);
  void updateHoverRow(int row);
  int pressedRow_ = -1;
  // 按下某行后记下起点，移动超过阈值才转成往外拖。
  bool dragArmed_ = false;
  int dragRow_ = -1;
  int dragStartX_ = 0;
  int dragStartY_ = 0;
  // 指针所在项（悬停药丸用）。空池子里没有意义，所以只在有项时更新。
  int hoverRow_ = -1;
  // 这一帧真正铺了选中色的可见行号（-1 = 没有）。见 `selectedRowPainted()`。
  int selectedRowPainted_ = -1;
  // 项视图 → 它现在绑的是第几条数据。
  std::unordered_map<const View*, int> boundRows_;
  // 已经建出来、正在使用的项视图（同时也是 children_）。
  std::vector<ViewPtr> holders_;
  // 回收下来暂时没用的空视图。换绑时优先从这里取，避免反复建树。
  std::vector<ViewPtr> spare_;
};

// ── 网格：同一个回收池，一排装几项而已 ──
//
// `GridView` 的全部内容是「覆写 `columns()`」。池子、轴向、选中、滚动、适配器
// 都是 `RecyclerView` 那一层的——加网格没有新增一份回收逻辑，因为网格与列表
// 的差别只有「交叉轴上一排装得下几项」。
//
// 为什么不做成 `ui.list(columns=3)` 那样的一个参数：`kind()` 是脚本与 XML
// 认的形态名。合成一个 kind 之后「这是网格」只能靠一个属性读回来，而 XML
// 的标签本来就是形态——`<GridView>` 应当落到一个能回答 `kind() == "grid"`
// 的类型上。
class GridView : public RecyclerView {
 public:
  GridView();
  const char* kind() const override { return "grid"; }
  Size measureSelf(const Size& available) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  // 交叉轴上一排放几项。<= 0 会被夹成 1，而不是「按宽度自动算」：自动列数
  // 要先知道「一项多宽」，而本库里项宽由列表给（`row_height`）——自动算会把
  // 两个本该独立的属性绑在一起，改行高就换列数。
  int columnCount = 3;

 protected:
  int columns() const override { return columnCount > 0 ? columnCount : 1; }
  // 没有工厂时的默认项视图：一个居中的 `Label`。居中是确定的——网格的格
  // 是方的，文字靠左会在每个格里堆出一条参差的左边。
  ViewPtr createRowView(int index) override;
  void bindRowView(const ViewPtr& view, int index, const Value& item) override;
};

// 列表：一列「由使用者定义的行」，可选中、可滚动，行视图循环复用。
//
// 这一层只决定「一行长什么样」：没有工厂时造一个 `Label`，绑定就是把文本
// 写进去。回收池、轴向、选中、滚动全在 `RecyclerView` 里——所以
// `orientation = "horizontal"` 时它就是一个横向列表，行为与纵向逐条相同。
class ListView : public RecyclerView {
 public:
  ListView();
  const char* kind() const override { return "list"; }

 protected:
  // 没有工厂时的默认项视图：一个自动省略的 `Label`。
  ViewPtr createRowView(int index) override;
  void bindRowView(const ViewPtr& view, int index, const Value& item) override;
};

// 树：一行一个节点，缩进表示层级，可展开 / 折叠。
//
// ── 数据为什么是一串带缩进的字符串 ──
//
// `Value` 里没有结构体也没有函数值，所以「节点对象 + 懒加载回调」那条路在
// 脚本层写不出来（AiUI 的 `TreeNode` 是 C++ 的）。缩进字符串是能同时满足
// 三件事的最小形态：
//
//   * XML 里写得下（`items="根,  项目,    文件"`）
//   * 一眼看得出层级，不需要另一张 depth 表
//   * 折叠只改「哪几行可见」，不要求脚本重新造树
//
// 每 **两个空格** 一级（一个制表符也算一级）。多行文本不做（树的标签本来就是
// 一行）。
//
// ── 树就是「行数会变的列表」──
//
// 树本来就该是一个自定义的列表。所以 `TreeView` 继承 `RecyclerView`，复用
// 它的项视图回收池、选中、点击、滚动——只覆写三件事：
//
//   * 行数从 `visible_` 来（折叠会改变它），不是适配器条数；
//   * 一行里除了文字还要画缩进与折叠箭头；
//   * 点箭头 / 点已展开的行要折叠，而且没有自定义工厂时也不该只画文本。
//
// 为什么直接继承 `RecyclerView` 而不是 `ListView`：`ListView` 那一层的
// 全部内容是「没有工厂时造一个 Label，绑定就写文本」——树两样都要自己的
// 版本，继承它等于把每个覆写点都覆盖掉，只剩一层空壳。共用的是回收池与
// 轴向，而那两样在 `RecyclerView` 里。
//
// 这样「树的项视图」也能是使用者自定义的子树（给它 `row_factory`），
// 与列表同一条路。
class TreeView : public RecyclerView {
 public:
  TreeView();
  const char* kind() const override { return "tree"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  int contentWidth() const override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  // 树的 `selected` 是 items 下标（不是可见行号），滚动位置要反查。
  void ensureSelectedVisible() override;
  int wheelStep() const override;
  // 树的按下语义与列表不同（点箭头折叠、点已展开的节点折叠），所以覆写
  // 列表留的两个钩子，而不是重写整个 `dispatchMouseDown`——那会重复焦点、
  // 滚动条、按下态的细节，漏一条的症状是「树点得动但滚动条不再出现」。
  void onRowPressed(int row, int windowX, int windowY) override;
  void onRowReleased(int row, int windowX, int windowY) override;
  // `items` / `selected` / `rowHeight` / `onSelect` 都从 `RecyclerView` 继承：
  // 树就是「行数由可见行决定」的列表，多一份同名成员会让两边的选中状态
  // 各走各的（读 `tree.selected` 与列表内部那个不是同一个数）。
  int indent = 14;
  int treePadX = 10;
  // 折叠箭头格的边长（设计值）；0 表示跟随 fontSize。
  // VS Code 文件树固定用 16px 的箭头格，不随字号变化。
  int chevronSize = 0;
  // 用矢量折线画折叠箭头（VS Code 风格），不依赖系统图标字体。
  bool vectorChevrons = false;
  // 「还没加载的目录」这一行在文本末尾用什么标记（默认 `"/"`）。
  //
  // 为什么是可配置的：`items` 只有「缩进 + 文本」，库分不清「这一行是目录」
  // 与「这个文件名恰以斜杠结尾」。写死成 `/` 会让 `README/` 这类文件名被画
  // 上折叠箭头、点一下还去读盘——用户看到的就是「文件被识别成了目录」。
  //
  // 置空表示「这棵树没有懒加载标记」：有子节点完全靠「下一行更深」判断，
  // 而「未加载的目录」在这套数据里本来就不存在。
  std::string dirSuffix = "/";

  // 点一行时要不要顺带折叠 / 展开它（默认要）。
  //
  // ── 为什么需要关掉 ──
  // 「点行即折叠」对文件树是对的（示例 `tree_view.py` 就靠它）。但树的用途
  // 不只文件树：AiZip 的左侧是「包内目录导航」，点一行是「进这一层」，而
  // 折叠由箭头负责。两者都绑在一次按下时，用户点一个目录会同时跳进去且把
  // 它收起来——下一眼看过去像「目录里什么都没有」。
  bool toggleOnPress = true;

  // 第 index 行的层级（0 = 根）、去掉缩进后的标签。
  int depthOf(int index) const;
  std::string labelOf(int index) const;
  // 该行是不是某个更深的「下一行」的父节点（只看相邻那行）。
  bool hasChildren(int index) const;
  // 一行的路径键：根到它自己的标签链（恢复展开 / 选中用）。
  std::string rowKey(int index) const;
  // 子项**已经在数据里**（不是「可能有、但还没读」）：`expandAll` 只摊开
  // 这些，否则一个未读过的目录会被标成已展开、箭头朝下而下面是空的。
  bool hasLoadedChildren(int index) const;
  // 当前可见的行号（折叠掉的子树不在里面）。
  std::vector<int> visibleRows() const;
  // 可见行号 → items 下标；越界返回 -1。
  //
  // 两个下标系统必须能互查：`selected` 与 `items` 用 items 下标，而
  // `row_view` / `row_bound` 用可见行号，折叠时两者不同。
  int itemIndexOfRow(int row) const;
  void setExpanded(int index, bool expanded);
  bool isExpanded(int index) const;
  void expandAll();
  void collapseAll();
  void toggleItem(int index);

 protected:
  // ── 覆写 ListView 的行数据入口 ──
  //
  // 行号是**可见行**的序号（0..visible_.size()-1），不是 items 的下标——
  // 折叠之后两者不同。`itemImpl` 给出去的值是原始 items 下标（字符串），
  // 绑定回调据此能找到自己的数据。
  int rowCountImpl() const override;
  Value itemImpl(int index) const override;
  // 绑定 / 回收回调拿到的是 **items 下标**，不是可见行号。
  int binderIndex(int row) const override;
  // 树的 `selected` 是 items 下标：只要它在 `items` 里就算数，**不必可见**。
  //
  // 覆写它的理由就是那个「点两次才展开」的缺陷：基类用可见行数夹选中，
  // 而折叠会让可见行数掉到 items 下标之下——一次「点目录展开」会顺带把
  // 选中清成 -1，脚本的 `on_select` 于是看到「什么都没选」。
  bool selectionStillValid() const override;
  // 树的行视图：没有自定义工厂时造一个只有文字的 Label，但缩进与
  // 折叠箭头不画在行视图里（它们是树的骨架，画在 `drawSelf`）。
  ViewPtr createRowView(int index) override;
  void bindRowView(const ViewPtr& view, int index, const Value& item) override;

 private:
  // 可见行变了（items / 折叠状态 / 尺寸变化）后重算一遍。
  void rebuildRows();
  // 折叠箭头的横向范围（局部坐标）。点击它只折叠，不选中。
  Rect chevronRect(int visibleIndex) const;
  // 箭头格的实际边长（设计值）。
  int chevronSide() const;
  // 箭头那一格占多宽（设计值）：箭头 + 它与图标的间隙。目录画、文件空着，
  // 两列必须占同样的宽，否则同层的目录比文件向左突出一格。
  int chevronSlot() const;
  // 「内容从哪开始」：留白 + 每层缩进 + 箭头格（设计值）。
  int rowLead(int visibleIndex) const;
  void toggleRow(int index);

  // 每个「行号」一个展开标志。行号就是 items 的下标——脚本换掉 items 时
  // 一起重置，所以不会出现「下标留着、含义已经不是那一行」。
  std::vector<bool> expanded_;
  std::vector<int> visible_;
  // 可见行的最长宽度（缓存）。逐行量文本在长列表里很贵，而它只在 items /
  // 折叠状态变化时才变。
  mutable int contentWidthCache_ = -1;
  // `expanded` 属性最近一次的值。`items` 换了之后按它重置——XML 里属性的
  // 书写顺序不该决定结果，而「先 expanded 后 items」是最自然的写法。
  bool expandDefault_ = false;
};

// 标签页：顶上一排页签，底下只显示选中的那一页。
//
// ── 页签文字取子视图的 `text` ──
//
// 不另设 `tabs` 列表：那会把「第几个文字配第几个子视图」变成一份要维护的
// 对应关系，而两份信息一旦错位，症状是「点了第二个页签显示第一个页面的
// 内容」。子视图自己的 `text` 只有一个来源，不可能对错。
//
// 页（子视图）**总是铺满**标签条以下的整块：不给它按 `width` / `height`
// 提示尺寸的机会。一个页的尺寸由容器决定是唯一说得通的语义——否则「切到
// 另一个页尺寸变了」会让整个窗口跟着跳。
//
// 没选中的页被排成**空矩形**（而不是 `visible = false`）：空矩形不画、也
// 不参与命中，切换回来时重新排一次就好了。用 `visible` 的话脚本会看到
// 「这个页看不见了」，而那与「它在另一个页签里」是两件事。
class TabView : public View {
 public:
  TabView();
  const char* kind() const override { return "tabview"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  void layoutChildren(const Rect& content) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void cancelGesture() override;

  int selected = 0;
  int tabHeight = 36;
  int tabPadX = 14;
  int tabGap = 2;
  // 用户点了别的页签（参数是新下标）。
  Handler onChange;

  // 页签文字：子视图的 `text`，空时用「页 N」。
  std::string tabLabel(int index) const;
  // 第 index 个页签的矩形（本视图局部坐标）。绘制与命中共用这一条。
  Rect tabRect(int index) const;
  // 点 (x, y)（窗口坐标）落在第几个页签上；不在任何页签上返回 -1。
  int tabAt(int windowX, int windowY) const;

 private:
  void selectTab(int index, bool notify);
  // 切页要**重排**（页的矩形变了），而 `View::requestLayout` 只 invalidate。
  void requestWindowLayout();
  int pressedTab_ = -1;
  int hotTab_ = -1;
};

// 状态栏：一行内容 + 顶部一条分隔线。
//
// ── 两种形态 ──
// 1. **容器**（默认）：子视图按线性排。`<StatusBar><Label .../></StatusBar>`
//    就是这一种，dashboard 示例用的它。
// 2. **字段**：`set_fields(...)` 之后走自绘，子视图全部隐藏。
//
// 为什么要第二种：原版状态栏的信息量不是「几个文字横排」——左边是一整条
// 路径（放不下要从**左侧**裁掉，因为尾部才是文件名），中间是四个胶囊，
// 右边是缩放与坐标。三段的排版互相挤让，靠线性容器排不出来：路径有多宽
// 取决于胶囊占了多少，而胶囊不能被裁掉一半。
class StatusBar : public GroupView {
 public:
  StatusBar();
  const char* kind() const override { return "statusbar"; }
  void drawSelf(Canvas& canvas) override;
  void layoutChildren(const Rect& content) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  // ── 字段形态 ──
  //
  // 一旦设过 `left` / `badges` / `right` 中任意一项，就切到字段形态。切回
  // 容器形态没有入口：状态栏一旦用来报状态，再塞子视图没有意义。
  std::string left;                    // 路径。放不下时从左侧裁
  std::string tag;                     // 格式标签（PNG / JPEG…），作为第一个胶囊
  std::vector<std::string> badges;     // 其余胶囊：尺寸、大小、第几张
  std::string right;                   // 右侧一段：缩放 + 坐标 + 旋转
  bool showHome = false;               // 左侧先画一个小房子图标

  // 版式（设计值，与原版 `StatusStyle` 同名同值）
  int padX = 16;
  int homeIconSize = 15;
  int tagPadX = 6;
  int tagHeight = 19;
  int tagRadius = 4;

 private:
  // 子视图在这一层隐藏：布局、绘制、命中共用同一个谓词（见 `view.cpp`），
  // 所以一条 `visible = false` 就够了。
  void hideChildren();
  bool hasFields() const;
  bool fieldsMode_ = false;
};

// 按钮条：横向排一组按钮，间距与两端留白统一。
class ButtonBar : public GroupView {
 public:
  ButtonBar();
  const char* kind() const override { return "buttonbar"; }
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  void layoutChildren(const Rect& content) override;
  Size measureSelf(const Size& available) override;

  int edgePad = 12;
  bool centered = false;
};

// 可折叠侧栏：`collapsed = true` 时宽度收敛到 0，内容被裁掉。
//
// 收起时不改 visible：中途隐藏内容会让画面空一阵，反而更跳。宽度收到 0
// 之后内容自然被裁——「缩没了」与「一下消失」的观感差别就在这里。
class SidePanel : public GroupView {
 public:
  SidePanel();
  const char* kind() const override { return "sidepanel"; }
  Size measureSelf(const Size& available) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  bool collapsed = false;
  int expandedWidth = 230;
};

// 按钮：悬停变亮/变暗。点击在「按下与松开都在内部」时算数。
//
// ── `style` 而不是枚举类 ──
//
// 五种外观（outline / primary / subtle / flat / ghost）是 AiUI 的 ButtonStyle。
// 这里用整数（0..4）而不是枚举，理由与 `iconPlacement` 相同：它在脚本里是
// `button.style = "primary"`，字符串解析在 setProperty 收敛，C++ 侧要在一个
// switch 里用。写成枚举只会多一层转换，脚本仍然写字符串。
class Button : public View {
 public:
  Button();
  const char* kind() const override { return "button"; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  void applyRoleDefaults() override;
  void syncWindowState() override;
  Color effectiveForeground() const override;
  // 描边只属于 outline 样式。
  //
  // `borderRole` 在构造里就设成了 `controlBorder`，基类 `View::draw` 据此画
  // 一圈描边。`resolvePalette` 里那句「style != 0 时 edge 保持 kNoColor」只
  // 影响它自己返回的值，基类并不读——于是 `subtle` 按钮仍然套着圆角框，
  // 纯图标工具栏上就是八个方框。这里按样式回答，绘制代码不必改字段。
  Color effectiveBorderColor() const override;

  // 外观样式：0 outline、1 subtle、2 flat、3 ghost、4 primary。
  int style = 0;
  // 按钮**永远**接管鼠标按下，与脚本有没有绑 `on_click` 无关。
  //
  // 按下态是外观（底色压深一档），不是行为。早先它跟着 `onClick` 走，于是
  // 一个只用来展示的按钮按住时毫无变化——用户报的「按钮点击没有反馈」。
  bool takesPress() const override { return true; }
  // 打开一个地址（`ui.button("官网", href="https://...")`）。本库不实现网络，
  // 只有窗口层的 `role="link"` 会用；留着它是为了让「按钮带目标」有地方放。
  std::string href;

 private:
  // 样式 → 三个颜色。见 view.cpp 里那段长注释：不能按底色明暗算。
  void resolvePalette(Color* fill, Color* edge, Color* ink) const;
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
  // 用户是否显式设过 `hover_background`；显式 `transparent` 也要压过
  // role 默认的悬停灰底，否则「不要悬停底色」会失效。
  bool hoverBackgroundSet_ = false;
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
//
// ── 光标位置为什么曾经是错的 ──
//
// 早先这里用 `canvas.drawText` 画字（GDI+ `DrawString`，左侧自带 em/6 排版
// 留白），却用 `measureText` 的前缀宽度算光标。两套排版算法的原点差几个
// 像素，于是光标永远比字靠左——用户看到的就是「输入框里的光标位置不对」。
//
// 现在绘制走 `drawRun`、插入点走 `native::runOffsets`、推进量走
// `native::advanceText`，三者共用同一套 `GenericTypographic` 格式（见
// `native_gdiplus.cpp` 的 `applyRunFormat`）。坐标同源，光标才落在字缝里。
class Input : public View {
 public:
  Input();
  const char* kind() const override { return "input"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  bool dispatchText(const std::string& utf8) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  bool dispatchDoubleClick(int windowX, int windowY) override;
  bool dispatchWheel(int windowX, int windowY, int delta) override;
  // 指针离开窗口：拖选文字/拖滑块需要跨窗口持续，由 continuesGesture 判定。
  bool continuesGestureOutsideWindow() const override;
  void cancelGesture() override;
  // 光标闪烁（见 View::toggleCaretBlink）。只有聚焦的输入框要闪。
  void toggleCaretBlink() override;
  bool blinksCaret() const override { return focused; }
  // 失焦时取消文本选区。
  //
  // 为什么必须在这里：焦点转移发生在 `Window::mouseDown` / `doubleClick`，
  // 它先 `clearFocus()` 整棵树再给新的控件。那段高亮如果留着，用户看到的是
  // 「选中的字还在」，而 `selected` / `copy()` 已经跟着焦点走了——同一个
  // 状态有两个答案。系统输入框失焦时也是取消选区，不是保留高亮。
  void clearFocus() override;

  // 聚焦时边框换成强调色（用户显式设过的描边不碰：那是刻意的）。
  //
  // 为什么是「算」而不是在 drawSelf 里改字段：绘制不该写状态。早先的写法是
  // 聚焦时把 `borderColor` 改掉、失焦时再改回来，于是「用户设的色」与「控件
  // 算出来的色」混在同一个字段里，重画一次就丢了原值。
  Color effectiveBorderColor() const override;

  // 光标放到离 localX 最近的位置（点进来时调）
  void placeCaretAt(int localX, int localY);
  // Shift 点击 / 拖拽：把光标移到 localX 处并保留锚点，从而形成选区。
  void extendCaretTo(int localX, int localY);
  void setCaretToEnd();
  void insertText(const std::string& utf8);
  void backspace();
  void eraseForward();
  // ── 选区与剪贴板（脚本也能调，用来做右键菜单 / 外部工具按钮）──
  void selectAll();
  // 选中 [begin, end) 的字节区间。下标超出范围时夹住。
  void selectRange(std::size_t begin, std::size_t end);
  std::string selectedText() const;
  // 选区下标的 Value 形式（属性表与 getProperty 共用）。
  Value selectionIndices() const;
  bool copySelection();
  bool cutSelection();
  bool pasteClipboard();
  // takesFocus() 为真时，窗口在点中后调它放光标
  void focusAt(int localX) override;
  void focusAtPoint(int localX, int localY) override;

  // 焦点变化：拿到焦点时把光标坐标交给输入法（否则中文输入时候选框不会
  // 出现在输入框下面），失焦时不用做什么——`updateImeCaret` 会自己忽略。
  void syncWindowState() override;

  // 插入点表的只读快照。脚本层用它断言「追加字符后前面的插入点不变」——
  // 那是「打字时已输入的字不会动」的可断言形式（脚本没有像素能力）。
  std::vector<int> caretOffsetsSnapshot() const { return caretOffsets(); }

  // 文本变化时回调（参数是新文本）。脚本用它在输入过程中做过滤/联动。
  Handler onInput;
  // 回车。参数是当前文本（`def submit(ev):`）。
  Handler onSubmit;

  // ── 输入框的外观与语义 ──
  // 空内容时的提示文字。为什么不是 `text` 的默认值：提示不该被当成内容
  // 提交出去，`field.text` 读到的必须是用户真的打进去的字。
  std::string cue;
  // 密码模式：显示为圆点，内容仍是原文，可选中可复制。
  bool password = false;
  // 多行模式：按控件宽度自动折行，Up/Down 跨行移动，Shift+Enter 插入换行。
  bool multiline = false;
  // 尾部图标（`icon` 的右端位置）——密码显隐、清空按钮这类行内按钮。
  // 与前置图标一样参与文字区宽度计算，否则文字会压到图标上。
  bool tailIconVisible = false;
  IconPtr tailIcon;
  int tailIconSize = 14;
  int tailIconGap = 8;
  // 大纲留白（设计值）。早先的 10/7 是照着 `#C8C8C8` 那套老配色调的，
  // 换成 pane 底 + controlBorder 之后 11 才与按钮的 12 对齐。
  int padX = 11;

 private:
  // 显示用文本：密码模式下一个码点一个 U+2022。
  std::string displayText() const;
  struct VisualLine {
    std::size_t start = 0;
    std::size_t end = 0;
    std::vector<int> offsets;
  };
  // 按宽度折行后的可视行；多行模式的光标、绘制、命中都读这一份。
  std::vector<VisualLine> layoutLines() const;
  int lineAdvance() const;
  int xInLine(const VisualLine& line, std::size_t byteIndex) const;
  std::size_t lineHitByte(const VisualLine& line, int localX) const;
  int caretLineIndex() const;
  bool moveCaretVertical(int direction, bool extend);
  // 「第几个码点」与「第几个 UTF-8 字节」的换算。插入点、选区下标全用字节
  // 下标（与 `text` 的语义一致），而排版表按码点存。
  std::vector<int> caretOffsets() const;
  // 第 byteIndex 字节处的像素位置（相对文本起点）。命中测试与光标共用。
  int xForByte(std::size_t byteIndex) const;
  // 最接近 localX 的字节下标。
  std::size_t hitTestByte(int localX) const;
  std::size_t hitTestByte(int localX, int localY) const;
  // 保证光标在可视区内（推进 scroll_）
  void ensureCaretVisible();
  // 把光标的客户区坐标交给窗口层，让输入法的组字串/候选框贴过来。
  // 移动光标、输入、删除、滚动之后都要调一次——输入法不会自己猜。
  void updateImeCaret();
  // 删掉 [begin, end) 的字节
  void eraseRange(std::size_t begin, std::size_t end);
  // 文本区的左右边界（物理像素）。滚动、裁剪、绘制必须同一口径，否则
  // 「滚动量够了但末字仍被切」。
  Rect textRect() const;
  Rect tailIconRect() const;
  // 有选区时返回 true 并写出字节区间。
  bool selectionRange(std::size_t* begin, std::size_t* end) const;
  void deleteSelection();
  // 光标移到 target；`extend` 为真时保留锚点（Shift 扩展选区）。
  bool moveCaret(std::size_t target, bool extend);
  // 这次手势是否按着 Shift（读窗口上的手势状态，不去问系统）。
  bool shiftGesture() const;

  // 光标位置（UTF-8 字节下标）
  std::size_t caret_ = 0;
  // 选区（字节下标）。两者相等表示没有选区。
  //
  // 为什么两个字段而不是一个「锚点 + 光标」：这是**系统输入框**的模型——
  // 拖选时锚点不动、光标跟着鼠标走，所以选区可以反向（从右往左拖）。
  // 早先只有这条路径（键盘移动时把两者都清掉），于是「从右往左拖选中」永远
  // 只能选到一个字。
  std::size_t selectBegin_ = 0;
  std::size_t selectEnd_ = 0;
  // 拖选状态。按下时置真，移动时把 `selectEnd_` 拖过去；松开时置假。
  //
  // 为什么不靠 `pressed`：`pressed` 是「按下态外观」的状态位，容器也会用；
  // 而拖选要求「按下点在本控件内」之后**即使指针移出控件**也继续跟随——
  // 那需要本控件自己记住这次手势。
  bool selecting_ = false;
  // 文本比框宽时，文本整体左移的像素数
  int scroll_ = 0;
  // 多行模式的纵向滚动量（像素）
  int scrollY_ = 0;
  // 排版缓存：文本/字号/DPI 变了才重算。插入点每帧都要，而重排一次不便宜。
  mutable std::vector<int> offsets_;
  mutable std::string offsetsKey_;
  mutable int offsetsFont_ = 0;
  // 多行折行缓存：文本、字号、宽度任一变化时重排。
  mutable std::vector<VisualLine> lines_;
  mutable std::string linesKey_;
  mutable int linesFont_ = 0;
  mutable int linesWidth_ = 0;
  // 是否已经把光标坐标上报给输入法。见 `syncWindowState`。
  bool imeReported_ = false;
};

// 双栏内部统一按实际像素联动。脚本仍用各控件原有的滚动单位。
class CodePane : public View {
 public:
  virtual int scrollPixels() const = 0;
  virtual int maxScrollPixels() const = 0;
  virtual void scrollToPixels(int offset) = 0;
  virtual int linePixels() const = 0;
  void dispatchMouseMove(int windowX, int windowY) override;
  bool dispatchWheel(int windowX, int windowY, int delta) override;
  void scrollByWheel(int delta);
  Handler onScroll;

 protected:
  ScrollBarVisibility scrollBarVisibility_;
  void notifyScrollChanged();

 private:
  friend class CodeView;
  class CodeView* host_ = nullptr;
};

// ── CodeEditor：多语言语法高亮代码编辑器 ──
//
// 与 Input 的分工：Input 是单行输入框；CodeEditor 是只读或可编辑的多行
// 代码/富文本展示控件，带行号、语法高亮、横向/纵向滚动、拖选/双击选词与
// Ctrl+C 复制。高亮规则是数据：内置多种语言方案，脚本可用 `set_highlight`
// 覆盖关键字/注释/字符串等规则，或用 `highlight_colors` 覆盖全局配色。
class CodeEditor : public CodePane {
 public:
  struct Impl;
  CodeEditor();
  ~CodeEditor() override;
  const char* kind() const override { return "code_editor"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  bool dispatchText(const std::string& utf8) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool dispatchDoubleClick(int windowX, int windowY) override;
  int linePixels() const override;
  bool continuesGestureOutsideWindow() const override;
  void cancelGesture() override;
  void toggleCaretBlink() override;
  bool blinksCaret() const override { return focused && visible; }
  void clearFocus() override;
  // 窗口层的 focusAt 只有横坐标；真正的二维落点在 dispatchMouseDown /
  // dispatchDoubleClick 里按完整坐标计算，所以这里不做事。
  void focusAt(int localX) override { (void)localX; }

  // ── 选区与剪贴板（脚本也可通过同名方法调用）──
  void selectAll();
  // 选中 [begin, end) 的 UTF-8 字节区间；越界自动夹住。
  void selectRange(std::size_t begin, std::size_t end);
  std::string selectedText() const;
  Value selectionIndices() const;
  bool copySelection();
  bool cutSelection();
  bool pasteClipboard();

  // ── 滚动 ──
  void scrollTo(int offset);
  void scrollToX(int offset);
  int scrollY() const;
  int scrollX() const;
  int lineCount() const;
  int maxScroll() const;
  int maxScrollX() const;

  // ── 高亮方案 ──
  // 方案是字典：keywords / types / builtins / constants / operators /
  // line_comment / block_comment / strings / colors / case_insensitive /
  // base。未给出的字段沿用该语言的内置规则；未知语言从 base 或通用词法器
  // 起步。返回 false 表示传入的不是字典。
  bool setHighlight(const std::string& lang, const Value& rules);
  Value getHighlight(const std::string& lang) const;
  bool resetHighlight(const std::string& lang);
  // 从 JSON 配置文件加载/覆盖一种语言（正则规则 + 颜色）。
  bool loadLanguageFile(const std::string& path);
  // 诊断用：当前高亮片段列表，每项 [start, end, kind]（原文 UTF-8 字节下标）。
  Value highlightSpans() const;
  // 带颜色的高亮片段：每项 [start, end, kind, color]，供 MarkdownPreview
  // 代码块等控件复用同一套语言配置与分词引擎。
  Value highlightColoredSpans() const;
  // 内置与自定义语言名列表。
  Value languageNames() const;

  // 编辑内容变化时回调（参数是新文本）。只读模式不会触发。
  Handler onChange;

  // 属性对应的公开字段（与 Input 的 cue/password 同一种风格）。
  std::string language = "plaintext";
  bool readOnly = false;
  bool showLineNumbers = true;
  bool highlight = true;
  bool showActiveLine = true;
  // 0 表示按字体自然行高自动计算（行与行贴合、无额外间隙）。
  int lineHeight = 0;
  int tabSize = 4;
  int padX = 12;
  Value highlightColors;

 protected:
  virtual void onTextChanged() {}

 private:
  friend class DiffView;
  void setDisplayRows(std::vector<int> rows, int count);
  int scrollPixels() const override { return scrollY(); }
  int maxScrollPixels() const override { return maxScroll(); }
  void scrollToPixels(int offset) override { scrollTo(offset); }
  std::unique_ptr<Impl> impl_;
};

// CodeView 管理左右面板、显示模式与分隔条。滚动位置如何映射由具体视图决定。
class CodeView : public View {
 public:
  enum class Mode { Editor, Preview, Split };
  ~CodeView() override;
  const char* kind() const override { return "code_view"; }
  void setMode(Mode mode);
  Mode mode() const { return mode_; }
  void setSyncScroll(bool enabled);
  bool syncScroll() const { return syncScroll_; }
  const std::shared_ptr<CodePane>& leftPane() const { return left_; }
  const std::shared_ptr<CodePane>& rightPane() const { return right_; }
  const ViewPtr& splitter() const { return splitter_; }
  CodePane& primaryPane() const;
  Size measureSelf(const Size& available) override;
  void layoutChildren(const Rect& content) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

 protected:
  CodeView(std::shared_ptr<CodePane> left, std::shared_ptr<CodePane> right);
  virtual int headerHeight() const { return 0; }
  // source 为主动滚动的栏。重新布局后传 nullptr，供派生类恢复位置。
  virtual void onSyncScroll(CodePane* source) = 0;

 private:
  friend class CodePane;
  class Splitter;
  void synchronize(CodePane* source);
  int clampWidth(int width, int available) const;

  std::shared_ptr<CodePane> left_;
  std::shared_ptr<CodePane> right_;
  ViewPtr splitter_;
  Mode mode_ = Mode::Split;
  double splitRatio_ = 0.5;
  bool syncScroll_ = true;
  enum class SyncState { Idle, Scrolling, Layout };
  SyncState syncState_ = SyncState::Idle;
};

// ── DiffView：修改前 / 修改后并排对比 ──
//
// 两栏共用 CodeEditor 的语言配置与语法高亮，按相同像素偏移对齐。
// 行级 LCS 对比给删除行标红、新增行标绿。脚本接口：ui.diff_view(before, after, language)。
class DiffView : public CodeView {
 public:
  struct Impl;
  DiffView();
  ~DiffView() override;
  const char* kind() const override { return "diff_view"; }
  bool loadGit(const std::string& path);
  // 一次更新两侧，可附带后台取得的 Git 零上下文区段。
  void setTexts(std::string original, std::string modified,
                const std::string& patch = {});
  bool dispatchWheel(int x, int y, int delta) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  bool dispatchDoubleClick(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;

  std::string before;
  std::string after;
  std::string language = "plaintext";
  std::string beforeTitle = "修改前";
  std::string afterTitle = "修改后";
  int fontSize = 14;
  int lineHeight = 0;
  bool lineNumbers = true;
  bool highlight = true;
  bool unified = false;
  Value highlightColors;

 private:
  bool onCollapsedRow(int windowX, int windowY) const;
  void onSyncScroll(CodePane* source) override;
  void updateDiff(const std::string& patch = {});
  int headerHeight() const override;
  std::unique_ptr<Impl> impl_;
};

// ── MarkdownPreview：只读 Markdown 富文本预览 ──
//
// 解析标题、段落、行内样式、列表、代码块、引用、表格与分隔线，支持拖选、
// 双击选词、Ctrl+A / Ctrl+C、滚轮滚动与统一滚动条。脚本接口：
// ui.markdown_preview(text="")；内容高度按设计值通过 content_height 读取。
class MarkdownPreview : public CodePane {
 public:
  struct Impl;
  MarkdownPreview();
  ~MarkdownPreview() override;
  const char* kind() const override { return "markdown_preview"; }
  bool takesFocus() const override { return true; }
  Size measureSelf(const Size& available) override;
  void drawSelf(Canvas& canvas) override;
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchKey(const std::string& key) override;
  bool dispatchMouseDown(int windowX, int windowY) override;
  bool dispatchMouseUp(int windowX, int windowY) override;
  void dispatchMouseMove(int windowX, int windowY) override;
  void dispatchMouseLeave() override;
  bool dispatchDoubleClick(int windowX, int windowY) override;
  int linePixels() const override;
  bool continuesGestureOutsideWindow() const override;
  void cancelGesture() override;
  void clearFocus() override;
  void focusAt(int localX) override { (void)localX; }

  void selectAll();
  void selectRange(std::size_t begin, std::size_t end);
  std::string selectedText() const;
  Value selectionIndices() const;
  bool copySelection();
  void scrollTo(int offset);
  int scrollY() const;
  int contentHeight() const;
  int maxScroll() const;

  // 渲染样式：字典键见 md_preview.cpp；setStyle 在现有样式上增量合并，
  // resetStyle 恢复默认，loadStyleFile 从 JSON 文件完整加载（默认值 + 文件项）。
  bool setStyle(const Value& rules);
  Value getStyle() const;
  bool resetStyle();
  bool loadStyleFile(const std::string& path);

  // 代码块语法高亮：直接转发给内部 CodeEditor 分词引擎。
  bool setHighlight(const std::string& lang, const Value& rules);
  Value getHighlight(const std::string& lang) const;
  bool resetHighlight(const std::string& lang);
  bool loadLanguageFile(const std::string& path);
  Value languageNames() const;

  // 点击链接：已绑定 on_link 时交给脚本；否则交给系统默认浏览器打开。
  Handler onLink;

  int fontSize = 14;
  int lineHeight = 0;
  int padX = 16;  // 左右等宽，固定高度时还需容纳贴边滚动条。
  int padY = 0;
  int maxWidth = 0;  // 设计值；大于 0 时限制内容列最大宽度并水平居中。
  bool selectable = true;
  // false：固定高度，内容溢出时显示自身滚动条（模式 1）。
  // true ：高度随内容自适应（wrap），不画自身滚动条，由父视图（如 ScrollView）滚动（模式 2）。
  bool autoHeight = false;
  Color selectionColor = kNoColor;
  // 代码块高亮复用 CodeEditor 的调色板覆盖字典（与 CodeEditor.highlight_colors 同形）。
  Value highlightColors;

 protected:
  // 派生控件可直接给出已分段的自定义块，复用同一套 Markdown 排版、选择和滚动。
  // 格式字典与 custom_formats 相同，已知块边界时无需再写正则。
  struct FormattedBlock {
    Value format;
    std::string body;
  };
  void setFormattedBlocks(std::vector<FormattedBlock> blocks);
  virtual void activateLink(const std::string& url);
  // 派生控件可让某些链接只响应点击，不从链接文字启动拖选或双击选词。
  virtual bool canSelectLinkText(const std::string&) const { return true; }

 private:
  int scrollPixels() const override;
  int maxScrollPixels() const override;
  void scrollToPixels(int offset) override;
  void resetDocument();
  friend class MarkdownCodeView;
  std::unique_ptr<Impl> impl_;
};

// Markdown 的源码与预览使用同一份文本。单栏与双栏切换保留各自控件。
class MarkdownCodeView : public CodeView {
 public:
  MarkdownCodeView();
  bool setProperty(const std::string& name, const Value& value) override;
  Value getProperty(const std::string& name) const override;
  bool dispatchWheel(int x, int y, int delta) override;

 private:
  void onSyncScroll(CodePane* source) override;
  // 按源码行保存阅读位置。没有可用标题或滚到末尾时保留全篇比例。
  double sourceLine_ = -1;
  double progress_ = 0;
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
  // 内容透明：只让客户区绘制带逐像素 alpha 并与 DWM Acrylic 合成，
  // `background` 作为亚克力着色色。窗口样式、标题栏、系统边框与四边缩放
  // 完全不变——需要去掉系统标题栏时仍用 `system_frame = false`。
  bool transparent = false;
  bool resizable = true;
  bool minimizable = true;
  bool maximizable = true;
  // 窗口是否接受输入。模态弹窗打开时主窗口置假：它照样画、照样响应重绘，
  // 只是收不到鼠标与键盘——`EnableWindow(false)` 在系统眼里就是这个意思。
  bool enabled = true;
  // 建窗时摆到所在显示器的**工作区**中央，而不是让系统按 `CW_USEDEFAULT`
  // 层叠摆放。
  //
  // ── 为什么弹窗必须显式要求它 ──
  // `CW_USEDEFAULT` 是按「第几个窗口」逐次右移下移的。主窗口先建、接着弹窗
  // 建出来就带那段偏移，大窗口看不出来，560×176 的参数框一眼就偏——用户报
  // 的是「弹窗没居中」。
  //
  // 与 `systemFrame` 一样是**声明**而不是调用 `center()`：调用式写法要求
  // 「必须在建窗之后、显示之前」这条顺序，而那正是属性驱动要消灭的东西。
  bool centerOnScreen = false;
  bool fitWorkArea = false;  // 仅在建窗时限制外框大小，保留用户后续调整。
  // 初始尺寸与最小尺寸（设计值）
  int initialWidth = 900;
  int initialHeight = 620;
  int minWidth = 320;
  int minHeight = 220;

  // 窗口图标（任务栏 / Alt+Tab / 标题栏左侧）。空表示用 launcher 自带的
  // 那个默认图标——也就是完全不碰，让系统按 exe 的嵌入资源决定。
  IconPtr icon;

  // 宿主窗口（owned window）。非空时这个窗口建出来就是它的 owned window：
  // 永远浮在宿主之上、宿主最小化时跟着隐藏、关掉宿主时一起关闭。
  //
  // ── 为什么需要它 ──
  // 弹窗做成独立小窗之后，它是**另一个顶层窗口**。不带 owner 的话用户点一下
  // 主窗口，弹窗就沉到后面去了——而它可能还压在「确定之后再动」这条路径上，
  // 用户以为程序卡住。owner 关系是 Windows 上表达「这是我的一部分」的唯一
  // 方式，靠 `SetWindowPos(HWND_TOPMOST)` 做不到（那会让弹窗盖住别的程序）。
  std::shared_ptr<Window> owner;

  // ── 生命周期 ──
  // 建窗口并跑消息循环；返回时窗口已关闭。返回 false 表示创建失败。
  bool show();
  // 只建窗口，不进消息循环。
  bool create();
  // 建窗口并立即显示，但**不进**消息循环。
  //
  // ── 为什么需要它与 show() 并存 ──
  // 一个线程只有一条消息队列。对话框作为独立小窗时不能自己跑循环——那样
  // 主窗口会冻住（用户看不到压缩还在推进、也点不到取消）。所以它把自己
  // 挂进主窗口的循环里：`present()` 负责「显示」，消息由主窗口那条 `show()`
  // 派发。`close()` 关掉它时也只关自己（见平台的 `loopAnchor`）。
  bool present();
  // 建窗口但**不显示**，也不进消息循环。之后用 `reveal()` 让它出现。
  //
  // ── 为什么需要它 ──
  // 右键「解压到当前目录」这类一键动作不需要主界面：用户只想看到进度框，
  // 做完就该消失。可是消息循环必须挂在某个窗口上（单线程一条队列），而
  // `create()` 末尾会无条件显示窗口——那就必然闪一下主界面。
  //
  // 所以把「建」与「显示」拆开：这里只建（消息循环可以挂在它上面），等到
  // 确实需要主界面时再 `reveal()`。做完直接 `close()`，用户一个像素都没
  // 见到主窗口。
  bool createHidden();
  // 建窗口（不显示）并跑消息循环；返回时窗口已关闭。
  //
  // 它存在的唯一理由是「一键动作期间要跑消息循环（进度框得能刷、能取消），
  // 而主窗口不该出现」。与 `show()` 的区别只有「一开始是否显示」。
  bool showHidden();
  // 让 `createHidden()` 建的窗口出现并画首帧。已显示的窗口上调用无害。
  void reveal();
  // 这个窗口此刻是不是显示着。判据是**真的显示了吗**，不是「有没有建过」：
  // 「一键动作不该带出主界面」这件事只能用它验。
  bool isVisible() const;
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

  // ── 浮层（下拉列表、弹出菜单）──
  //
  // 浮层画在整棵树**之上**、用**窗口坐标**、并且优先收鼠标。这三条缺一不可：
  // 画在树里会被父容器的裁剪切掉、被后面的兄弟视图盖住；用局部坐标则会与
  // 控件自身的滚动量缠在一起。控件在展开时把自己登记进来，收起时置空。
  //
  // 为什么是裸指针而不是 shared_ptr：浮层的生命周期由控件持有（控件析构时
  // 会自己撤），窗口只是「知道现在有谁要盖在上面」。用 shared_ptr 会让
  // 窗口延长控件的寿命，而这个库的树是脚本显式管理的——多活一会儿反而
  // 让 `box.clear()` 之后还留着看不见的控件。
  void setOverlay(View* overlay);
  View* overlay() const { return overlay_; }

  void invalidate();
  // 只标某一块（客户区坐标）。矩形为空时退化成整窗。
  //
  // ── 为什么现在做脏区 ──
  // `view.cpp` 顶部那段写着「刻意没有脏区」，理由是写错的症状极难复现。
  // 那条判断在「每帧画 20ms」面前不再成立：看图滚轮每帧都要重画一次，
  // 而侧栏九个控件与动画毫无关系。这里的实现是**保守**的——绘制时整棵树
  // 仍然走一遍（每个视图自己 `pushClip`），只是外面多裁一刀、最后只贴
  // 那一块。所以「画错了」不受影响，只有「贴哪一块」变了。
  void invalidateRect(const Rect& area);
  // 这一帧是否被裁在某个矩形里（见 `invalidateRect`）。`paintInto` 期间为真。
  bool hasClippedDraw() const;
  Rect clipDrawArea() const;
  void requestLayout();

  // 消化一轮排队中的窗口消息并画一帧，不阻塞。
  //
  // ── 为什么需要它 ──
  // 解压、压缩这类长任务是同步跑的：脚本在进度回调里阻塞时，消息循环轮
  // 不到派发 `WM_PAINT`，进度框连显示都做不到。每推进一轮调一次这里，
  // 进度条才会动，取消按钮才点得动。
  //
  // 与 `show()` 的区别：`show` 阻塞在消息循环里直到窗口关闭；这里立即返回。
  void processMessages();

  // 定时器：窗口显示后开始计时，到点调 fn 一次。脚本写
  // `win.after(500, tick)`。拖动窗口时消息循环照常跑，所以它同时是「延时任务」
  // 与「动画帧」——不需要另造一套。
  void after(int milliseconds, const Handler& fn);
  // 取消全部未触发的定时器（关窗时调，避免回调打到已销毁的窗口上）
  void cancelTimers();

  // 光标闪烁：按需起一个 530ms 的重复定时器，没有聚焦控件时立刻撤掉。
  //
  // 为什么由窗口层管而不是控件自己排 `after`：控件会随界面重排被销毁、
  // 重建，各自的定时器很容易在销毁之后还留着回调。窗口层只有一个点，
  // 「有没有人需要闪」每次现问一遍树，状态不会漏。
  void updateCaretBlink();
  void caretBlinkTick();
  // 闪烁定时器此刻开着吗。暴露成只读方法是为了可断言：脚本没法看定时器，
  // 「失焦后不该再每 530ms 重画整窗」只能靠这个状态判断。
  bool caretBlinking() const { return blinkTimer_ != 0; }

  // ── 事件 ──
  Handler onClose;
  Handler onResize;
  Handler onKey;
  // 文件拖放。参数是**路径列表**（`Value::List` 的元素是字符串）。
  //
  // ── 为什么一次给全部路径 ──
  // 用户框选十个文件一起拖，操作系统给的是一条消息带十个路径。拆成十次
  // 回调会让脚本无法判断「这是同一批」，而「一并压缩」恰恰要那个判断。
  Handler onDrop;

  // ── 平台层入口（native_win32.cpp 调用；测试也直接调）──
  void dropFiles(const std::vector<std::string>& paths);

  // ── 平台层入口（native_win32.cpp 调用；测试也直接调）──
  Hit hitTest(int windowX, int windowY);
  ViewPtr hitView(int windowX, int windowY);
  bool wantsPointer(int windowX, int windowY);
  // 子树里有没有等待移动阈值才开始拖出的视图（平台层移出客户区时问）。
  bool hasArmedDrag() const;
  void mouseDown(int windowX, int windowY, bool shift = false);
  void mouseUp(int windowX, int windowY);
  void rightClick(int windowX, int windowY);
  void mouseMove(int windowX, int windowY);
  bool doubleClick(int windowX, int windowY);
  // 指针离开窗口：有跨窗口手势时只清悬停、保留手势；否则结束悬停与手势。
  void pointerLeftWindow();
  // 无条件结束悬停与手势（失去捕获等场景用）。
  void mouseLeave();
  // 当前是否有一个在指针离开窗口后仍应继续的手势。
  bool continuesGestureOutsideWindow() const;
  // 按「指针底下那个视图声明的形状」设置系统光标。`WM_SETCURSOR` 调。
  void applyCursor(int windowX, int windowY);

  // 这一次鼠标手势的修饰键状态。由平台层在 `WM_LBUTTONDOWN` 时按真实键盘
  // 填好，脚本调 `win.mouse_down(x, y, True)` 时也能显式给。
  //
  // 为什么不在控件里直接问系统：那让「Shift+点击扩展选区」在自动化里无法
  // 触发（测试跑在没有键盘的进程里），而它是一个必须能被断言的行为。
  bool gestureShift() const { return gestureShift_; }
  bool keyDown(const std::string& key);
  bool textInput(const std::string& utf8);
  // 滚轮。`delta` 正向表示向上滚（与 WM_MOUSEWHEEL 的符号一致）。
  bool wheel(int windowX, int windowY, int delta);
  // 系统按钮动作（role 属性触发）
  void performRole(const std::string& role);
  void toggleMaximize();
  void minimize();
  // 窗口当前是否最大化。`role="maximize"` 的按钮靠它决定画哪个图标。
  bool isMaximized() const;
  void dispatchClose();
  void dispatchResize(int width, int height);
  // DPI 变了（拖到另一块不同缩放的显示器）。平台层在 `WM_DPICHANGED` 里叫。
  //
  // 必须与 `dispatchResize` 分开：那条只改客户区尺寸，而 DPI 变了之后所有
  // 设计值到物理像素的换算（`View::scale`、`px()`、行高、图标边长）都要按新
  // 比例重算。少了这一步，窗口换到 150% 的屏幕上是「尺寸对了、字还按 100%
  // 画」——比整窗拉伸更糟，因为大小对不上了但内容没跟上。
  void dispatchDpi(int dpi);
  // 到点的定时器；平台层在 WM_TIMER 里调
  void timerFired(unsigned id);
  // 排帧定时器到点（平台层在 `kFrameTickMessage` 里调）。
  //
  // 它与 `timerFired` 分开：`WM_TIMER` 自带定时器 id（wparam），而排帧线程
  // 发来的消息没有 id。这里按「表里最早的那个到点」派发——脚本的动画形态是
  // 「一帧一个 16ms 定时器」，表里同时最多一两个，取最早的那个正是它。
  void frameTick();
  // 表里还有短周期定时器吗。平台层用它决定「这一帧要不要重绘」以及「排帧
  // 线程该不该停」——没有待触发的帧还每 60ms 重绘一次整窗，就是空闲时占满
  // 一个 CPU 核。
  bool hasFrameTimer() const;
  // 排布（若需要）并画进 canvas
  void paintInto(Canvas& canvas);
  // 这一帧要贴回窗口的那一块。空矩形 ⇒ 整窗。见 `Impl::dirtyArea`。
  Rect dirtyAreaForPresent() const;
  // 贴完之后清掉脏区（平台层调）。
  void clearDirtyArea();
  // 窗口创建后把积压的定时器挂上（`after` 可能在 create 之前调）
  void flushTimers();

  void* nativeHandle() const { return handle_; }
  void setNativeHandle(void* handle) { handle_ = handle; }

  // 把输入法的候选/组字窗口贴到光标处（客户区坐标）。
  //
  // 由 `Input` 在光标位置变化时调。抽到 Window 这一层的原因是「谁在画光标」
  // 与「输入法在哪开候选框」必须是同一个坐标：输入框算完之后往上走一层，
  // 而不是让输入框自己去拿 HWND。
  void setImeCaret(int x, int y, int height);

  // 属性读写（脚本可见）。表在 objects.cpp，语义在这里——与 View 同一分工。
  bool setProperty(const std::string& name, const Value& value);
  Value getProperty(const std::string& name) const;

 private:
  void layoutIfNeeded();

  struct Impl;
  std::unique_ptr<Impl> impl_;
  // 当前鼠标手势的 Shift 状态。见 `gestureShift()`。
  bool gestureShift_ = false;
  ViewPtr content_;
  // 当前的浮层（下拉列表等）。裸指针：见 setOverlay 的注释。
  View* overlay_ = nullptr;
  void* handle_ = nullptr;
  // 光标闪烁定时器的 id（0 = 没开）。见 `updateCaretBlink`。
  unsigned blinkTimer_ = 0;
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
// 同理，取回窗口对象（`win.owner = other` 用）。
std::shared_ptr<Window> unwrapWindow(const Value& value);

// ── 构造控件（`ui.label("hi")` 这一步）──
//
// 返回裸 ViewPtr，包装留给调用方：工厂函数要先把构造参数（文字、id）填进去，
// 再包成脚本对象——先包再写属性会白白多一次 requestLayout。
ViewPtr createView(const std::string& kind);
std::shared_ptr<Window> createWindow();

}  // namespace ui
}  // namespace aipy
