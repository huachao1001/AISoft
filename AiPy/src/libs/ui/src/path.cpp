// Path：绘图路径的几何运算（缩放、包围盒）。
//
// ── 为什么单独一个文件 ──
//
// 这三个函数是**纯数学**：没有平台、没有画布、没有字符串解析。`icon.cpp`
// 解析 SVG 之后要缩放路径，`native_gdiplus.cpp` 把路径转成 `GraphicsPath`
// 之后不需要它们。放进 `view.cpp` 会让那个文件再多一种职责，而它已经装着
// 布局、命中、事件、属性四件事。
//
// 与本库其它文件同一条规矩：只在需要它的地方被调，且每个调用点都能说清理由。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

void Path::moveTo(float x, float y) {
  Command command;
  command.kind = Command::Kind::kMove;
  command.x1 = x;
  command.y1 = y;
  commands.push_back(command);
}

void Path::lineTo(float x, float y) {
  Command command;
  command.kind = Command::Kind::kLine;
  command.x1 = x;
  command.y1 = y;
  commands.push_back(command);
}

void Path::quadTo(float cx, float cy, float x, float y) {
  Command command;
  command.kind = Command::Kind::kQuad;
  command.x1 = cx;
  command.y1 = cy;
  command.x2 = x;
  command.y2 = y;
  commands.push_back(command);
}

void Path::cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
  Command command;
  command.kind = Command::Kind::kCubic;
  command.x1 = c1x;
  command.y1 = c1y;
  command.x2 = c2x;
  command.y2 = c2y;
  command.x3 = x;
  command.y3 = y;
  commands.push_back(command);
}

void Path::close() {
  Command command;
  command.kind = Command::Kind::kClose;
  commands.push_back(command);
}

// 缩放 + 平移。顺序固定：先乘后加。
//
// 控制点也一起变——贝塞尔的仿射不变性保证「缩放控制点」与「缩放曲线」结果
// 相同，所以这里不需要重新拟合。
Path Path::scaled(float factor, float dx, float dy) const {
  Path out;
  out.commands.reserve(commands.size());
  for (const Command& source : commands) {
    Command command = source;
    command.x1 = source.x1 * factor + dx;
    command.y1 = source.y1 * factor + dy;
    command.x2 = source.x2 * factor + dx;
    command.y2 = source.y2 * factor + dy;
    command.x3 = source.x3 * factor + dx;
    command.y3 = source.y3 * factor + dy;
    out.commands.push_back(command);
  }
  return out;
}

// 几何包围盒。只算端点，不算控制点：贝塞尔曲线恒在控制点凸包内，而图标
// 居中要的是「墨迹范围」，不是「控制点范围」——用凸包会把图形推偏。
//
// 精度足够：图标是手调几何，一两个像素的包围盒偏差在视觉上看不出来，而
// 精确求解贝塞尔极值要解一元二次方程，收益只在像素级对拍里。
Rect Path::boundsF() const {
  float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
  bool first = true;
  auto include = [&](float x, float y) {
    if (first) {
      minX = maxX = x;
      minY = maxY = y;
      first = false;
      return;
    }
    minX = std::min(minX, x);
    maxX = std::max(maxX, x);
    minY = std::min(minY, y);
    maxY = std::max(maxY, y);
  };

  for (const Command& command : commands) {
    switch (command.kind) {
      case Command::Kind::kMove:
      case Command::Kind::kLine:
        include(command.x1, command.y1);
        break;
      case Command::Kind::kQuad:
        // 起点由前一段给出；这里只补终点，控制点不算。
        include(command.x2, command.y2);
        break;
      case Command::Kind::kCubic:
        include(command.x3, command.y3);
        break;
      case Command::Kind::kClose:
        break;
    }
  }
  if (first) return Rect{};
  return Rect{static_cast<int>(minX), static_cast<int>(minY),
              static_cast<int>(maxX + 0.999f), static_cast<int>(maxY + 0.999f)};
}

}  // namespace ui
}  // namespace aipy
