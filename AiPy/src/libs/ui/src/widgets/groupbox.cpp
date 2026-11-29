// `GroupBox`：带标题的框。标题压在边框上，框里的内容自己排。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── GroupBox ──

GroupBox::GroupBox() {
  inset = 12;
  titleHeight = 22;
}

Size GroupBox::measureSelf(const Size& available) {
  const int pad = scale(inset);
  const int headPixels = scale(titleHeight);
  const Size inner{std::max(0, available.width - pad * 2),
                   std::max(0, available.height - headPixels / 2 - pad * 2)};
  int contentWidth = 0;
  int contentHeight = 0;
  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    const Size want = child->measure(inner);
    contentWidth = std::max(contentWidth, want.width);
    contentHeight = std::max(contentHeight, want.height);
  }
  return Size{contentWidth + pad * 2, contentHeight + headPixels / 2 + pad * 2};
}

void GroupBox::layoutChildren(const Rect& content) {
  // 用局部坐标：layoutChildren 收到的是父坐标下的内容区，混用会把内容
  // 整体推偏。
  const Rect all = localRect();
  const int pad = scale(inset);
  const int headPixels = scale(titleHeight);
  // 上边距按半高算：边框线压在标题中线，再留 pad 才是内容起点。
  const Rect inner = all.inset(pad, headPixels / 2 + pad, pad, pad);
  View::layoutChildren(inner);
  (void)content;
}

void GroupBox::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int headPixels = scale(titleHeight);
  const Theme& t = theme();

  // 边框顶边就是标题的中线：文字压在缺口上，必须两者严格同心。
  const int lineY = all.top + headPixels / 2;
  const Rect frame{all.left, lineY, all.right, all.bottom};
  canvas.strokeRoundRect(frame, scale(6), std::max(1, scale(1)),
                         borderColor != kNoColor ? borderColor : t.controlBorder);

  if (title.empty()) return;

  const int pixel = scale(fontSize);
  const int textWidth = native::measureText(title, pixel, bold).width;
  const int textHeight = native::lineHeight(pixel, bold);
  const int padX = scale(6);
  // 以边框线为垂直中心摆放文字；按 all.top 定位会整体偏上半个标题高。
  const int textTop = lineY - textHeight / 2;
  const Rect textRect{all.left + scale(10), textTop,
                      all.left + scale(10) + textWidth, textTop + textHeight};
  // 先铺底色再写字，盖掉边框那一段——否则线从字中间穿过去。
  //
  // ── 这层底色必须自带圆角，不能用 fillRect ──
  //
  // 早先这里是 `fillRect(textRect.inflated(padX, 0))`：一块**直角**矩形。
  // 写着「带圆角的框」而标题那一截底下是方的，用户看到的正是「圆角块角落
  // 还有 90 度直角」——一处直角就足以让整个控件读作方框。
  //
  // 圆角半径取 `frame` 那一圈的最小半径（这里 6），且只在**四角都要圆**的
  // 场合有意义：这块底色贴着顶边线，只有左右两端落在圆角弧上。用与边框
  // 相同的半径，弧线才能严丝合缝地盖住线。
  const int coverRadius = scale(6);
  canvas.fillRoundRect(textRect.inflated(padX, 0), coverRadius,
                       resolvedBackground());
  canvas.drawText(title, textRect, t.textHead, pixel, bold, 0);
}

bool GroupBox::setProperty(const std::string& name, const Value& value) {
  if (name == "title") {
    title = value.toString();
    requestLayout();
    return true;
  }
  if (name == "title_height") {
    titleHeight = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "inset") {
    inset = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value GroupBox::getProperty(const std::string& name) const {
  if (name == "title") return Value(title);
  if (name == "title_height") return Value(static_cast<long long>(titleHeight));
  if (name == "inset") return Value(static_cast<long long>(inset));
  return View::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
