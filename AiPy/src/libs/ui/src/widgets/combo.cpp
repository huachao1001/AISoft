// `ComboBox`：收起时是一个带箭头的框，展开时是一层浮在窗口上的列表。
//
// 浮层走 `Window::setOverlay`（窗口坐标、最后绘制），不是「在父容器里
// 挤开一块地方」——后者会把下面的控件推走，展开/收起时整页跳动。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <string>

namespace aipy {
namespace ui {

// ── ComboBox ──

ComboBox::ComboBox() {
  backgroundRole = &Theme::pane;
  borderRole = &Theme::controlBorder;
  textRole = &Theme::text;
  textAlign = 1;
  minHeight = 32;
  popupRowHeight = 30;

  // ── 边框与圆角 ──
  //
  // `borderRole` 只说明「用哪个颜色」，真正决定画不画的是 `borderWidth`。
  // 早先这里只设了 role，`borderWidth` 留着基类的 0——于是下拉框**完全没有
  // 边框**，一整块白贴在灰色页面上，看起来像少画了一层。
  //
  // 实测（dashboard 的 mode 控件左侧 x=16..18）：只有 FBFBFB→FFFFFF，没有
  // 任何一条 #D0D5DD。输入框、按钮都有那条线，只有它没有。
  //
  // 半径与输入框一致（7）：同一列里的输入框与下拉框必须同形，否则一行里
  // 站着两个不同圆角的东西。
  borderWidth = 1;
  borderRadius = 7;
}

ComboBox::~ComboBox() = default;

Size ComboBox::measureSelf(const Size& available) {
  int wanted = scale(120);
  const int pixel = scale(fontSize);
  for (const std::string& item : items) {
    wanted = std::max(wanted, native::measureText(item, pixel, bold).width +
                                  scale(11) * 2 + scale(20));
  }
  if (available.width > 0) wanted = available.width;
  return Size{wanted, std::max(scale(32), native::lineHeight(pixel, bold) +
                                             scale(8))};
}

Rect ComboBox::popupRect() const {
  const Rect abs = absoluteBounds();
  const int rows = static_cast<int>(items.size());
  const int rowPixels = scale(popupRowHeight);
  const int margin = scale(2);
  const int popupHeight = rowPixels * rows;
  // 浮层画在**窗口坐标**里（它挂在整棵树之上），所以用 absoluteBounds。
  int top = abs.bottom + margin;
  // 下面放不下就翻到控件上方：列表被窗口底边截断比翻上去更难看。
  if (window() != nullptr) {
    const Size client = window()->clientSize();
    if (client.height > 0 && top + popupHeight > client.height - margin) {
      const int above = abs.top - margin - popupHeight;
      if (above >= margin) {
        top = above;
      } else {
        // 两边都放不下时贴住客户区内侧，保证浮层整体落在窗口里。
        top = std::max(margin, client.height - margin - popupHeight);
      }
    }
  }
  return Rect{abs.left, top, abs.right, top + popupHeight};
}

void ComboBox::openPopup() {
  if (items.empty() || popupOpen) return;
  popupOpen = true;
  hotRow_ = selected;
  invalidate();
  // 交给窗口置顶画：列表必须盖住兄弟视图，且优先收鼠标。
  if (window() != nullptr) window()->setOverlay(this);
}

void ComboBox::closePopup() {
  if (!popupOpen) return;
  popupOpen = false;
  hotRow_ = -1;
  if (window() != nullptr) window()->setOverlay(nullptr);
  invalidate();
}

int ComboBox::rowAt(int windowX, int windowY) const {
  const Rect popup = popupRect();
  if (!popup.contains(windowX, windowY)) return -1;
  const int rowHeight = scale(popupRowHeight);
  if (rowHeight <= 0) return -1;
  const int row = (windowY - popup.top) / rowHeight;
  if (row < 0 || row >= static_cast<int>(items.size())) return -1;
  return row;
}

bool ComboBox::overlayHit(int windowX, int windowY) const {
  if (!popupOpen) return false;
  // 点控件自身也要吞掉：否则交给下面会被当成「重新展开」，列表就关不掉。
  return popupRect().contains(windowX, windowY) ||
         absoluteBounds().contains(windowX, windowY);
}

bool ComboBox::overlayPress(int windowX, int windowY) {
  if (!popupOpen) return false;
  const int row = rowAt(windowX, windowY);
  // 收起放在选中之前：改选中会重绘，此时浮层必须已经撤下。
  if (row >= 0) {
    closePopup();
    if (row != selected) {
      selected = row;
      invalidate();
      if (onChange) onChange(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  // 点在列表外就算放弃选择。
  closePopup();
  return true;
}

void ComboBox::overlayMove(int windowX, int windowY) {
  if (!popupOpen) return;
  const int row = rowAt(windowX, windowY);
  if (row == hotRow_) return;
  hotRow_ = row;
  invalidate();
}

void ComboBox::focusAt(int localX) {
  (void)localX;
  openPopup();
}

void ComboBox::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int radius = scale(borderRadius);
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int pad = scale(11);

  // 箭头：展开时向上，与系统的下拉观感一致。
  const int arrowSize = std::max(8, scale(10));
  const Rect arrow{all.right - pad - arrowSize,
                   all.top + (all.height() - arrowSize) / 2,
                   all.right - pad,
                   all.top + (all.height() + arrowSize) / 2};
  const int midX = arrow.left + arrow.width() / 2;
  const int midY = arrow.top + arrow.height() / 2;
  const int wing = std::max(2, arrowSize / 3);
  Path chevron;
  if (popupOpen) {
    chevron.moveTo(static_cast<float>(midX - wing),
                   static_cast<float>(midY + wing / 2));
    chevron.lineTo(static_cast<float>(midX), static_cast<float>(midY - wing / 2));
    chevron.lineTo(static_cast<float>(midX + wing),
                   static_cast<float>(midY + wing / 2));
  } else {
    chevron.moveTo(static_cast<float>(midX - wing),
                   static_cast<float>(midY - wing / 2));
    chevron.lineTo(static_cast<float>(midX), static_cast<float>(midY + wing / 2));
    chevron.lineTo(static_cast<float>(midX + wing),
                   static_cast<float>(midY - wing / 2));
  }
  canvas.strokePath(chevron, std::max(1, scale(1)), t.textMuted);

  const Rect textArea{all.left + pad, all.top, arrow.left - pad / 2, all.bottom};
  if (selected < 0 || selected >= static_cast<int>(items.size())) {
    if (!cue.empty()) {
      canvas.drawText(cue, textArea, t.textFaint, pixel, bold, 0);
    }
  } else {
    const Color ink = enabled ? t.text : t.textFaint;
    const std::string shown =
        ellipsis ? ellipsize(items[static_cast<std::size_t>(selected)],
                             textArea.width(), pixel, bold)
                 : items[static_cast<std::size_t>(selected)];
    canvas.drawText(shown, textArea, ink, pixel, bold, 0);
  }
  (void)radius;
}

void ComboBox::drawOverlayAbsolute(Canvas& canvas) {
  if (!popupOpen) return;
  const Theme& t = theme();
  const Rect popup = popupRect();
  if (popup.isEmpty()) return;

  const int radius = std::max(4, scale(borderRadius));
  const int rowHeight = scale(popupRowHeight);
  const int pixel = scale(fontSize);
  const int pad = scale(11);

  // 先铺底，再画行，最后描边：行的悬停/选中底色是矩形填充，放在描边之后
  // 画会把面板边界压掉，看起来边框就断了。
  canvas.fillRoundRect(popup, radius, t.pane);

  // 圆角裁剪：首末行的矩形底色不裁剪会溢出到容器圆角外。
  canvas.pushClipRound(popup, radius);
  for (std::size_t i = 0; i < items.size(); ++i) {
    const int top = popup.top + static_cast<int>(i) * rowHeight;
    const Rect row{popup.left, top, popup.right, top + rowHeight};
    const bool isSelected = static_cast<int>(i) == selected;
    const bool isHot = static_cast<int>(i) == hotRow_;
    if (isSelected) {
      canvas.fillRect(row, t.selBg);
    } else if (isHot) {
      canvas.fillRect(row, t.rowHover);
    }
    const std::string shown = ellipsize(items[i], row.width() - pad * 2, pixel, bold);
    canvas.drawText(shown, Rect{row.left + pad, row.top, row.right - pad, row.bottom},
                    t.text, pixel, bold, 0);
  }
  canvas.popClip();

  // 描边压在行底色之上，边界始终完整。
  canvas.strokeRoundRect(popup, radius, std::max(1, scale(1)), edgeOn(t.pane, 17));
}

bool ComboBox::setProperty(const std::string& name, const Value& value) {
  if (name == "items") {
    items.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) items.push_back(item.toString());
    } else if (!value.isNone()) {
      items.push_back(value.toString());
    }
    if (selected >= static_cast<int>(items.size())) {
      selected = items.empty() ? -1 : 0;
    }
    if (items.empty()) closePopup();
    requestLayout();
    return true;
  }
  if (name == "selected") {
    const int next = static_cast<int>(value.toInt());
    if (next < -1 || next >= static_cast<int>(items.size())) {
      diagnose("ui: combo.selected 超出范围（" + std::to_string(next) + "）");
      return true;
    }
    if (next != selected) {
      selected = next;
      invalidate();
      if (onChange) onChange(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (name == "cue") {
    cue = value.toString();
    invalidate();
    return true;
  }
  if (name == "row_height") {
    popupRowHeight = std::max(8, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value ComboBox::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "cue") return Value(cue);
  if (name == "row_height") return Value(static_cast<long long>(popupRowHeight));
  // 展开状态（只读）。与 hovered / pressed 同一条理由：脚本层验不了像素，
  // 「点开之后列表真的开了吗」只能靠它。没有这条属性时，一个弹出逻辑完全
  // 失效的实现与正常的实现，测试看起来一模一样。
  if (name == "popup_open") return Value(popupOpen);
  if (name == "text") {
    if (selected < 0 || selected >= static_cast<int>(items.size())) return Value("");
    return Value(items[static_cast<std::size_t>(selected)]);
  }
  return View::getProperty(name);
}

bool ComboBox::dispatchKey(const std::string& key) {
  if (!focused) return false;
  if (key == "Escape") {
    if (!popupOpen) return false;
    closePopup();
    return true;
  }
  if (key == "Up" || key == "Down") {
    if (items.empty()) return true;
    int next = selected + (key == "Up" ? -1 : 1);
    next = std::max(0, std::min(static_cast<int>(items.size()) - 1, next));
    if (popupOpen) hotRow_ = next;
    if (next != selected) {
      selected = next;
      invalidate();
      if (onChange) onChange(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (key == "Return" || key == "Space") {
    if (popupOpen) {
      closePopup();
    } else {
      openPopup();
    }
    return true;
  }
  if (key == "Home" || key == "End") {
    if (items.empty()) return true;
    const int next = key == "Home" ? 0 : static_cast<int>(items.size()) - 1;
    if (next != selected) {
      selected = next;
      invalidate();
      if (onChange) onChange(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  return false;
}


}  // namespace ui
}  // namespace aipy
