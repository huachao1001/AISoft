// `ChoiceCard`：大块可点的选择卡（标题 + 说明 + 图标 + 选中态）。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── ChoiceCard ──

ChoiceCard::ChoiceCard() {
  backgroundRole = &Theme::pane;
  textRole = &Theme::text;
  cardRadius = 10;
  padX = 16;
  padY = 14;
  cardIconSize = 44;
  cardIconGap = 14;
  fontSize = 14;

  // ── 圆角半径必须同时交给基类 ──
  //
  // 卡片自己画圆角（`cardRadius`），而基类 `View::draw` 在
  // `background != kNoColor || backgroundRole != nullptr` 时**先铺一层底**：
  // 它只看 `borderRadius`，为 0 就 `fillRect`——一个**直角**的白矩形铺满整块。
  // 之后 `drawSelf` 才把圆角的选中/常态底色画上去，于是四个角各留下一个
  // 90° 的白角。
  //
  // 症状是「圆角卡片角落还有直角」。它看起来像圆角算错了，实际是底下多画了
  // 一个方形。所以半径必须同步给基类：默认值一致，改 `card_radius` 时一起改。
  borderRadius = cardRadius;

  // 描边只由 `drawSelf` 画：基类那条描边在 `drawChildren` **之后**运行，
  // 会把选中态那圈强调色盖回灰色。`borderWidth = 0` 关掉它。
  borderRole = nullptr;
  borderWidth = 0;
}

Size ChoiceCard::measureSelf(const Size& available) {
  (void)available;
  const int pixel = scale(fontSize);
  const int iconPixels = scale(cardIconSize);
  const int titleWidth = native::measureText(text, pixel, bold).width;
  const int detailPixels = std::max(1, scale(fontSize - 2));
  const int detailWidth = native::measureText(detail, detailPixels, false).width;
  const int textWidth = std::max(titleWidth, detailWidth);
  const int inner = std::max(iconPixels + scale(cardIconGap) + textWidth, 0);
  return Size{inner + scale(padX) * 2,
              std::max(iconPixels, native::lineHeight(pixel, bold) +
                                       native::lineHeight(detailPixels, false)) +
                  scale(padY) * 2};
}

void ChoiceCard::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int radius = scale(cardRadius);
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int detailPixels = std::max(1, scale(fontSize - 2));

  // ── 底色分三档：选中 / 悬停 / 常态（与 AiUI 的 ChoiceCard 一致）──
  //
  // 悬停单独一档：这个控件整块可点，而「可点」这件事只能靠悬停提示。
  // 早先只有选中与常态两档，鼠标划过去毫无反应，看起来像一块静态面板。
  const Color base = checked ? t.currentBg
                             : (hovered && enabled ? t.rowHover : t.pane);
  canvas.fillRoundRect(all, radius, base);

  // 描边：选中的卡片用强调色**两像素**，常态一像素。
  //
  // 选中态加粗是有意的（AiUI 也是这么做的）：1px 的蓝框在浅蓝底上只比底色
  // 深一点，扫一眼分不出哪张卡被选中；2px 才形成「被框住」的读法。
  const int stroke = checked ? std::max(2, scale(2)) : std::max(1, scale(1));
  canvas.strokeRoundRect(all, radius, stroke,
                         checked ? t.accent : edgeOn(base, 22));

  const int iconPixels = scale(cardIconSize);
  const int left = all.left + scale(padX);
  const int centerY = all.top + all.height() / 2;
  Rect iconBox{left, centerY - iconPixels / 2, left + iconPixels,
               centerY - iconPixels / 2 + iconPixels};
  // ── 没有图标时不占位 ──
  //
  // 早先这里无条件把 `cardIconSize + cardIconGap` 让出去，于是「没有图标的
  // 卡片」文字仍然被推到右半边——看上去像卡片缩进了一大块，而 XML 里根本
  // 没写 icon。AiUI 的算法是 `iconSize + iconGap` 只在有图标时才计入。
  const bool hasIcon = icon != nullptr;
  const int textLeft = hasIcon ? iconBox.right + scale(cardIconGap) : left;
  if (hasIcon) {
    // tint 不能是 `kNoColor`：`Icon::drawInto` 的第一句就是
    // `if ((tint >> 24) == 0) return;`，传透明色等于**一个像素都不画**。
    // 与 `ImageView` 是同一个坑（那边已修），这里跟着用实色。
    icon->drawInto(canvas, iconBox, checked ? t.accent : t.iconMuted);
  }

  const Rect titleArea{textLeft, all.top + scale(padY), all.right - scale(padX),
                       all.top + scale(padY) + native::lineHeight(pixel, bold)};
  canvas.drawText(text, titleArea, t.text, pixel, bold, 0);

  if (!detail.empty()) {
    const Rect detailArea{textLeft, titleArea.bottom, all.right - scale(padX),
                          titleArea.bottom + native::lineHeight(detailPixels, false)};
    canvas.drawText(detail, detailArea, t.textMuted, detailPixels, false, 0);
  }

  // 选中指示：单选画圆点、复选画勾。**垂直居中**（与 AiUI 一致）：
  // 靠上放会在卡片高一块时飘在标题行旁边，与文字块的基线对不上。
  const int mark = std::max(12, scale(18));
  const int markTop = all.top + (all.height() - mark) / 2;
  const Rect markBox{all.right - scale(padX) - mark, markTop,
                     all.right - scale(padX), markTop + mark};
  if (radio) {
    canvas.strokeRoundRect(markBox, mark / 2, std::max(2, scale(2)),
                           checked ? t.accent : edgeOn(t.pane, 24));
    if (checked) {
      const int inset = mark / 4;
      const Rect dot = markBox.inset(inset, inset, inset, inset);
      if (!dot.isEmpty()) canvas.fillRoundRect(dot, dot.height() / 2, t.accent);
    }
  } else {
    // 复选框的圆角逐个与 `OptionView` 的勾选框对齐（4）：同一屏里两个勾选框
    // 圆角不同，看起来像两个不同版本的控件。早先是 3，差一格但肉眼分得出。
    const int boxRadius = scale(4);
    canvas.fillRoundRect(markBox, boxRadius, checked ? t.accent : t.pane);
    if (!checked) {
      canvas.strokeRoundRect(markBox, boxRadius, std::max(1, scale(1)),
                             edgeOn(t.pane, 24));
    } else {
      Path check;
      const int inset = mark / 5;
      const Rect inner = markBox.inset(inset, inset, inset, inset);
      check.moveTo(static_cast<float>(inner.left),
                   inner.top + inner.height() * 0.55f);
      check.lineTo(static_cast<float>(inner.left) + inner.width() * 0.38f,
                   static_cast<float>(inner.bottom));
      check.lineTo(static_cast<float>(inner.right),
                   static_cast<float>(inner.top) + inner.height() * 0.22f);
      canvas.strokePath(check, std::max(1, scale(2)), t.accentInk);
    }
  }
}

bool ChoiceCard::setProperty(const std::string& name, const Value& value) {
  if (name == "detail") {
    detail = value.toString();
    requestLayout();
    return true;
  }
  if (name == "checked") {
    const bool next = value.toBool();
    if (next != checked) {
      checked = next;
      invalidate();
      if (onChange) onChange(Value(checked));
    }
    return true;
  }
  if (name == "radio") {
    radio = value.toBool();
    invalidate();
    return true;
  }
  if (name == "card_radius") {
    cardRadius = std::max(0, static_cast<int>(value.toInt()));
    // 基类那层底色也要跟着圆角，否则改小半径之后直角又露出来。
    borderRadius = cardRadius;
    invalidate();
    return true;
  }
  if (name == "card_icon_size") {
    cardIconSize = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "pad_x") {
    padX = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "pad_y") {
    padY = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value ChoiceCard::getProperty(const std::string& name) const {
  if (name == "detail") return Value(detail);
  if (name == "checked") return Value(checked);
  if (name == "radio") return Value(radio);
  if (name == "card_radius") return Value(static_cast<long long>(cardRadius));
  if (name == "pad_x") return Value(static_cast<long long>(padX));
  if (name == "pad_y") return Value(static_cast<long long>(padY));
  if (name == "card_icon_size") return Value(static_cast<long long>(cardIconSize));
  return View::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
