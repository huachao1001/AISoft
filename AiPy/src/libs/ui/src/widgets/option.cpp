// `OptionView`：勾选框与单选钮（同一个类，`optionRole` 决定画哪个玩具形状）。
//
// 为什么勾选与单选不是两个类：两者的区别只有「框里画勾还是画圆点」和
// 「点了以后要不要通知组」，前者是一个枚举，后者是一个槽——把这两件事
// 拆成两个类，结果是量尺寸、画文字、整行可点这些共享行为各写一遍。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── OptionView（勾选框 / 单选钮）──

OptionView::OptionView() {
  textRole = &Theme::text;
  boxSize = 16;
  gap = 7;
  fontSize = 14;
}

void OptionView::drawBox(Canvas& canvas, const Rect& box) const {
  const Theme& t = theme();
  const Color ink = enabled ? t.text : t.textFaint;
  // 未选中的描边要比输入框更重一档：输入框是整条长矩形，浅浅一条也看得
  // 出来；而单选框只有 16pt 的小圆圈，用同一支灰在浅底上会糊成虚影。
  const Color idle = blendColor(t.controlBorder, t.text, 0.38f);
  const Color edge = enabled ? idle : edgeOn(t.pane, 8);
  // ── 强调色只有一个来源 ──
  //
  // 早先这里是 `inputFocus`（#60A5FA），而进度条、滑块、选中卡、主按钮用的
  // 是 `accent`（#2563EB）。两者差了近两档亮度，同一屏里于是出现两种蓝——
  // 用户看到的就是「勾选框那个蓝太浅、不像同一套配色」。
  //
  // 现在 `inputFocus` 与 `accent` 同值（见 Theme 里那段），所以这里用哪个
  // 都对；取 `accent` 是为了让「小色块用强调色」这条读得出来。
  const Color accent = t.accent;
  const int radius = scale(radio ? boxSize / 2 : 4);
  const int ring = std::max(1, scale(1));

  if (radio) {
    const int outer = box.height() / 2;
    if (checked) {
      // 先铺底色再描边，避免半透明描边叠在别的颜色上。
      canvas.fillRoundRect(box, outer, t.pane);
    } else if (hovered && enabled) {
      canvas.fillRoundRect(box, outer, t.hover);
    }
    // 选中时外圈也用 2px：1px 的细圈在浅色底上抗锯齿之后会变成一圈淡蓝，
    // 与旁边那圈「未选中」的灰几乎分不出来。
    canvas.strokeRoundRect(box, outer, checked ? std::max(2, scale(2)) : ring,
                           checked ? accent : edge);
    if (checked) {
      // 内缩到约半径的一半再填实心，与外圈之间留出一圈空隙。
      const int inset = std::max(ring + 1, box.height() * 29 / 100);
      const Rect dot = box.inset(inset, inset, inset, inset);
      if (!dot.isEmpty()) {
        canvas.fillRoundRect(dot, dot.height() / 2, accent);
      }
    }
    (void)ink;
    return;
  }

  canvas.fillRoundRect(box, radius,
                       checked ? accent : (hovered && enabled ? t.hover : t.pane));
  if (!checked) canvas.strokeRoundRect(box, radius, ring, edge);
  if (checked) {
    // 勾用矢量画：系统图标字体里的 check 在 16px 下笔画偏粗，放在小方框里
    // 会顶到边。
    const int inset = box.width() / 5;
    const Rect mark = box.inset(inset, inset, inset, inset);
    Path path;
    path.moveTo(static_cast<float>(mark.left), mark.top + mark.height() * 0.55f);
    path.lineTo(static_cast<float>(mark.left) + mark.width() * 0.38f,
                static_cast<float>(mark.bottom));
    path.lineTo(static_cast<float>(mark.right),
                static_cast<float>(mark.top) + mark.height() * 0.22f);
    canvas.strokePath(path, std::max(1, scale(2)), t.accentInk);
  }
  (void)ink;
}

Size OptionView::measureSelf(const Size& available) {
  (void)available;
  const int pixel = scale(fontSize);
  const int boxPixels = scale(boxSize);
  int textWidth = 0;
  if (!text.empty()) textWidth = native::measureText(text, pixel, bold).width;
  const int spacing = text.empty() ? 0 : scale(gap);
  return Size{boxPixels + spacing + textWidth,
              std::max(boxPixels, native::lineHeight(pixel, bold))};
}

void OptionView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int boxPixels = scale(boxSize);
  const int top = all.top + (all.height() - boxPixels) / 2;
  const Rect box{all.left, top, all.left + boxPixels, top + boxPixels};
  drawBox(canvas, box);

  if (text.empty()) return;
  const int pixel = scale(fontSize);
  const Rect area{box.right + scale(gap), all.top, all.right, all.bottom};
  const Color ink = enabled ? theme().text : theme().textFaint;
  canvas.drawText(text, area, ink, pixel, bold, 0);
}

bool OptionView::setProperty(const std::string& name, const Value& value) {
  if (name == "checked") {
    const bool next = value.toBool();
    if (next != checked) {
      checked = next;
      invalidate();
      // 先把组同步走完再交给脚本回调：反过来的话，脚本在回调里看到的是
      // 「我自己亮了、兄弟还亮着」的中间状态。
      if (groupSync) groupSync(Value(checked));
      if (notifyOnToggle && onChange) onChange(Value(checked));
    }
    return true;
  }
  if (name == "radio") {
    radio = value.toBool();
    requestLayout();
    return true;
  }
  if (name == "box_size") {
    boxSize = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "gap") {
    gap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value OptionView::getProperty(const std::string& name) const {
  if (name == "checked") return Value(checked);
  if (name == "radio") return Value(radio);
  if (name == "box_size") return Value(static_cast<long long>(boxSize));
  if (name == "gap") return Value(static_cast<long long>(gap));
  return View::getProperty(name);
}

bool OptionView::dispatchKey(const std::string& key) {
  if (!focused) return false;
  // 键盘与原生控件一致：空格切换。
  if (key == "Space") {
    toggle();
    return true;
  }
  return false;
}

void OptionView::toggle() {
  if (!enabled) return;
  // 单选框点已选中的保持选中（再点一次没有意义）。
  if (radio && checked) return;
  checked = !checked;
  invalidate();
  if (groupSync) groupSync(Value(checked));
  if (notifyOnToggle && onChange) onChange(Value(checked));
}

bool OptionView::dispatchMouseUp(int windowX, int windowY) {
  // 点击路径：整块区域（含文字）都可点，与原生控件一致——只点中那个 16px
  // 的小方框太难，而用户心里的「勾选框」是整行。
  //
  // 按下态要在基类调用**之前**读：`View::dispatchMouseUp` 做的第一件事就是
  // 把 `pressed` 清掉，之后再读永远是 false。早先直接读它，症状是「勾选框
  // 点了没反应」，而空格能用——键盘那条路不经过这里。
  const bool wasPressed = pressed;
  const bool inside = visible && enabled &&
                      absoluteBounds().contains(windowX, windowY);
  const bool handled = View::dispatchMouseUp(windowX, windowY);
  if (!wasPressed || !inside) return handled;
  toggle();
  return true;
}


}  // namespace ui
}  // namespace aipy
