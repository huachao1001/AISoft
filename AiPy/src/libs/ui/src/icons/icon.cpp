// 内置图标：系统字形码点 + 手搓矢量几何。
//
// ── 为什么系统按钮的符号要走字体，而不是自己画 ──
//
// 最小化 / 最大化 / 还原 / 关闭，Windows 在标题栏上画了三十年。它们的粗细、
// 长度、位置都有明确规格（例如关闭是 10x10 的两条斜线，笔画 1px 而不是 2px）。
// 手搓矢量在 100% 下看着像，到 150% / 200% 就露馅：命中了系统的按钮尺寸，
// 却画着自家的粗细，一眼能看出「这不是原生窗口」——而这几个按钮恰好是用户
// 对照原生窗口最直接的那一处。
//
// 字体是唯一权威来源：Win10 的 "Segoe MDL2 Assets"、Win11 的
// "Segoe Fluent Icons"。两者码点兼容（Chrome / Edge / VS Code 都靠它画
// 标题栏按钮），所以这里只存码点，字体名由绘制后端挑。
//
// ── 为什么每个字形还配一套手搓几何 ──
//
// 万一系统没装图标字体（精简版 Windows、Linux 上的字体替换），画出来的会
// 是一个方框——那比图标难看得多。所以每个符号都带一份矢量兜底，**保证图标
// 永远画得出来**。`drawGlyph` 返回 bool 就是为了这条：后端说「画不了」，
// 这里换兜底。
//
// 反过来，通用图标（齿轮、放大镜这种）自带系统字形，但缺字体时也只能用
// 手搓几何——两者都在同一张表里，所以「哪个名字有系统字形」只有一处答案。
#include "aipy/ui/ui.h"

#include "icons/icon_internal.h"
#include "platform/native.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cctype>

namespace aipy {
namespace ui {
namespace {

// 24 单位设计网格上的手搓几何。只在「缺图标字体」时使用。角度照着 Windows
// 标题栏的规格：斜线 45°，笔画 1px，关闭占 10x10。
void appendMinimize(Path* path) {
  path->moveTo(7.0f, 12.0f);
  path->lineTo(17.0f, 12.0f);
}

void appendMaximize(Path* path) {
  path->moveTo(7.5f, 7.5f);
  path->lineTo(16.5f, 7.5f);
  path->lineTo(16.5f, 16.5f);
  path->lineTo(7.5f, 16.5f);
  path->close();
}

void appendRestore(Path* path) {
  // 后面一张（露出上、右两条边）+ 前面一张完整框
  path->moveTo(9.0f, 5.5f);
  path->lineTo(18.5f, 5.5f);
  path->lineTo(18.5f, 15.0f);
  path->moveTo(5.5f, 9.0f);
  path->lineTo(15.0f, 9.0f);
  path->lineTo(15.0f, 18.5f);
  path->lineTo(5.5f, 18.5f);
  path->close();
}

void appendClose(Path* path) {
  path->moveTo(7.0f, 7.0f);
  path->lineTo(17.0f, 17.0f);
  path->moveTo(17.0f, 7.0f);
  path->lineTo(7.0f, 17.0f);
}

void appendChevronDown(Path* path) {
  path->moveTo(6.5f, 9.5f);
  path->lineTo(12.0f, 15.0f);
  path->lineTo(17.5f, 9.5f);
}

void appendChevronRight(Path* path) {
  path->moveTo(9.5f, 6.5f);
  path->lineTo(15.0f, 12.0f);
  path->lineTo(9.5f, 17.5f);
}

// 带拐弯的上箭头（「上一级」）。形状是资源管理器的「向上一层」：
// 一根竖杆从底部升到顶部，在顶处向左拐出，箭头头朝左。
//
// ── 为什么不用直的向上箭头 ──
// 直箭头在 18px 下与树里的折叠箭头（chevron）撞车，用户会以为那是「收起」。
// 拐弯的箭头只有「回上一层目录」这一个含义，形状本身就把语义说清了。
//
// 网格 24×24，墨迹横向落在 6..17：竖杆略偏右，给左指的箭头头留出空间，
// 整体重心才在中间。
void appendArrowUp(Path* path) {
  // 竖杆：从底部升到顶部拐点
  path->moveTo(17.0f, 19.5f);
  path->lineTo(17.0f, 5.0f);
  // 顶部向左拐：横杆
  path->lineTo(7.5f, 5.0f);
  // 左指箭头头
  path->moveTo(11.5f, 1.0f);
  path->lineTo(7.5f, 5.0f);
  path->lineTo(11.5f, 9.0f);
}

// 直向左箭头：导航条的「返回」。原版是 `IconId::kArrowBack`（0xE72B），
// 有系统字形时走字体，这份几何只是没装图标字体时的兜底。
void appendArrowBack(Path* path) {
  path->moveTo(20.0f, 12.0f);
  path->lineTo(4.5f, 12.0f);
  path->moveTo(10.5f, 5.5f);
  path->lineTo(4.0f, 12.0f);
  path->lineTo(10.5f, 18.5f);
}

void appendCheck(Path* path) {
  path->moveTo(5.5f, 12.5f);
  path->lineTo(9.5f, 16.5f);
  path->lineTo(18.5f, 7.5f);
}

void appendSearch(Path* path) {
  // 放大镜：圆用四段三次贝塞尔近似（k = 0.5523 * r）
  const float cx = 10.5f, cy = 10.5f, r = 5.0f, k = 2.76f;
  path->moveTo(cx + r, cy);
  path->cubicTo(cx + r, cy + k, cx + k, cy + r, cx, cy + r);
  path->cubicTo(cx - k, cy + r, cx - r, cy + k, cx - r, cy);
  path->cubicTo(cx - r, cy - k, cx - k, cy - r, cx, cy - r);
  path->cubicTo(cx + k, cy - r, cx + r, cy - k, cx + r, cy);
  path->close();
  path->moveTo(14.8f, 14.8f);
  path->lineTo(19.5f, 19.5f);
}

void appendAdd(Path* path) {
  path->moveTo(12.0f, 5.5f);
  path->lineTo(12.0f, 18.5f);
  path->moveTo(5.5f, 12.0f);
  path->lineTo(18.5f, 12.0f);
}

void appendDelete(Path* path) {
  // 垃圾桶：盖 + 桶身
  path->moveTo(6.0f, 8.0f);
  path->lineTo(18.0f, 8.0f);
  path->moveTo(9.5f, 8.0f);
  path->lineTo(9.5f, 5.5f);
  path->lineTo(14.5f, 5.5f);
  path->lineTo(14.5f, 8.0f);
  path->moveTo(7.5f, 8.0f);
  path->lineTo(8.4f, 19.0f);
  path->lineTo(15.6f, 19.0f);
  path->lineTo(16.5f, 8.0f);
}

// ── 看图工具栏那组 ──
//
// 几何在文件后半段（`appendMagnifier` / `appendRotate` / …），直接从 AiUI 的
// `vector_icons.cpp` 搬来。这里不再保留「简化版兜底」——那套形状与原版对不上，
// 而图标字体缺失时它们会被真的画出来，等于把错误形状变成了可见产物。
void appendImage(Path* path) {
  // 相片：方框 + 里面一座山 + 一个小太阳
  path->moveTo(3.5f, 5.0f);
  path->lineTo(20.5f, 5.0f);
  path->lineTo(20.5f, 19.0f);
  path->lineTo(3.5f, 19.0f);
  path->close();
  path->moveTo(3.5f, 15.5f);
  path->lineTo(8.5f, 11.0f);
  path->lineTo(13.0f, 15.5f);
  path->lineTo(15.5f, 13.0f);
  path->lineTo(20.5f, 17.5f);
  path->moveTo(13.5f, 8.5f);
  path->lineTo(16.0f, 8.5f);
}

void appendMore(Path* path) {
  // 三个点：三个极短线段，描边时是一颗圆点
  for (int i = 0; i < 3; ++i) {
    const float x = 6.0f + static_cast<float>(i) * 6.0f;
    path->moveTo(x, 12.0f);
    path->lineTo(x + 0.1f, 12.0f);
  }
}

void appendHome(Path* path) {
  path->moveTo(4.5f, 11.5f);
  path->lineTo(12.0f, 4.5f);
  path->lineTo(19.5f, 11.5f);
  path->moveTo(6.5f, 10.5f);
  path->lineTo(6.5f, 19.0f);
  path->lineTo(17.5f, 19.0f);
  path->lineTo(17.5f, 10.5f);
}

void appendFolder(Path* path) {
  path->moveTo(4.0f, 7.0f);
  path->lineTo(10.0f, 7.0f);
  path->lineTo(12.0f, 9.5f);
  path->lineTo(20.0f, 9.5f);
  path->lineTo(20.0f, 18.0f);
  path->lineTo(4.0f, 18.0f);
  path->close();
}

void appendDocument(Path* path) {
  path->moveTo(6.0f, 4.0f);
  path->lineTo(14.0f, 4.0f);
  path->lineTo(18.0f, 8.0f);
  path->lineTo(18.0f, 20.0f);
  path->lineTo(6.0f, 20.0f);
  path->close();
  path->moveTo(14.0f, 4.0f);
  path->lineTo(14.0f, 8.0f);
  path->lineTo(18.0f, 8.0f);
}

// 「提取」：一个向下的箭头落进托盘——原版 `kExtract` 的语义。
//
// 为什么不是「盒子 + 箭头」那种更花的画法：18px 下三条边以内才认得出，
// 多一笔就糊成一团。这组字形全部按 24 网格设计，实际渲染时按墨迹缩放到
// 目标框（见 `Icon::drawInto`）。
void appendExtract(Path* path) {
  // 箭头：竖线 + 两侧斜边。
  path->moveTo(12.0f, 4.0f);
  path->lineTo(12.0f, 14.0f);
  path->moveTo(8.0f, 10.5f);
  path->lineTo(12.0f, 14.5f);
  path->lineTo(16.0f, 10.5f);
  // 托盘：一条底边 + 两侧短竖线（不闭合，避免与箭头糊在一起）。
  path->moveTo(4.5f, 16.0f);
  path->lineTo(4.5f, 19.5f);
  path->lineTo(19.5f, 19.5f);
  path->lineTo(19.5f, 16.0f);
}

// 「全部解压」：托盘 + 两道箭头——原版 `kExtractAll` 的语义。
//
// 与 `extract` 的差别是箭头的条数：多一条就够表达「全部」。图标不是
// 标语，18px 下能分辨的只有「一个箭头」与「两个箭头」这一级区别。
void appendExtractAll(Path* path) {
  path->moveTo(9.0f, 4.0f);
  path->lineTo(9.0f, 12.0f);
  path->moveTo(6.5f, 9.0f);
  path->lineTo(9.0f, 12.0f);
  path->lineTo(11.5f, 9.0f);
  path->moveTo(15.0f, 4.0f);
  path->lineTo(15.0f, 12.0f);
  path->moveTo(12.5f, 9.0f);
  path->lineTo(15.0f, 12.0f);
  path->lineTo(17.5f, 9.0f);
  path->moveTo(4.5f, 16.0f);
  path->lineTo(4.5f, 19.5f);
  path->lineTo(19.5f, 19.5f);
  path->lineTo(19.5f, 16.0f);
}

void appendSave(Path* path) {
  path->moveTo(5.0f, 5.0f);
  path->lineTo(16.5f, 5.0f);
  path->lineTo(19.0f, 7.5f);
  path->lineTo(19.0f, 19.0f);
  path->lineTo(5.0f, 19.0f);
  path->close();
  path->moveTo(8.5f, 5.0f);
  path->lineTo(8.5f, 10.0f);
  path->lineTo(15.0f, 10.0f);
  path->lineTo(15.0f, 5.0f);
  path->moveTo(8.0f, 13.5f);
  path->lineTo(16.0f, 13.5f);
  path->lineTo(16.0f, 19.0f);
  path->lineTo(8.0f, 19.0f);
  path->close();
}

// 圆弧 → 三次贝塞尔。icon 里三处都要它（放大镜、齿轮、刷新），所以抽出来。
//
// 为什么不做成 Path 的方法：那是「解析 SVG 时的工具」，不是路径本身的能力。
// 放进 Path 会让 `ui.h` 多一个只在内部用的函数，而 Path 的公开面已经够大了。
//
// ── `connect` 决定起点要不要 `moveTo` ──
//
// AiUI 那边圆弧是往**一条**折线里追加点（`Stroke` 收集器），所以「上一段弧的
// 终点 → 这一段弧的起点」之间那条直线是自然连上的。圆角矩形正是靠它：四段
// 90° 弧首尾相接，中间的直边就是两点之间的连线段。
//
// 移植成 `Path` 时每段弧都从 `moveTo` 起笔，直边就全丢了——圆角矩形只剩四个
// 孤立的角弧（实际大小看起来像四个括号、演示看起来像虚框）。所以 `connect`
// 为真时跳过 `moveTo`，让 `cubicTo` 直接从上一个终点连下来。
void arcTo(Path* path, float cx, float cy, float r, float fromRadians,
           float sweepRadians, int steps, bool connect = false) {
  const float step = sweepRadians / static_cast<float>(steps);
  // 每一小段用 tan(step/4) 求控制点长度：这是把圆弧拟合为三次贝塞尔的标准
  // 系数，误差随段数平方下降。8 段之后肉眼不可分辨。
  const float k = (4.0f / 3.0f) * std::tan(step / 4.0f);
  for (int i = 0; i < steps; ++i) {
    const float a0 = fromRadians + step * static_cast<float>(i);
    const float a1 = a0 + step;
    const float c0 = std::cos(a0), s0 = std::sin(a0);
    const float c1 = std::cos(a1), s1 = std::sin(a1);
    if (i == 0 && !connect) {
      path->moveTo(cx + r * c0, cy + r * s0);
    }
    path->cubicTo(cx + r * (c0 - k * s0), cy + r * (s0 + k * c0),
                  cx + r * (c1 + k * s1), cy + r * (s1 - k * c1),
                  cx + r * c1, cy + r * s1);
  }
}

void appendRefresh(Path* path) {
  // 开口圆环（300°）+ 箭头。缺口留给箭头。
  const float cx = 12.0f, cy = 12.0f, r = 7.0f;
  const float start = -1.1f;
  constexpr float kPi = 3.14159265f;
  arcTo(path, cx, cy, r, start, 5.2f, 8);
  // 箭头：缺口起点处的三角
  const float tipX = cx + std::cos(start) * r;
  const float tipY = cy + std::sin(start) * r;
  path->moveTo(tipX - 1.6f, tipY - 3.2f);
  path->lineTo(tipX + 2.4f, tipY + 0.4f);
  path->lineTo(tipX - 3.2f, tipY - 1.6f);
  path->close();
  (void)kPi;
}

// ── 看图工具栏的 9 个图标：几何从 AiUI 的 `vector_icons.cpp` 原样搬来 ──
//
// ── 为什么不是系统字形 ──
// 这些图标在 AiPy 里原本走 Segoe MDL2 的码点，而原版 AiUi 画的是手绘矢量。
// 两者完全不同：放大镜的圆要撑满网格、旋转是「画框 + 左上角一段弧」、
// 适应窗口是四个朝外的 L 形角标。系统字形里没有这几个形状，拿相近的码点
// 顶替就是「看着差不多、细看都不一样」——那正是用户报的「图标不对」。
//
// 所以这 9 个名字**跳过字形**（codepoint 写 0），只画这里的几何。
// 网格 24 单位、线宽 1.5，与 AiUI 一致；缩放由 `Icon::drawVector` 按目标
// 矩形做，线宽不跟着缩——见 `drawVector` 里 `strokeWidth` 的来源。
//
// 圆弧用 `arcTo`（三次贝塞尔拟合），与 AiUI 的 24 段折线等价到看不出差别。
void appendStrokeArc(Path* path, float cu, float cv, float r, float a0,
                     float a1, int steps) {
  arcTo(path, cu, cv, r, a0, a1 - a0, steps);
}

// 放大镜：圆 + 手柄；plus 决定镜内是加号还是减号。
void appendMagnifier(Path* path, bool plus) {
  const float kPi = 3.14159265f;
  // 圆与手柄一起撑满网格：画小了整排看过去会一块一块地瘪下去
  const float cu = 9.9f, cv = 9.9f, r = 8.3f;
  appendStrokeArc(path, cu, cv, r, 0.0f, 2.0f * kPi, 24);
  // 手柄从圆周右下切点向外
  const float k = r * 0.7071f;
  path->moveTo(cu + k, cv + k);
  path->lineTo(22.2f, 22.2f);
  path->moveTo(cu - 4.4f, cv);
  path->lineTo(cu + 4.4f, cv);
  if (plus) {
    path->moveTo(cu, cv - 4.4f);
    path->lineTo(cu, cv + 4.4f);
  }
}

void appendZoomInIcon(Path* path) { appendMagnifier(path, true); }
void appendZoomOutIcon(Path* path) { appendMagnifier(path, false); }


// 圆角矩形整圈：四段 90° 弧首尾相接——中间的直边靠相邻端点连成的线段。
//
// 最后一段要带回第一段的起点才闭合，否则右下角到起点之间会缺一条边。
void appendRoundRect(Path* path, float l, float t, float rt, float b, float r) {
  const float kPi = 3.14159265f;
  arcTo(path, l + r, t + r, r, kPi, kPi * 0.5f, 4);              // 左上
  arcTo(path, rt - r, t + r, r, kPi * 1.5f, kPi * 0.5f, 4, true);  // 右上
  arcTo(path, rt - r, b - r, r, 0.0f, kPi * 0.5f, 4, true);        // 右下
  arcTo(path, l + r, b - r, r, kPi * 0.5f, kPi * 0.5f, 4, true);   // 左下
  arcTo(path, l + r, t + r, r, kPi, kPi * 0.5f, 4, true);          // 收口
}

// 旋转：圆角画框 + 左上角一小段带弧度的箭头。
//
// 弧不绕整圈：绕圈会把画框整个罩住，两者抢同一块地方，缩到 19px 就糊成
// 一团。只在框的左上角留一小段弧和箭头，指向转向即可。
// 左旋是同一份几何的镜像（由调用方翻转 x）。
void appendRotate(Path* path) {
  const float kPi = 3.14159265f;
  // 画框偏右下：左上那块要让给弧
  appendRoundRect(path, 5.8f, 7.8f, 22.0f, 22.2f, 3.0f);

  // 弧：圆心在框的左上角内侧，半径比框的半宽还大，整段绕在框外。
  // 必须独立起笔（`connect = false`），否则会从画框的终点连一条线过来。
  const float cu = 7.0f, cv = 7.7f, ar = 5.4f;
  const float aStart = kPi * 0.92f;
  const float aEnd = kPi * 1.70f;
  arcTo(path, cu, cv, ar, aStart, aEnd - aStart, 8);

  // 箭头落在弧终点，两翼沿切线张开，指右下方（顺时针＝右旋）
  const float tangent = aEnd + kPi * 0.5f;
  const float tu = cu + std::cos(aEnd) * ar;
  const float tv = cv + std::sin(aEnd) * ar;
  const float kBarb = 3.8f;
  const float kSpread = 0.68f;
  const float b1u = tu - std::cos(tangent - kSpread) * kBarb;
  const float b1v = tv - std::sin(tangent - kSpread) * kBarb;
  const float b2u = tu - std::cos(tangent + kSpread) * kBarb;
  const float b2v = tv - std::sin(tangent + kSpread) * kBarb;
  path->moveTo(b1u, b1v);
  path->lineTo(tu, tv);
  path->lineTo(b2u, b2v);
}

// 适应窗口：四角各一个朝外的 L 形箭头 + 一段斜杆
void appendFitWindow(Path* path) {

  const float kArm = 4.6f;    // 两翼长度
  const float kShaft = 6.2f;  // 斜杆末端
  const float cu[4] = {3.0f, 21.0f, 3.0f, 21.0f};
  const float cv[4] = {3.0f, 3.0f, 21.0f, 21.0f};
  const float dx[4] = {1.0f, -1.0f, 1.0f, -1.0f};
  const float dy[4] = {1.0f, 1.0f, -1.0f, -1.0f};
  for (int i = 0; i < 4; ++i) {
    const float x = cu[i], y = cv[i], sx = dx[i], sy = dy[i];
    // L 形翅膀贴着角的两条边
    path->moveTo(x, y);
    path->lineTo(x + sx * kArm, y);
    path->moveTo(x, y);
    path->lineTo(x, y + sy * kArm);
    // 斜杆从角内侧指向外
    path->moveTo(x + sx * 1.1f, y + sy * 1.1f);
    path->lineTo(x + sx * kShaft, y + sy * kShaft);
  }
}

// 实际大小：方框 + 两条竖线夹着比例点，读作 1:1
void appendZoomActual(Path* path) {
  const float kPi = 3.14159265f;
  appendRoundRect(path, 1.4f, 1.4f, 22.6f, 22.6f, 4.2f);
  // 两条竖线按框宽的 28% 与 72% 处
  path->moveTo(7.3f, 7.1f);
  path->lineTo(7.3f, 16.0f);
  path->moveTo(16.7f, 7.1f);
  path->lineTo(16.7f, 16.0f);
  // 比例点：小圆用两段半弧
  arcTo(path, 12.0f, 9.2f, 1.05f, 0.0f, kPi * 2.0f, 8);
  arcTo(path, 12.0f, 13.9f, 1.05f, 0.0f, kPi * 2.0f, 8);
}

// 演示：屏幕 + 播放三角 + 支脚
void appendPresent(Path* path) {
  appendRoundRect(path, 2.0f, 2.8f, 22.0f, 18.2f, 2.8f);
  // 播放三角也用描边：整排都是细线，一块实心会很扎眼
  path->moveTo(9.6f, 6.6f);
  path->lineTo(15.6f, 10.5f);
  path->lineTo(9.6f, 14.4f);
  path->lineTo(9.6f, 6.6f);
  // 支脚
  path->moveTo(8.6f, 18.2f);
  path->lineTo(6.8f, 22.4f);
  path->moveTo(15.4f, 18.2f);
  path->lineTo(17.2f, 22.4f);
}

// 另存为：软盘轮廓。右上角切一刀是软盘的辨识特征
void appendSaveAsDisk(Path* path) {
  path->moveTo(2.6f, 21.4f);
  path->lineTo(2.6f, 2.6f);
  path->lineTo(3.4f, 1.8f);
  path->lineTo(18.6f, 1.8f);
  path->lineTo(22.2f, 4.2f);
  path->lineTo(22.2f, 21.4f);
  path->lineTo(2.6f, 21.4f);
  // 上部滑盖
  path->moveTo(7.6f, 1.8f);
  path->lineTo(7.6f, 7.6f);
  path->lineTo(16.6f, 7.6f);
  path->lineTo(16.6f, 1.8f);
  // 下部标签
  path->moveTo(6.2f, 12.4f);
  path->lineTo(6.2f, 21.4f);
  path->lineTo(18.6f, 21.4f);
  path->lineTo(18.6f, 12.4f);
}

// 编辑：铅笔。斜置 45°，笔杆与笔尖共线，笔头留一道斜切口区分「削尖」
void appendPencil(Path* path) {
  const float kTipU = 3.4f, kTipV = 20.6f;
  const float kEndU = 20.6f, kEndV = 3.4f;
  const float kW = 2.6f;
  const float kNeck = 0.34f;

  const float nu = -(kEndV - kTipV);
  const float nv = (kEndU - kTipU);
  const float len = std::sqrt(nu * nu + nv * nv);
  const float ux = nu / len * kW, uy = nv / len * kW;

  const float bodyU = kTipU + (kEndU - kTipU) * kNeck;
  const float bodyV = kTipV + (kEndV - kTipV) * kNeck;

  // 笔身：两条平行边 + 顶部斜切
  path->moveTo(bodyU + ux, bodyV + uy);
  path->lineTo(kEndU + ux, kEndV + uy);
  path->lineTo(kEndU - ux, kEndV - uy);
  path->lineTo(bodyU - ux, bodyV - uy);
  // 笔尖：从收窄点到尖端
  path->moveTo(bodyU + ux, bodyV + uy);
  path->lineTo(kTipU, kTipV);
  path->lineTo(bodyU - ux, bodyV - uy);
  // 笔尖与笔身的分界线
  path->moveTo(bodyU + ux, bodyV + uy);
  path->lineTo(bodyU - ux, bodyV - uy);
}

void appendGear(Path* path) {
  // 八齿齿轮：外轮廓走「内半径-外半径-内半径」，中心孔用同向子路径
  // （后端按奇偶规则挖空，所以孔必须与外壳同向）。
  const float cx = 12.0f, cy = 12.0f;
  const float outer = 9.0f, inner = 6.8f;
  for (int i = 0; i < 8; ++i) {
    const float a0 = (3.14159265f * 2.0f * static_cast<float>(i)) / 8.0f;
    const float a1 = (3.14159265f * 2.0f * static_cast<float>(i + 1)) / 8.0f;
    const float am = (a0 + a1) * 0.5f;
    if (i == 0) {
      path->moveTo(cx + std::cos(a0) * inner, cy + std::sin(a0) * inner);
    } else {
      path->lineTo(cx + std::cos(a0) * inner, cy + std::sin(a0) * inner);
    }
    path->lineTo(cx + std::cos(am) * outer, cy + std::sin(am) * outer);
    path->lineTo(cx + std::cos(a1) * inner, cy + std::sin(a1) * inner);
  }
  path->close();
  // 中心孔
  arcTo(path, cx, cy, 3.0f, 0.0f, 6.2831853f, 6);
  path->close();
}

// 一个符号的两副面孔：系统字体里的码点 + 缺字体时的手搓几何。
//
// 码点为 0 表示「没有系统字形，只有矢量」。`fill` 表示手搓几何是填充还是
// 描边（齿轮是填充，其余是描边）。
struct Symbol {
  const char* name;
  int codepoint;
  void (*fallback)(Path*);
  bool fill;
};

// Segoe MDL2 Assets / Segoe Fluent Icons 码点。两者同值，所以不区分版本。
//
// 为什么不用 Unicode 的 ╳ / ▢：那些字符属于正文字体，大小与基线会随字体
// 替换变形，不能当图标用。图标字体是专门为此设计的。
const Symbol kSymbols[] = {
    {"minimize", 0xE921, &appendMinimize, false},
    {"maximize", 0xE922, &appendMaximize, false},
    {"restore", 0xE923, &appendRestore, false},
    {"close", 0xE8BB, &appendClose, false},
    {"chevron-down", 0xE70D, &appendChevronDown, false},
    {"chevron-right", 0xE76C, &appendChevronRight, false},
    // 左向箭头：侧栏展开态。MDL2 的 ChevronLeft 是右向的镜像。
    {"chevron-left", 0xE76B, &appendChevronRight, false},
    // 「上一级」：**码点写 0，走内置几何**。
    //
    // ── 为什么不借系统字形 ──
    // 树里的折叠箭头用的是 `chevron-*`，而 `E74A`（直向上箭头）会与它撞车。
    // 这个形状（拐弯的向上箭头）本身就在表达「退回到上一层」。
    //
    // 注意：导航条上的**返回按钮**用的是 `arrow-back`（直向左箭头），与这个
    // 不同——原版 `BreadcrumbBar` 画的是 `IconId::kArrowBack`。两者是两件事：
    // 一个在工具栏语境里表示「上一层」，一个在导航条里表示「后退」。
    {"arrow-up", 0, &appendArrowUp, false},
    // 直向左箭头：原版 `kArrowBack = 0xE72B`，导航条的返回按钮用它。
    {"arrow-back", 0xE72B, &appendArrowBack, false},
    {"search", 0xE721, &appendSearch, false},
    {"settings", 0xE713, &appendGear, true},
    {"gear", 0xE713, &appendGear, true},
    {"add", 0xE710, &appendAdd, false},
    {"delete", 0xE74D, &appendDelete, false},
    {"check", 0xE73E, &appendCheck, false},
    {"refresh", 0xE72C, &appendRefresh, false},
    {"home", 0xE80F, &appendHome, false},
    {"folder", 0xE8B7, &appendFolder, false},
    // `folder-outline`：与 `folder` 同一套几何，但**永远走字形**。
    //
    // ── 为什么需要第二个名字 ──
    // `folder` 会优先问 shell 要那个多色黄色文件夹（列表行里就该是它：
    // 用户一眼认出「这是文件夹」靠的正是那个颜色）。但首页那个 96×96 的
    // 大图标必须用字形——位图放大会糊，而且要能按主题着色（位图着不了）。
    // 一个名字没法同时满足两处，所以分成两个。
    {"folder-outline", 0xE8B7, &appendFolder, false},
    {"document", 0xE8A5, &appendDocument, false},
    {"save", 0xE74E, &appendSave, false},
    // ── 看图工具栏的 9 个：只走内置几何，不问系统字形 ──
    //
    // 码点写 0 是刻意的。原版（AiUI）画的是手绘矢量，而这些形状在 Segoe
    // MDL2 里没有对应码点——拿相近的顶替就是「看着差不多、细看都不一样」，
    // 那正是「图标不对」的来源。几何见上面 append* 那一组，与
    // `AiUI/src/vector_icons.cpp` 逐行一致。
    {"save-as", 0, &appendSaveAsDisk, false},
    {"zoom-in", 0, &appendZoomInIcon, false},
    {"zoom-out", 0, &appendZoomOutIcon, false},
    {"zoom-actual", 0, &appendZoomActual, false},
    {"fit-window", 0, &appendFitWindow, false},
    {"rotate-right", 0, &appendRotate, false},
    {"fullscreen", 0, &appendPresent, false},
    {"image", 0xEB9F, &appendImage, false},
    {"edit", 0, &appendPencil, false},
    // 「提取」与「全部解压」的码点**必须与原版 `AiUI::IconId` 一致**，
    // 否则同一套按钮在两边长得不一样，而按钮文字是对的、只有图形不同
    // ——那种差异最难被描述成一句话。
    //
    //   kExtract     → 0xE8DE
    //   kExtractAll  → 0xE896
    //
    // 早先这两个值写反了（extract 用 0xE896、extract-all 用 0xE8B5），
    // 于是「提取选中」显示成原版「全部解压」的图形，「全部解压」显示的是
    // 一个不相干的字形。`fill=false` 只影响无语体时的兜底路径，有系统
    // 字形时那套几何根本不会被画。
    {"extract", 0xE8DE, &appendExtract, false},
    {"extract-all", 0xE896, &appendExtractAll, false},
    {"more", 0xE712, &appendMore, false},
};

const Symbol* symbolNamed(const std::string& name) {
  for (const Symbol& symbol : kSymbols) {
    if (name == symbol.name) return &symbol;
  }
  return nullptr;
}

std::string joinNames(const std::vector<std::string>& names) {
  std::string out;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i != 0) out += ", ";
    out += names[i];
  }
  return out;
}

// 认得的图片后缀。判断只看后缀、不看内容：`assets/` 里放一个 `nn` 文件时，
// 「没后缀」比「猜它是图片」安全——后者会把二进制喂给 XML 解析器。
bool endsWithIgnoreCase(const std::string& text, const char* suffix) {
  const std::size_t length = std::strlen(suffix);
  if (text.size() < length) return false;
  const std::size_t start = text.size() - length;
  for (std::size_t i = 0; i < length; ++i) {
    const char left = static_cast<char>(
        std::tolower(static_cast<unsigned char>(text[start + i])));
    if (left != suffix[i]) return false;
  }
  return true;
}

bool hasImageSuffix(const std::string& name) {
  return endsWithIgnoreCase(name, ".png") || endsWithIgnoreCase(name, ".jpg") ||
         endsWithIgnoreCase(name, ".jpeg") || endsWithIgnoreCase(name, ".bmp") ||
         endsWithIgnoreCase(name, ".ico") || endsWithIgnoreCase(name, ".gif") ||
         endsWithIgnoreCase(name, ".svg");
}

}  // namespace

std::vector<std::string> iconNames() {
  std::vector<std::string> names;
  for (const Symbol& symbol : kSymbols) names.push_back(symbol.name);
  return names;
}

const char* iconSourceName(Icon::Source source) {
  switch (source) {
    case Icon::Source::kGlyph: return "glyph";
    case Icon::Source::kBitmap: return "bitmap";
    case Icon::Source::kVector: return "vector";
  }
  return "glyph";
}

Icon::Icon() = default;
Icon::~Icon() = default;

const char* Icon::sourceName() const { return iconSourceName(source_); }

bool Icon::transparent() const {
  if (source_ != Source::kBitmap || !image_) return false;
  return native::imageHasTransparency(image_.get());
}

// 读一个像素的颜色。非位图、越界、或平台层读不出来时返回 kNoColor。
//
// ── 为什么暴露像素 ──
//
// 红蓝互换那类缺陷**骗得过所有状态位**：`source` 是 bitmap、`transparent`
// 为真、尺寸也对，只有颜色错。而那正是用户唯一会看见的东西。脚本层没有
// 截图能力，所以「一个指定颜色的像素读回来还是那个颜色」是唯一能钉住它的
// 判据。
bool Icon::pixel(int x, int y, std::uint32_t* color) const {
  if (color == nullptr) return false;
  if (source_ != Source::kBitmap || !image_) return false;
  return native::imagePixel(image_.get(), x, y, color);
}

bool Icon::pixels(int x, int y, int width, int height,
                  std::vector<std::uint32_t>* out) const {
  if (out == nullptr) return false;
  out->clear();
  if (source_ != Source::kBitmap || !image_) return false;
  return native::imagePixels(image_.get(), x, y, width, height, out);
}

// ── 造型 ──

IconPtr Icon::builtin(const std::string& name) {
  const Symbol* symbol = symbolNamed(name);
  if (symbol == nullptr) return IconPtr();

  std::shared_ptr<Icon> icon(new Icon());
  icon->name_ = name;

  // 先把兜底几何装好（每个符号都有），再决定主形态。
  if (symbol->fallback != nullptr) {
    Path fallback;
    symbol->fallback(&fallback);
    if (!fallback.empty()) {
      icon->fallback_.push_back(std::move(fallback));
      icon->fallbackStroke_ = !symbol->fill;
    }
  }

  if (symbol->codepoint != 0) {
    // 有系统字形：主形态是字体，兜底只是保险。
    icon->source_ = Source::kGlyph;
    icon->codepoint_ = symbol->codepoint;
    icon->gridWidth_ = 24.0f;
    icon->gridHeight_ = 24.0f;
    // 字形是字体里的一格，内在尺寸没有意义；给一个常规值让布局有东西可算。
    icon->intrinsic_ = Size{16, 16};
  } else {
    // 只有矢量：把兜底几何转正。
    icon->source_ = Source::kVector;
    icon->paths_ = std::move(icon->fallback_);
    icon->stroke_ = icon->fallbackStroke_;
    icon->fill_ = !icon->fallbackStroke_;
    icon->fallback_.clear();
    icon->gridWidth_ = 24.0f;
    icon->gridHeight_ = 24.0f;
    icon->intrinsic_ = Size{24, 24};
  }
  return icon;
}

// 从资源造（PNG / SVG）。实现在 `icon_resource.cpp`——它依赖 bytecode 与
// 平台解码，与「内置几何」是两种完全不同的失败模式（一个是名字拼错，
// 一个是资源没打进产物），所以分成两个编译单元。
IconPtr Icon::fromResource(const std::string& name, std::string* error) {
  return loadIconResource(name, error);
}

// 按名字造：有后缀的走资源解码，没有的走内置。
//
// 判据是**后缀**而不是「先查内置再查资源」：`ui.icon("close")` 与
// `ui.icon("close.png")` 必须是两个明确的意图——前者是系统符号，后者是
// 用户自己提供的图。先查内置会让「assets/ 里有个 close.png 却没生效」这种
// 情况无声发生。
//
// ── 三个「外壳图标」优先问系统 ──
//
// `folder` / `document` / `file:<ext>` 走 shell 的关联图标（资源管理器里那个
// 黄色文件夹）。它们是**多色**的，图标字体做不出来；而用户一眼认出「这是
// 文件夹」靠的正是那个形状与颜色。取不到时（精简系统、shell 没初始化）
// 自动退回单色字形——所以 `ui.icon("folder")` 在任何机器上都有东西可画。
//
// ── `file:` 前缀必须排在图片后缀判定之前 ──
//
// `file:` 后面跟的是**扩展名**，而扩展名常常本身就是一个图片后缀：
// `ui.icon("file:.svg")` / `file:.png` / `file:.ico` / `file:.jpg`。
// 早先这里先问 `hasImageSuffix(name)`，于是 `file:.svg` 被当成「资源名
// 是 file:.svg 的一张图」，`loadIconResource` 去产物资源表里找不到、抛
// 「产物里没有资源 'file:.svg'」。
//
// 症状是用户报的「压缩包里那个 .svg 条目整行是透明的、完全看不到」：
// 异常发生在列表 `bind_view` 写第一项之前，整行一个字都没画出来。而状态栏
// 的「1 个对象」是对的——统计与绘制读的不是同一步，所以看起来像「有个
// 看不见的条目」。
//
// `file:` 是一个**明确的前缀意图**，它的语义与「用户自己提供的图片资源」
// 没有任何交集，所以它必须先被认走。
IconPtr Icon::create(const std::string& name, std::string* error) {
  const bool shellKind = name == "folder" || name == "document" ||
                         (name.size() > 5 && name.compare(0, 5, "file:") == 0);
  if (!shellKind && hasImageSuffix(name)) return loadIconResource(name, error);

  if (shellKind) {
    const std::string kind = name == "document" ? "file" : name;
    // ── 为什么请求 256 而不是 32 ──
    //
    // 同一个图标会出现在 18px 的行里，也会出现在 96px 的首页上。取 32 再
    // 放大到 96，画面上是一团糊；取 256 再缩到两处使用，两处都清楚。
    //
    // 「取大的、缩小」是唯一正确方向：缩小有信息损失但每个像素都有依据，
    // 放大是凭空猜。这条与 `loadShellIcon` 里走 jumbo 图像列表是同一件事
    // 的两端。
    if (IconPtr shell = Icon::fromImage(native::loadShellIcon(kind, 256))) {
      shell->name_ = name;
      return shell;
    }
  }

  IconPtr icon = builtin(name);
  if (!icon) {
    *error = "不认识的图标 '" + name + "'（内置的：" + joinNames(iconNames()) +
             "；图片请带后缀，如 logo.png）";
  }
  return icon;
}

// ── 画 ──

Rect Icon::squareIn(const Rect& area) const {
  const int side = std::min(area.width(), area.height());
  if (side <= 0) return Rect{};
  return Rect{area.left + (area.width() - side) / 2,
              area.top + (area.height() - side) / 2,
              area.left + (area.width() - side) / 2 + side,
              area.top + (area.height() - side) / 2 + side};
}

void Icon::drawVector(Canvas& canvas, const Rect& area, Color tint,
                      const std::vector<Path>& paths, bool stroke,
                      bool fill) const {
  const Rect square = squareIn(area);
  if (square.isEmpty()) return;
  const int side = square.width();
  // 设计网格 → 目标边长。取两条边里较大的那个当基准：宽扁的图形缩到正方形
  // 里会按宽算，这样它不会溢出（留白在上下）。
  const float basis = std::max(gridWidth_, gridHeight_);
  if (basis <= 0.0f) return;
  const float factor = static_cast<float>(side) / basis;
  // ── 线宽按网格等比缩放，不按尺寸分档 ──
  //
  // 原版是 `kStroke * g.k`，即 1.5 个网格单位换算成设备像素：24 网格画到
  // 28px 时是 1.75px，落在一行像素上就成了「一条深线 + 两侧抗锯齿灰」。
  //
  // 早先这里分档（<=20 给 1、<=40 给 2），28px 直接取 2——整数线宽会整条
  // 盖满两行像素、没有灰边，所以同一排图标看着比原版粗一档、黑一档。
  // 实测深色像素占比 0.0451（原版 0.0279）、最暗值 32（原版 68）。
  const float strokeWidth = 1.5f * factor;

  // 网格比目标小/宽时居中：把设计坐标系的原点对到正方形中心。
  const float offsetX =
      static_cast<float>(square.left) +
      (static_cast<float>(side) - gridWidth_ * factor) * 0.5f;
  const float offsetY =
      static_cast<float>(square.top) +
      (static_cast<float>(side) - gridHeight_ * factor) * 0.5f;

  for (const Path& path : paths) {
    const Path scaled = path.scaled(factor, offsetX, offsetY);
    if (fill) canvas.fillPath(scaled, tint);
    if (stroke) canvas.strokePathF(scaled, strokeWidth, tint);
  }
}

// 从几何直接造。SVG 解析与测试走这里。
IconPtr Icon::fromVector(std::vector<Path> paths, float gridWidth,
                         float gridHeight, bool stroke, bool fill,
                         std::vector<Path> fillPaths) {
  if (paths.empty()) return IconPtr();
  std::shared_ptr<Icon> icon(new Icon());
  icon->source_ = Source::kVector;
  icon->paths_ = std::move(paths);
  icon->fillPaths_ = std::move(fillPaths);
  icon->stroke_ = stroke;
  icon->fill_ = fill || !stroke;
  icon->gridWidth_ = gridWidth > 0.0f ? gridWidth : 24.0f;
  icon->gridHeight_ = gridHeight > 0.0f ? gridHeight : 24.0f;
  icon->intrinsic_ = Size{static_cast<int>(icon->gridWidth_ + 0.999f),
                          static_cast<int>(icon->gridHeight_ + 0.999f)};
  return icon;
}

// 从解码好的位图造。
IconPtr Icon::fromImage(std::shared_ptr<Image> image) {  if (!image) return IconPtr();
  std::shared_ptr<Icon> icon(new Icon());
  icon->source_ = Source::kBitmap;
  icon->intrinsic_ = native::imageSize(image.get());
  icon->image_ = std::move(image);
  return icon;
}

void Icon::drawRotated(Canvas& canvas, const Rect& area, int quarterTurns,
                       bool nearest) const {
  if (area.isEmpty()) return;
  // 只有位图谈得上「看像素格」与「把照片转过来」。矢量与字形本来就是正的，
  // 转 90° 只会在屏幕上竖着写字。
  if (source_ != Source::kBitmap || !image_) {
    drawInto(canvas, area, 0xFF000000);
    return;
  }
  canvas.drawImageRotated(*image_, area, quarterTurns, nearest);
}

// 解码一段图片字节。`native::loadImage` 只有平台层能调（`Image` 是不完整
// 类型），这里转一手是为了让 `ui.picture` 与上层脚本不必碰平台头。
std::shared_ptr<Image> decodeImage(const void* bytes, std::size_t size, int maxEdge) {
  return native::loadImage(bytes, size, maxEdge);
}

void Icon::drawInto(Canvas& canvas, const Rect& area, Color tint) const {
  if (area.isEmpty() || (tint >> 24) == 0) return;

  switch (source_) {
    case Source::kBitmap: {
      if (!image_) return;
      // 位图按内在比例缩放进 area 并居中（与矢量同一条规则：不拉成椭圆）。
      const Size size = intrinsic_;
      if (size.width <= 0 || size.height <= 0) {
        canvas.drawImage(*image_, area);
        return;
      }
      const float scaleX =
          static_cast<float>(area.width()) / static_cast<float>(size.width);
      const float scaleY =
          static_cast<float>(area.height()) / static_cast<float>(size.height);
      const float fit = std::min(scaleX, scaleY);
      const int width = std::max(1, static_cast<int>(size.width * fit));
      const int height = std::max(1, static_cast<int>(size.height * fit));
      const Rect box{area.left + (area.width() - width) / 2,
                     area.top + (area.height() - height) / 2,
                     area.left + (area.width() - width) / 2 + width,
                     area.top + (area.height() - height) / 2 + height};
      canvas.drawImage(*image_, box);
      return;
    }

    case Source::kVector:
      if (!fillPaths_.empty()) {
        drawVector(canvas, area, tint, fillPaths_, false, true);
      }
      drawVector(canvas, area, tint, paths_, stroke_, fill_);
      return;

    case Source::kGlyph: {
      // ── 字号由后端按**墨迹**决定，这里只给框 ──
      //
      // 后端（`native_gdiplus.cpp::drawGlyph`）量出这个字形的墨迹占字号多大
      // 比例，再把字号放大到「墨迹刚好填满框」。
      //
      // 早先这里传 `框 × 0.72`，而 `DrawString` 又居中的是「字号的方格」——
      // 两层留白叠起来，同一个 `icon_size` 下减号会缩成一条短线、齿轮却顶满，
      // 「图标大小不一致」就是这两条。
      if (canvas.drawGlyph(codepoint_, area, tint)) return;
      // 系统缺图标字体：退回手搓矢量。没有兜底就什么都不画（而不是画方框）。
      if (!fallback_.empty()) {
        drawVector(canvas, area, tint, fallback_, fallbackStroke_,
                   !fallbackStroke_);
      }
      return;
    }
  }
}

void* Icon::platformHandle() const {
  if (source_ == Source::kBitmap && image_) return native::platformIcon(*image_);
  // 字形与矢量也能当窗口图标：先渲成一张位图。为什么值得做——任务栏图标
  // 用 ui.icon("close") 这种写法没有意义，但 ui.icon("logo.svg") 有，
  // 而 SVG 没有平台句柄。退而求其次的做法是让用户自己准备 PNG；这里选
  // 「渲一张」，因为矢量图标的作者本来就不该再导一份位图。
  return native::rasterizeIcon(*this);
}

}  // namespace ui
}  // namespace aipy
