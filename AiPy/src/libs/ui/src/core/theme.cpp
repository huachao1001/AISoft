// 主题：两套调色板，控件只认「用途名字」。
//
// ── 为什么是一个独立编译单元，而不是塞进 ui.h ──
//
// 头里放 `constexpr Theme` 会让每个使用者各生成一份 100 多字节的常量表
// （本项目关 /GL，跨 obj 无法内联）。而控件读主题是每帧几十次的事——
// 那些读都走 `View::theme()` 返回的引用，底层只有这两个实例。
//
// ── 为什么深色主题不在头里 constexpr ──
//
// 深色的取值是一条「逐字段覆盖」的长列表，写成 lambda 立即调用在头里会让
// 每个包含 ui.h 的编译单元都展开一次。放这里，只有一份。
#include "aipy/ui/ui.h"

namespace aipy {
namespace ui {
namespace {

// 浅色：默认外观。
Theme makeLight() {
  Theme theme;
  // Theme 的字段默认值就是浅色一套，所以这里不必逐项赋值——那正是
  // 「默认外观即浅色」的具体含义，也保证新增字段时浅色不会漏。
  return theme;
}

// 深色：底色压到 #1E1E1E 一族，文字提到 #D4D4D4。
//
// 数值来源与 AiUI 的 kDarkTheme 对齐：两个库的深色外观应当一致，否则
// 同一台机器上的两个应用一深一浅、色温还不一样。
Theme makeDark() {
  Theme theme;
  theme.body = 0xFF1E1E1E;
  theme.tool = 0xFF252526;
  theme.pane = 0xFF252526;

  theme.line = 0xFF3C3C3C;
  theme.lineSoft = 0xFF2D2D2D;
  theme.lineHead = 0xFF3C3C3C;
  theme.headerBg = 0xFF2D2D2D;

  theme.text = 0xFFD4D4D4;
  theme.textHead = 0xFFB0B0B0;
  theme.textMuted = 0xFF9A9A9A;
  theme.textFaint = 0xFF6A6A6A;
  theme.ink = 0xFFE0E0E0;

  theme.link = 0xFF4A9EFF;
  theme.linkHover = 0xFF2A3F5F;
  theme.currentBg = 0xFF2A3F5F;
  theme.selBg = 0xFF2A4A6F;
  theme.rowHover = 0xFF2A2D2E;
  theme.hover = 0xFF2A2D2E;
  theme.activeInk = 0xFF7AB8FF;

  theme.btnHoverBg = 0xFF33383D;
  theme.btnDownBg = 0xFF3F4650;
  theme.btnDisBg = 0xFF2A2A2A;

  theme.tagBg = 0xFF1E3A5F;
  theme.tagInk = 0xFF9CC7FF;

  theme.dialogBg = 0xFF252526;

  theme.inputBg = 0xFF1E1E1E;
  // 深色下同样跟 `accent` 走（见 Theme 里 inputFocus 那段）。这里写的是
  // accent 的深色取值，不是另一支更浅的蓝。
  theme.inputFocus = 0xFF2F6FE8;
  theme.controlBorder = 0xFF4A4D52;

  // 深色下强调色要提亮，否则在 #252526 上几乎看不出饱和。
  theme.accent = 0xFF2F6FE8;
  theme.accentHover = 0xFF3A7DF5;
  theme.accentDown = 0xFF255BC4;
  theme.accentInk = 0xFFFFFFFF;

  theme.titleBg = 0xFF202020;
  theme.titleBgInactive = 0xFF202020;
  theme.titleText = 0xFFD4D4D4;
  theme.titleTextInactive = 0xFF808080;
  theme.titleButtonHover = 0xFF333333;
  theme.titleButtonDown = 0xFF404040;
  // 关闭按钮的红在深色下不变：它是系统约定的颜色，跟主题无关。
  theme.closeHover = 0xFFC42B1C;
  theme.closeDown = 0xFFB02318;
  theme.closeInk = 0xFFFFFFFF;
  theme.titleLine = 0xFF3C3C3C;

  theme.separator = 0xFF6A6A6A;
  theme.currentInk = 0xFFE8E8E8;

  theme.iconMuted = 0xFF8A919E;

  // 滚动条：深色下要暗一档，否则那根浅灰条在 #252526 上像一道白边。
  theme.scrollThumb = 0xFF4A4E55;
  theme.scrollThumbHover = 0xFF63696F;
  return theme;
}

}  // namespace

const Theme& defaultTheme() {
  static const Theme kLight = makeLight();
  return kLight;
}

const Theme* themeByName(const std::string& name) {
  static const Theme kLight = makeLight();
  static const Theme kDark = makeDark();
  if (name == "light") return &kLight;
  if (name == "dark") return &kDark;
  return nullptr;
}

std::vector<std::string> themeNames() { return {"light", "dark"}; }

}  // namespace ui
}  // namespace aipy
