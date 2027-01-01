// 控件实现之间共用的内部工具：不在公共头里，只有本库的 .cpp 用。
//
// ── 为什么要有这个头 ──
//
// 拆成多个编译单元之后，有两件事真的被两个以上控件同时用到：
//
//   placeIconText  Label 与 Button 都画「图标 + 文字」，位置由 iconPlacement 决定
//   ellipsize      ComboBox / Breadcrumb / ListView 都要截断长文本
//
// 复制一份到每个使用者是最坏的选择：改一处忘一处，症状是「同一个图标在标签
// 里对齐、在按钮里偏一像素」，或者同一条长文本在列表里截得刚好、在面包屑里
// 多半个字。
//
// ── 这里只放「真的有两个以上使用者」的 ──
//
// 曾经还放着点事件打包（`pointEvent`）与码点移动（`previousCodepoint`）；
// 拆完一数，前者只有 `core/view.cpp` 用、后者只有 `widgets/input.cpp` 用，
// 于是各自回到唯一使用者的匿名命名空间里。判据是**数调用方**，不是「它
// 看起来像通用工具」——一个只有一个使用者的「共用」函数，只是把一个私有
// 实现挪到了公共位置，代价是多一次跨 obj 调用（本项目关 `/GL`）。
//
// ── 为什么放在这里有代价 ──
//
// 本项目关 `/GL`（见 AGENTS.md 铁律四），跨 `.obj` 调用无法内联。所以这两个
// 都必须是「不是热循环里的」：图标定位每次绘制一次，截断每次绘制一次。两者
// 都不是「每帧上万次」那一档。函数体因此只在 .cpp 里定义（不是 inline），
// 避免每个使用者各生成一份副本。
#ifndef AIPY_UI_SRC_VIEW_KIT_H
#define AIPY_UI_SRC_VIEW_KIT_H

#include "aipy/ui/ui.h"

#include <string>

namespace aipy {
namespace ui {

// 图标 + 文字**作为一个整体**排进 content。返回两者的矩形（空矩形表示不画）。
//
// 参数用裸字段而不是 `const View&`：`scale()` 是 protected 成员，自由函数
// 拿不到它；而 dpi 换算只用 view 的 dpi，所以从调用方传进来更直接。
//
// ── 为什么必须是一个整体 ──
//
// 「图标贴左边、文字在剩余区居中」在控件恰好等于内容宽度时看不出问题，而
// 一旦按钮比内容宽（`width="match"`、或显式给了大宽度），图标贴左、文字居中，
// 中间就凭空多出一大段空白。用户看到的是「图标和文字离得太远」，但改
// `iconGap` 一点用都没有——因为那段空白不是 gap，是居中留下的余量。
//
// AiUI 的 `Button` 也是这么做的：`contentWidth = icon + gap + text`，然后
// 整块按 `alignment` 居中。间距因此恒等于 `iconGap`。
struct IconTextLayout {
  Rect icon;
  Rect text;
};
IconTextLayout placeIconText(int pixelIcon, int gap, int textWidth,
                             const Rect& content, int placement, int align,
                             int dpi);

// 省略号截断：文本比可用宽度长时截到最后一个放得下的码点 + "…"。
//
// 为什么不能靠后端裁：GDI+ 的 `StringTrimmingEllipsisCharacter` 要配合
// 「固定矩形 + 允许裁」才有效果，而那套参数会连「只差一像素」的字也吞掉。
// 这里自己算：宽度可预测，且与对应绘制路径同一把尺子。
//
// tight=true 时用 GenericTypographic 推进量（与 Label 的 drawRunStyled /
// advanceTextStyled 同源）；否则沿用默认 MeasureString（与 drawText 同源）。
// 两把尺子的留白不同，不能混用，否则要么提前省略、要么末尾被裁掉。
std::string ellipsize(const std::string& utf8, int maxWidth, int pixelSize,
                      bool bold, bool tight = false,
                      const std::string& family = std::string());

}  // namespace ui
}  // namespace aipy

#endif  // AIPY_UI_SRC_VIEW_KIT_H
