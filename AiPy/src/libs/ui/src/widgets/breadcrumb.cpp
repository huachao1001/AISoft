// `Breadcrumb`：一串可点的路径段。
//
// 每段的矩形由 `buildNodes` 现算，绘制与命中共用同一份结果：缓存一份在
// 窗口尺寸变化后必然过期，症状是「点得到的地方和看到的地方错开」。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── Breadcrumb ──

Breadcrumb::Breadcrumb() {
  nodePadX = 7;
  nodePadY = 4;
  nodeGap = 8;
  fontSize = 13;
}

Size Breadcrumb::measureSelf(const Size& available) {
  const int pixel = scale(fontSize);
  const int linePixels = native::lineHeight(pixel, bold);
  int total = 0;
  for (const std::string& segment : segments) {
    total += native::measureText(segment, pixel, bold).width +
             scale(nodePadX) * 2 + scale(nodeGap);
  }
  const int rowPixels = linePixels + scale(nodePadY) * 2;
  return Size{available.width > 0 ? available.width : total, rowPixels};
}

std::vector<Breadcrumb::Node> Breadcrumb::buildNodes(int available) const {
  const int pixel = scale(fontSize);
  const int linePixels = native::lineHeight(pixel, bold);
  const int rowPixels = linePixels + scale(nodePadY) * 2;
  std::vector<Node> out;
  int left = 0;
  const int last = static_cast<int>(segments.size()) - 1;
  for (int i = 0; i <= last; ++i) {
    const std::string& segment = segments[static_cast<std::size_t>(i)];
    const int textWidth = native::measureText(segment, pixel, bold).width;
    const int nodeWidth = textWidth + scale(nodePadX) * 2;
    // 末段之后不放分隔符。
    const int reserve = i < last ? scale(nodeGap) : 0;
    // 剩下的宽度不够就省略：面包屑是「定位工具」，宁可少显示一段也不能
    // 把后面的段挤出控件（那样用户看不出当前在哪）。
    if (available > 0 && left + nodeWidth + reserve > available) {
      const std::string dots =
          ellipsize(segment, available - left - reserve, pixel, bold);
      if (dots.empty()) break;
      out.push_back(Node{dots, Rect{left, 0, available, rowPixels}});
      break;
    }
    out.push_back(Node{segment, Rect{left, 0, left + nodeWidth, rowPixels}});
    left += nodeWidth;
    if (i < last) left += scale(nodeGap);
  }
  return out;
}

void Breadcrumb::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int rowPixels = native::lineHeight(pixel, bold) + scale(nodePadY) * 2;

  const std::vector<Node> nodes = buildNodes(all.width());
  const int last = static_cast<int>(nodes.size()) - 1;
  for (int i = 0; i <= last; ++i) {
    const Rect box = nodes[static_cast<std::size_t>(i)].box.moved(all.left, all.top);
    if (i == last) {
      canvas.fillRoundRect(box, scale(4), t.currentBg);
    } else if (i == pressedIndex_ && pressed) {
      canvas.fillRoundRect(box, scale(4), t.hover);
    }
    canvas.drawText(nodes[static_cast<std::size_t>(i)].text, box,
                    i == last ? t.currentInk : t.textMuted, pixel, bold, 1);
    if (i < last) {
      // 分隔符 "›"：用系统图标字体的右箭头会带一层额外的字形留白。
      const int midY = box.top + rowPixels / 2;
      const int centerX = box.right + scale(nodeGap) / 2;
      const int size = std::max(3, scale(4));
      Path chevron;
      chevron.moveTo(static_cast<float>(centerX - size / 2),
                     static_cast<float>(midY - size));
      chevron.lineTo(static_cast<float>(centerX + size / 2),
                     static_cast<float>(midY));
      chevron.lineTo(static_cast<float>(centerX - size / 2),
                     static_cast<float>(midY + size));
      canvas.strokePath(chevron, std::max(1, scale(1)), t.separator);
    }
  }
}

bool Breadcrumb::setProperty(const std::string& name, const Value& value) {
  if (name == "segments" || name == "items") {
    segments.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) segments.push_back(item.toString());
    } else if (!value.isNone()) {
      // 单个字符串按 "/" 拆开：脚本写 `crumb.segments = "a/b/c"` 是自然的。
      const std::string joined = value.toString();
      std::size_t start = 0;
      for (;;) {
        const std::size_t slash = joined.find('/', start);
        if (slash == std::string::npos) {
          segments.push_back(joined.substr(start));
          break;
        }
        segments.push_back(joined.substr(start, slash - start));
        start = slash + 1;
      }
    }
    requestLayout();
    return true;
  }
  if (name == "node_pad_x") {
    nodePadX = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "node_pad_y") {
    nodePadY = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "node_gap") {
    nodeGap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value Breadcrumb::getProperty(const std::string& name) const {
  if (name == "segments" || name == "items") {
    Value::List out;
    for (const std::string& segment : segments) out.push_back(Value(segment));
    return Value::list(std::move(out));
  }
  return View::getProperty(name);
}

bool Breadcrumb::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  pressed = true;
  pressedIndex_ = -1;
  // 按下时记下是第几段：松开时再看是不是同一段，两下都落在一段上才算选中
  // （与按钮的「按下与松开都在内部」同一条规矩）。
  const int localX = windowX - abs.left;
  const int localY = windowY - abs.top;
  // 总是现算：nodes_ 是上一帧的产物，窗口尺寸变了它就是错的。命中位置必须
  // 由当前矩形决定，不能信一帧前的缓存。
  const std::vector<Node> nodes = buildNodes(abs.width());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (!nodes[i].box.contains(localX, localY)) continue;
    pressedIndex_ = static_cast<int>(i);
    break;
  }
  invalidate();
  return true;
}

bool Breadcrumb::dispatchMouseUp(int windowX, int windowY) {
  const bool handled = View::dispatchMouseUp(windowX, windowY);
  const int pressedAt = pressedIndex_;
  pressedIndex_ = -1;
  if (!visible || !enabled || pressedAt < 0) return handled;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return handled;
  const std::vector<Node> nodes = buildNodes(abs.width());
  if (pressedAt >= static_cast<int>(nodes.size())) return handled;
  // 末段是「当前所在层」，点它没有意义（已经在里面了）。
  if (pressedAt + 1 >= static_cast<int>(nodes.size())) return handled;
  if (!nodes[static_cast<std::size_t>(pressedAt)].box.contains(windowX - abs.left,
                                                              windowY - abs.top)) {
    return handled;
  }
  if (onSelect) onSelect(Value(static_cast<long long>(pressedAt)));
  return true;
}


}  // namespace ui
}  // namespace aipy
