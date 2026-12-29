// `Slider`：拖动改值。
//
// 拖动期间**不**每次移动都发 `on_change`：脚本回调里多半要改别的控件，
// 每像素一次会把界面拖成一帧一个回调。松手时发一次，值与最终位置一致。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── Slider ──

Slider::Slider() {
  trackHeight = 4;
  thumbRadius = 7;
  minHeight = 28;
}

Size Slider::measureSelf(const Size& available) {
  return Size{available.width > 0 ? available.width : 140,
              std::max(scale(thumbRadius) * 2 + 4, scale(28))};
}

int Slider::thumbCenterX() const {
  const Rect all = localRect();
  // 圆心可移动的区间是 [半径, 宽-半径]：滑块本身有直径，端点要往里让，
  // 否则 0 与 1 两端的半边会被裁掉。
  const int radius = scale(thumbRadius);
  const int left = all.left + radius;
  const int right = all.right - radius;
  if (right <= left) return all.left + all.width() / 2;
  return left + static_cast<int>(
                    static_cast<double>(right - left) * (value < 0.0 ? 0.0
                                                    : (value > 1.0 ? 1.0 : value)) +
                    0.5);
}

void Slider::applyValue(double next, bool notify) {
  const double clamped = next < 0.0 ? 0.0 : (next > 1.0 ? 1.0 : next);
  // 拖到同一位置时不回调：onChange 里常常要重算整张预览图，每个静止的
  // mouse move 都触发一次是白烧 CPU。
  if (clamped == value) return;
  value = clamped;
  invalidate();
  if (notify && onChange) onChange(Value(value));
}

void Slider::valueFromX(int localX) {
  const Rect all = localRect();
  const int radius = scale(thumbRadius);
  const int left = all.left + radius;
  const int right = all.right - radius;
  if (right <= left) return;
  applyValue(static_cast<double>(localX - left) /
                 static_cast<double>(right - left),
             true);
}

void Slider::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();

  const int trackH = std::max(1, scale(trackHeight));
  const int radius = trackH / 2;
  const int centerY = all.top + all.height() / 2;
  const Rect track{all.left, centerY - trackH / 2, all.right,
                   centerY - trackH / 2 + trackH};
  canvas.fillRoundRect(track, radius, t.lineSoft);

  const int thumbX = thumbCenterX();
  const int filled = thumbX - all.left;
  if (filled > 0) {
    canvas.fillRoundRect(Rect{all.left, track.top, all.left + filled, track.bottom},
                         radius, t.accent);
  }

  // 滑块 = 外圈（悬停/拖动时换成强调色）+ 内圆。
  const int r = scale(thumbRadius);
  const int ringWidth = std::max(1, scale(2));
  const Color ring = (hovered || dragging_) ? t.accentHover : t.line;
  canvas.fillRoundRect(Rect{thumbX - r, centerY - r, thumbX + r, centerY + r}, r,
                       t.pane);
  canvas.strokeRoundRect(Rect{thumbX - r, centerY - r, thumbX + r, centerY + r}, r,
                         ringWidth, ring);
}

bool Slider::setProperty(const std::string& name, const Value& input) {
  if (name == "value") {
    // 脚本赋值与用户拖动在脚本看来是同一件事：都该触发 on_change。
    // 早先这里是 notify=false，于是「程序里设了值、界面预览没跟着动」，
    // 而拖动正常——两种路径给出不同结果时，脚本作者只会以为回调坏了。
    applyValue(input.toFloat(), true);
    return true;
  }
  if (name == "track_height") {
    trackHeight = std::max(1, static_cast<int>(input.toInt()));
    requestLayout();
    return true;
  }
  if (name == "thumb_radius") {
    thumbRadius = std::max(2, static_cast<int>(input.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, input);
}

Value Slider::getProperty(const std::string& name) const {
  if (name == "value") return Value(value);
  if (name == "track_height") return Value(static_cast<long long>(trackHeight));
  if (name == "thumb_radius") return Value(static_cast<long long>(thumbRadius));
  return View::getProperty(name);
}

bool Slider::dispatchMouseDown(int windowX, int windowY) {
  (void)windowY;
  if (!enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  dragging_ = true;
  pressed = true;
  // 按下即定位到点击处：用户点轨道中间某点，期待直接跳过去而不是从这里
  // 开始拖。
  valueFromX(windowX - abs.left);
  invalidate();
  return true;
}

void Slider::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  if (!dragging_) return;
  valueFromX(windowX - absoluteBounds().left);
}

bool Slider::dispatchMouseUp(int windowX, int windowY) {
  if (!dragging_) return View::dispatchMouseUp(windowX, windowY);
  dragging_ = false;
  pressed = false;
  // 松手时可能已经拖到控件外面了：悬停态要按落点重判，否则滑块会一直
  // 亮着悬停环，下次移进来也不会重新触发。
  hovered = absoluteBounds().contains(windowX, windowY);
  invalidate();
  return true;
}

// 指针离开窗口：结束拖动（见 `View::cancelGesture`）。
//
// 不结束的话，用户拖出窗口、在外面松手、再把指针移回来，滑块会继续跟着走
// ——那是「按住拖动」的手势，而用户早就松手了。
bool Slider::continuesGestureOutsideWindow() const {
  return dragging_ || View::continuesGestureOutsideWindow();
}

void Slider::cancelGesture() {
  if (!dragging_) return;
  dragging_ = false;
  pressed = false;
  hovered = false;
  invalidate();
}
bool Slider::dispatchKey(const std::string& key) {
  if (!focused) return false;
  // 1% 太细，按十次才挪一格；5% 是「按一下看得出变化」的粒度。
  const double step = 0.05;
  if (key == "Left" || key == "Down") {
    applyValue(value - step, true);
    return true;
  }
  if (key == "Right" || key == "Up") {
    applyValue(value + step, true);
    return true;
  }
  if (key == "Home") {
    applyValue(0.0, true);
    return true;
  }
  if (key == "End") {
    applyValue(1.0, true);
    return true;
  }
  return false;
}


}  // namespace ui
}  // namespace aipy
