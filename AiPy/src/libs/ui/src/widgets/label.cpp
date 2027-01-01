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

namespace {

// TextView 的排版与绘制统一使用 GenericTypographic 推进量：与
// `advanceTextStyled` / `drawRunStyled` 同源，去掉默认 MeasureString 在
// 文字左右各留的 em/6 空白。省略号也按同一把尺子算，避免「量的时候宽、
// 画的时候也宽」却因为分别测量前缀与省略号而提前截断。
int labelLineWidth(const std::string& line, int pixelSize, bool bold,
                   const std::string& family) {
  if (line.empty()) return 0;
  return native::advanceTextStyled(line, pixelSize, bold, false, false,
                                   family);
}

}  // namespace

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
    widest = std::max(widest, labelLineWidth(line, pixelSize, bold, fontFamily));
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
  int lines = 1;
  {
    std::size_t start = 0;
    for (;;) {
      const std::size_t end = text.find('\n', start);
      const std::string line =
          end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
      textWidth = std::max(textWidth,
                           labelLineWidth(line, pixelSize, bold, fontFamily));
      if (end == std::string::npos) break;
      ++lines;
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
  }

  // ── 垂直居中 ──
  //
  // `text_align` 只管水平方向，纵向没有第二个属性：文字块在内容区里居中。
  //
  // 为什么不是贴顶：同一个库里的 `Button` 把整块 content 交给 `drawText`，而
  // GDI+ 的 line alignment 是居中——两者并排时基线会差半个行高，看起来像
  // 「标签的字偏上」。列表行更明显：行视图被撑到列表的 `row_height` 之后，
  // 贴顶的那行文字顶在行的上沿，下面空出一大截。
  //
  // 多行时居中整块（不是逐行居中）：逐行会让行距变成「撑满内容区」，那与
  // 「一段文字」的观感完全不符。
  const int blockHeight = linePixels * lines;
  int lineTop = box.top;
  if (box.height() > blockHeight) lineTop = box.top + (box.height() - blockHeight) / 2;
  // `text_box` 报的是这一帧文字**真正占据**的那块，脚本据此断言对齐。
  textBox_ = Rect{box.left, lineTop, box.right, lineTop + blockHeight};
  paintedText_.clear();

  std::size_t start = 0;
  for (;;) {
    const std::size_t end = text.find('\n', start);
    std::string line =
        end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    // 超宽截断：列表行、下拉框、面包屑都靠它，硬裁会把半个字切在边上。
    // 按与 drawRunStyled 同源的 tight 推进量计算，宽了才截、不提前省略。
    if (ellipsis) {
      line = ellipsize(line, box.width(), pixelSize, bold, true, fontFamily);
    }
    // 这一帧实际画出去的文本（只读属性 `painted_text` 就是它）。为什么值得
    // 暴露：`ellipsis` 读回来一直是设的那个值，「截了没有」在脚本侧看不出来，
    // 而截断退化成硬裁时画面上只是「右边少半个字」，很难注意到。
    if (!paintedText_.empty()) paintedText_ += "\n";
    paintedText_ += line;
    // 有图标时 box 已经按最宽那行算好宽度，每行都要在**同一段**里对齐，
    // 否则短行会以「自己那么宽」居中，看起来各行起点不齐。
    const int lineWidth = labelLineWidth(line, pixelSize, bold, fontFamily);
    int lineLeft = box.left;
    if (textAlign == 1) {
      lineLeft = box.left + (box.width() - lineWidth) / 2;
    } else if (textAlign == 2) {
      lineLeft = box.right - lineWidth;
    }
    // 布局矩形与原 box 保持同宽（对齐只挪起点）；仅当未开省略号且文字比
    // box 宽时向右放宽，避免 GenericTypographic 把尾字裁掉。
    int drawRight = std::max(box.right, lineLeft);
    if (lineWidth > box.width()) {
      drawRight = std::max(drawRight, lineLeft + lineWidth + pixelSize * 2);
    }
    canvas.drawRunStyled(
        line,
        Rect{lineLeft, lineTop, drawRight, lineTop + linePixels},
        ink, pixelSize, bold, false, fontFamily);
    if (end == std::string::npos) break;
    lineTop += linePixels;
    start = end + 1;
  }
}

Value Label::getProperty(const std::string& name) const {
  // 只读：这一帧真的画出去的文本（已截断）。`ellipsis` 本身读回来永远是
  // 设的那个布尔值，判不出「有没有真的截」。
  if (name == "painted_text") return Value(paintedText_);
  return View::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
