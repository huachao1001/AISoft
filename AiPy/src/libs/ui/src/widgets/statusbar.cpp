// `StatusBar`：底部一条状态栏。
//
// 两种形态：**容器**（子视图线性排）与**字段**（自绘路径 + 胶囊 + 右侧统计）。
// 后者照搬原版 `AiUI/src/widgets/status_bar.cpp` 的排版规则，因为那几条规则
// 正是「一屏里信息多而不乱」的全部来源：
//
//   胶囊先量宽 → 路径只拿剩下的 → 路径从**左侧**裁
//
// 裁左边是刻意的：路径的尾部是文件名，那才是用户辨认「这是哪张图」的依据。
#include "aipy/ui/ui.h"

#include "platform/native.h"

#include <algorithm>
#include <vector>

namespace aipy {
namespace ui {

// ── StatusBar ──

StatusBar::StatusBar() {
  orientation = Orientation::kHorizontal;
  crossAlign = Align::kCenter;
  // 底色取 `tool` 而不是 `pane`：原版 `StatusBar::backgroundColor()` 就是
  // `theme().tool`。浅色主题下那是 #F7F8FA，与工具栏同一条浅灰——底部那条
  // 因此看起来像「窗体的底边」，而不是又一块白面板。
  backgroundRole = &Theme::tool;
  paddingTop = paddingBottom = 6;
  fontSize = 12;
  // 字段形态自带 padX（原版 `StatusStyle::padX = 16`）。容器的 padding 要让开，
  // 否则两边各留一次，最左边的路径会离窗口边 28px。
  paddingLeft = paddingRight = 0;
}

bool StatusBar::hasFields() const {
  return fieldsMode_ || !left.empty() || !tag.empty() || !badges.empty() ||
         !right.empty();
}

void StatusBar::hideChildren() {
  for (const ViewPtr& child : children_) {
    if (child) child->visible = false;
  }
}

void StatusBar::layoutChildren(const Rect& content) {
  if (hasFields()) {
    // 字段形态：子视图全部让开（它们还可能在，只是不占位）。
    hideChildren();
    return;
  }
  GroupView::layoutChildren(content);
}

void StatusBar::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  // 顶上一条分隔线：状态栏是「内容区结束」的记号，没有它那一块与正文
  // 连成一片，看不出边界。
  canvas.fillRect(Rect{all.left, all.top, all.right, all.top + scale(1)},
                  theme().line);

  if (!hasFields()) return;

  const Theme& t = theme();
  const int dpiNow = dpi();
  const int pad = padX * dpiNow / 96;
  const int gapPx = 8 * dpiNow / 96;
  const int centerY = all.top + all.height() / 2;
  int cursorX = all.left + pad;

  // 量文字用的字号：原版用 `fonts.uiSmall`，这里与它同档。
  const int pixel = scale(fontSize);
  auto textWidth = [&](const std::string& str) -> int {
    if (str.empty()) return 0;
    return native::measureText(str, pixel, false).width;
  };

  // ── 右侧先摆：它是不许被挤掉的那一段 ──
  const int rightWidth = textWidth(right);
  const int rightLeft = all.right - pad - rightWidth;
  const int limit = rightLeft - 16 * dpiNow / 96;

  // ── 左侧可选的房子图标（原版 `showHome`）──
  if (showHome) {
    const int side = homeIconSize * dpiNow / 96;
    const IconPtr home = Icon::builtin("home");
    if (home) {
      home->drawInto(
          canvas,
          Rect{cursorX, centerY - side / 2, cursorX + side,
               centerY - side / 2 + side},
          t.tagInk);
    }
    cursorX += side + gapPx;
  }

  // ── 胶囊排布 ──
  //
  // 先列出该画的胶囊再量总宽：路径能拿多少宽度取决于它们占了多少。
  // 「路径先画、胶囊后来放不下」会让后面几个胶囊整块消失。
  std::vector<std::string> pills;
  if (!tag.empty()) pills.push_back(tag);
  for (const std::string& badge : badges) {
    if (!badge.empty()) pills.push_back(badge);
  }

  const int tagPad = tagPadX * dpiNow / 96;
  int pillsWidth = 0;
  for (const std::string& pillText : pills) {
    pillsWidth += gapPx + textWidth(pillText) + tagPad * 2;
  }

  // ── 路径：只拿剩下的宽度，放不下就从**左侧**裁 ──
  const int pathLimit = (std::max)(cursorX, limit - pillsWidth);
  if (pathLimit > cursorX && !left.empty()) {
    std::string shown = left;
    // 按 UTF-8 字符边界从左边删：按字节删会把多字节字符切成半个，
    // 中文路径上那是乱码。
    while (!shown.empty() && textWidth(shown) > (pathLimit - cursorX)) {
      size_t cut = 1;
      while (cut < shown.size() &&
             (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) {
        ++cut;
      }
      shown.erase(0, cut);
    }
    // 裁过就在末尾去掉一个字符给「…」腾位：原版用 `drawTextEllipsis`，
    // 这里的 `drawText` 不画省略号，直接截断会让人以为路径到此为止。
    if (shown.size() != left.size() && !shown.empty()) {
      size_t fromEnd = shown.size() - 1;
      while (fromEnd > 0 &&
             (static_cast<unsigned char>(shown[fromEnd]) & 0xC0) == 0x80) {
        --fromEnd;
      }
      shown.replace(fromEnd, std::string::npos, "…");
    }
    // 裁剪：文字比框宽时后端会自己往外画，必须在框上夹一刀。
    canvas.pushClip(Rect{cursorX, all.top, pathLimit, all.bottom});
    canvas.drawText(shown, Rect{cursorX, all.top, pathLimit, all.bottom},
                    t.textMuted, pixel, false, 0);
    canvas.popClip();
    cursorX += textWidth(shown);
  }

  // ── 胶囊 ──
  //
  // 放不下就停在这里，后面的也不再画——只画半个胶囊比不画更糟。
  const int pillH = std::max(scale(tagHeight), native::lineHeight(pixel, false));
  const int radius = scale(tagRadius);
  for (const std::string& pillText : pills) {
    if (pillText.empty()) continue;
    const int pillW = textWidth(pillText) + tagPad * 2;
    const Rect pill{cursorX + gapPx, centerY - pillH / 2,
                    cursorX + gapPx + pillW, centerY - pillH / 2 + pillH};
    if (pill.right > limit) break;
    canvas.fillRoundRect(pill, radius, t.tagBg);
    canvas.drawText(pillText, pill, t.tagInk, pixel, false, 1);
    cursorX = pill.right;
  }

  // ── 右侧 ──
  if (rightLeft > all.left) {
    canvas.drawText(right, Rect{rightLeft, all.top, all.right - pad, all.bottom},
                    t.textMuted, pixel, false, 0);
  }
}

bool StatusBar::setProperty(const std::string& name, const Value& value) {
  if (name == "left") {
    left = value.toString();
    fieldsMode_ = true;
    invalidateSelf();
    return true;
  }
  if (name == "tag") {
    tag = value.toString();
    fieldsMode_ = true;
    invalidateSelf();
    return true;
  }
  if (name == "right") {
    right = value.toString();
    fieldsMode_ = true;
    invalidateSelf();
    return true;
  }
  if (name == "badges") {
    badges.clear();
    if (value.isSequence()) {
      for (const Value& item : value.asList()) {
        badges.push_back(item.toString());
      }
    }
    fieldsMode_ = true;
    invalidateSelf();
    return true;
  }
  if (name == "show_home") {
    showHome = value.toBool();
    invalidateSelf();
    return true;
  }
  if (name == "pad_x") {
    padX = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "tag_pad_x") {
    tagPadX = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "tag_height") {
    tagHeight = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "tag_radius") {
    tagRadius = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  return GroupView::setProperty(name, value);
}

Value StatusBar::getProperty(const std::string& name) const {
  if (name == "left") return Value(left);
  if (name == "tag") return Value(tag);
  if (name == "right") return Value(right);
  if (name == "badges") {
    List out;
    for (const std::string& badge : badges) out.push_back(Value(badge));
    return Value(out);
  }
  if (name == "show_home") return Value(showHome);
  if (name == "pad_x") return Value(static_cast<long long>(padX));
  if (name == "tag_pad_x") return Value(static_cast<long long>(tagPadX));
  if (name == "tag_height") return Value(static_cast<long long>(tagHeight));
  if (name == "tag_radius") return Value(static_cast<long long>(tagRadius));
  return GroupView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
