// `Tag`：小号胶囊标签，用来标状态（「就绪」「已同步」）。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── Tag ──

Tag::Tag() {
  backgroundRole = &Theme::tagBg;
  textRole = &Theme::tagInk;
  textAlign = 1;
  fontSize = 12;
  padX = 8;
  tagHeight = 20;
  borderRadius = 4;
}

Size Tag::measureSelf(const Size& available) {
  (void)available;
  const int pixel = scale(fontSize);
  const int textWidth =
      text.empty() ? 0 : native::measureText(text, pixel, bold).width;
  return Size{textWidth + scale(padX) * 2,
              std::max(scale(tagHeight), native::lineHeight(pixel, bold))};
}

void Tag::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int radius = scale(borderRadius);
  const Theme& t = theme();
  const Color fill = background != kNoColor ? background : t.*backgroundRole;
  canvas.fillRoundRect(all, radius, fill);
  if (text.empty()) return;
  const int pixel = scale(fontSize);
  const Color ink = textRole != nullptr ? t.*textRole : foreground;
  canvas.drawText(text, all, ink, pixel, bold, 1);
}

bool Tag::setProperty(const std::string& name, const Value& value) {
  if (name == "pad_x") {
    padX = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "tag_height") {
    tagHeight = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value Tag::getProperty(const std::string& name) const {
  if (name == "pad_x") return Value(static_cast<long long>(padX));
  if (name == "tag_height") return Value(static_cast<long long>(tagHeight));
  return View::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
