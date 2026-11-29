// `Label`：纯文本，`\n` 换行，可带图标。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <string>

// 图标不指定尺寸时用的边长。18 与 AiUI 的 `ButtonSpec::iconSize` 相同，
// 语义是**可见墨迹**的边长（后端按墨迹缩放字形）。两个控件共用同一个值：
// 一个带图标的标签与一个带图标的按钮并排时，图标必须一样大。
constexpr int kDefaultIconSize = 18;

namespace aipy {
namespace ui {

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
    const int iconPixels = scale(iconSize > 0 ? iconSize : kDefaultIconSize);
    if (iconPlacement == 0) {
      // 「只画图标」时文字不参与绘制（判据在 `placeIconText`），量宽也必须
      // 一致：否则量出 100、画出来 14，父容器里那块空白没有任何东西占着。
      measuredWidth = iconPixels;
      measuredHeight = iconPixels;
      return Size{measuredWidth, measuredHeight};
    }
    if (iconPlacement == 1 || iconPlacement == 3) {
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
  const Color ink = effectiveForeground();
  // 每帧先清（理由见 Button 里那段）。
  iconBox_ = Rect{};
  textBox_ = Rect{};
  if (text.empty()) {
    // 只有图标：按 `icon_size` 画一个居中的方块。
    if (icon != nullptr) {
      const int iconPixels = scale(iconSize > 0 ? iconSize : kDefaultIconSize);
      canvas.pushClip(content);
      const IconTextLayout layout = placeIconText(
          iconPixels, iconGap, 0, content, 0, textAlign, dpi());
      icon->drawInto(canvas, layout.icon, ink);
      canvas.popClip();
    }
    return;
  }

  const int pixelSize = scale(fontSize);
  const int linePixels = native::lineHeight(pixelSize, bold);

  // 图标与文字当成一个整体排（理由见 `placeIconText` 的注释）。文字框的
  // 宽度按**最长那一行**量出来，多行才不会因为第一行短而整体偏左。
  Rect box = content;
  int textWidth = 0;
  {
    std::size_t start = 0;
    for (;;) {
      const std::size_t end = text.find('\n', start);
      const std::string line =
          end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
      textWidth = std::max(textWidth, native::measureText(line, pixelSize, bold).width);
      if (end == std::string::npos) break;
      start = end + 1;
    }
  }
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : kDefaultIconSize);
    const IconTextLayout layout = placeIconText(iconPixels, iconGap, textWidth, content,
                                                iconPlacement, textAlign, dpi());
    icon->drawInto(canvas, layout.icon, ink);
    iconBox_ = layout.icon;
    textBox_ = layout.text;
    box = layout.text;
    if (box.isEmpty()) return;
  } else if (textAlign != 0) {
    // 没有图标时文字占满内容区，对齐交给 `drawText`——它按整块宽度算，
    // 比我们先量再切更准（多行时每行各自居中）。
    box = content;
    textBox_ = content;
  } else {
    textBox_ = content;
  }

  int lineTop = box.top;
  std::size_t start = 0;
  for (;;) {
    const std::size_t end = text.find('\n', start);
    const std::string line =
        end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    // 有图标时 box 已经按最宽那行算好宽度，每行都要在**同一段**里对齐，
    // 否则短行会以「自己那么宽」居中，看起来各行起点不齐。
    canvas.drawText(line, Rect{box.left, lineTop, box.right, lineTop + linePixels}, ink,
                    pixelSize, bold, textAlign);
    if (end == std::string::npos) break;
    lineTop += linePixels;
    start = end + 1;
  }
}

}  // namespace ui
}  // namespace aipy
