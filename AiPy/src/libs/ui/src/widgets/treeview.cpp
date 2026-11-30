// `TreeView`：缩进行数组 + 展开 / 折叠，滚动交给 `ScrollView`。
//
// ── 与 AiUI 的树差别只有数据来源 ──
//
// AiUI 的 `TreeNode` 是 C++ 的（带 `children` 与懒加载回调），脚本层写不出来：
// `Value` 里既没有结构体也没有函数值。这里收到的是**前导空格表示层级**的字符串
// 数组，扁平化与折叠都在这一层算。绘制顺序（缩进 → 箭头 → 图标 → 文字、选中
// 整行铺满 / 悬停内缩药丸）与 AiUI 的 `tree_view.cpp` 一致。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <string>

namespace aipy {
namespace ui {

namespace {

// 每级缩进的空格数。两个是「肉眼能看出层级、又不至于在第 5 层跑出半屏」的
// 折中；一个制表符也算一级（老编辑器里的树就是这个写法）。
constexpr int kSpacesPerLevel = 2;

// 折叠箭头与文字的间距（设计值）
constexpr int kChevronGap = 4;

// 一行里文字前面那段固定开销：缩进由 depth 决定，箭头与图标是常数。
int prefixWidth(int depth, int indentPixels, int chevronPixels) {
  return depth * indentPixels + chevronPixels;
}

}  // namespace

TreeView::TreeView() {
  rowHeight = 30;
  indent = 18;
  treePadX = 12;
  fontSize = 14;
  minHeight = 0;
}

// ── 数据解析 ──

int TreeView::depthOf(int index) const {
  if (index < 0 || index >= static_cast<int>(items.size())) return 0;
  const std::string& line = items[static_cast<std::size_t>(index)];
  int depth = 0;
  int spaces = 0;
  for (char ch : line) {
    if (ch == '\t') {
      ++depth;
      spaces = 0;
    } else if (ch == ' ') {
      ++spaces;
    } else {
      break;
    }
  }
  return depth + spaces / kSpacesPerLevel;
}

std::string TreeView::labelOf(int index) const {
  if (index < 0 || index >= static_cast<int>(items.size())) return std::string();
  const std::string& line = items[static_cast<std::size_t>(index)];
  std::size_t at = 0;
  while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) ++at;
  return line.substr(at);
}

// 「下一行比我深」= 我有孩子。只看相邻那一行就够：扁平数组里子节点紧跟在
// 父节点之后，这是展开 / 折叠能用一个缩进量表达的全部前提。
bool TreeView::hasChildren(int index) const {
  if (index < 0 || index + 1 >= static_cast<int>(items.size())) return false;
  return depthOf(index + 1) > depthOf(index);
}

std::vector<int> TreeView::visibleRows() const { return visible_; }

void TreeView::rebuildRows() {
  visible_.clear();
  contentWidthCache_ = -1;
  // `ancestors[d]` = 深度 d 上最近的一个节点；`shown[d]` = 它自己是否可见。
  //
  // 两样都要记：只记祖先下标的话，一个「被折叠的祖父 + 展开的父亲」会让父亲
  // 的孩子照样出现——那些行在画面上根本没位置，却挤进了 `visible_`，症状是
  // 「折叠了还看得见孙子」。
  std::vector<int> ancestors;
  std::vector<bool> shown;
  const int count = static_cast<int>(items.size());
  for (int index = 0; index < count; ++index) {
    const int depth = depthOf(index);
    if (depth == 0) {
      ancestors.assign(1, index);
      shown.assign(1, true);
      visible_.push_back(index);
      continue;
    }
    if (ancestors.empty()) continue;  // 第一行就有缩进：没有祖先，跳过
    // 跳级（根下面直接写四级缩进）时按最近的祖先算，避免整段数据因为一行
    // 缩进写错就整块消失。
    const int parentDepth = std::min(depth - 1, static_cast<int>(ancestors.size()) - 1);
    const int parent = ancestors[static_cast<std::size_t>(parentDepth)];
    const bool nodeShown =
        shown[static_cast<std::size_t>(parentDepth)] && isExpanded(parent);
    if (static_cast<int>(ancestors.size()) <= depth) {
      // 补齐被跳过的深度：它们都挂在同一个祖先上。
      ancestors.resize(static_cast<std::size_t>(depth) + 1, parent);
      shown.resize(static_cast<std::size_t>(depth) + 1, nodeShown);
    } else {
      // 上一个兄弟比这里深：更深的记录已经过期。
      ancestors.resize(static_cast<std::size_t>(depth) + 1);
      shown.resize(static_cast<std::size_t>(depth) + 1);
    }
    ancestors[static_cast<std::size_t>(depth)] = index;
    shown[static_cast<std::size_t>(depth)] = nodeShown;
    if (nodeShown) visible_.push_back(index);
  }
}

void TreeView::setExpanded(int index, bool expanded) {
  if (index < 0 || index >= static_cast<int>(expanded_.size())) return;
  if (expanded_[static_cast<std::size_t>(index)] == expanded) return;
  expanded_[static_cast<std::size_t>(index)] = expanded;
  rebuildRows();
  // 行数变少之后原来的偏移可能越界（`clampScroll` 在 setScrollOffset 里）。
  setScrollOffset(scroll_);
  invalidate();
}

bool TreeView::isExpanded(int index) const {
  if (index < 0 || index >= static_cast<int>(expanded_.size())) return false;
  return expanded_[static_cast<std::size_t>(index)];
}

void TreeView::expandAll() {
  expanded_.assign(items.size(), true);
  for (std::size_t i = 0; i < items.size(); ++i) {
    expanded_[i] = hasChildren(static_cast<int>(i));
  }
  rebuildRows();
  invalidate();
}

void TreeView::collapseAll() {
  expanded_.assign(items.size(), false);
  rebuildRows();
  invalidate();
}

void TreeView::toggleRow(int index) {
  if (!hasChildren(index)) return;
  setExpanded(index, !isExpanded(index));
  // 折叠之后选中项可能落进被藏起来的子树里：那时把它挪到这一行上——否则
  // `selected` 指向一行看不见的东西，脚本读 `tree.text` 会拿到一个画面里
  // 并不存在的选中项，而 `ensureSelectedVisible()` 也找不着它（它不在
  // `visible_` 里，滚动不会跟着动）。
  if (selected < 0) return;
  if (std::find(visible_.begin(), visible_.end(), selected) != visible_.end()) return;
  selected = index;
  if (onSelect) onSelect(Value(static_cast<long long>(selected)));
}

// ── 几何 ──

int TreeView::contentHeight() const {
  return static_cast<int>(visible_.size()) * scale(rowHeight);
}

int TreeView::contentWidth() const {
  if (contentWidthCache_ >= 0) return contentWidthCache_;
  const int pixel = scale(fontSize);
  const int indentPixels = scale(indent);
  const int chevronPixels = scale(fontSize);
  const int pad = scale(treePadX) * 2;
  int widest = 0;
  for (int index : visible_) {
    const int depth = depthOf(index);
    const int textWidth = native::measureText(labelOf(index), pixel, bold).width;
    widest = std::max(widest, prefixWidth(depth, indentPixels, chevronPixels) +
                                  textWidth + pad);
  }
  contentWidthCache_ = widest;
  return contentWidthCache_;
}

Rect TreeView::rowRect(int visibleIndex) const {
  const Rect all = localRect();
  const int rowPixels = scale(rowHeight);
  const int top = all.top + visibleIndex * rowPixels - scroll_;
  // 选中整行铺满（资源管理器 / VS Code 的观感）：底色一直铺到滚动条的
  // 让位处，横向滚动不会把它推走。
  return Rect{all.left, top, all.right - scrollBarReserve(), top + rowPixels};
}

Rect TreeView::chevronRect(int visibleIndex) const {
  if (visibleIndex < 0 || visibleIndex >= static_cast<int>(visible_.size())) {
    return Rect{};
  }
  const int index = visible_[static_cast<std::size_t>(visibleIndex)];
  if (!hasChildren(index)) return Rect{};
  const Rect row = rowRect(visibleIndex);
  const int depth = depthOf(index);
  const int side = scale(fontSize);
  const int left = row.left + scale(treePadX) + depth * scale(indent);
  const int centerY = row.top + row.height() / 2;
  return Rect{left, centerY - side / 2, left + side, centerY + side / 2};
}

// 点在某一行上返回**可见行号**（不是 items 下标）。
int TreeView::rowAt(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return -1;
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return -1;
  const int row = (windowY - abs.top + scroll_) / rowPixels;
  if (row < 0 || row >= static_cast<int>(visible_.size())) return -1;
  return row;
}

void TreeView::ensureSelectedVisible() {
  if (selected < 0) return;
  const auto found = std::find(visible_.begin(), visible_.end(), selected);
  if (found == visible_.end()) return;
  const int rowPixels = scale(rowHeight);
  const int row = static_cast<int>(found - visible_.begin());
  const int area = viewportHeight();
  if (area <= 0) return;
  const int top = row * rowPixels;
  int target = scroll_;
  if (top < target) {
    target = top;
  } else if (top + rowPixels > target + area) {
    target = top + rowPixels - area;
  }
  setScrollOffset(target);
}

// ── 滚动 / 布局 ──

void TreeView::onScrollChanged() { invalidate(); }

int TreeView::wheelStep() const { return std::max(1, rowHeight) * 3; }

Size TreeView::measureSelf(const Size& available) {
  const int rows = static_cast<int>(visible_.size());
  return Size{available.width > 0 ? available.width : 180,
              rows > 0 ? rows * scale(rowHeight) : scale(rowHeight)};
}

// ── 绘制 ──

void TreeView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int rowPixels = scale(rowHeight);
  const int indentPixels = scale(indent);
  const int chevronPixels = scale(fontSize);
  if (rowPixels <= 0) return;

  const int chevronSide = scale(fontSize);
  const int iconSide = iconSize > 0 ? scale(iconSize) : chevronSide;

  canvas.pushClip(all);
  const int rowCount = static_cast<int>(visible_.size());
  const int first = std::max(0, scroll_ / rowPixels);
  const int last = std::min(rowCount - 1, (scroll_ + all.height()) / rowPixels);

  for (int row = first; row <= last; ++row) {
    const int index = visible_[static_cast<std::size_t>(row)];
    const int depth = depthOf(index);
    const Rect box = rowRect(row);
    const bool active = index == selected;
    const bool hot = row == hotRow_;

    if (active) {
      canvas.fillRect(box, t.selBg);
    } else if (hot) {
      // 悬停用药丸：内缩一点、圆角——与整行铺满的选中底色分工不同，这样
      // 「选中的是这一行」与「鼠标在这一行上」一眼分得清。
      const Rect pill = box.inset(scale(4), scale(2), scale(4), scale(2));
      if (!pill.isEmpty()) canvas.fillRoundRect(pill, scale(5), t.hover);
    }

    const int left = box.left + scale(treePadX) + depth * indentPixels;
    const int centerY = box.top + box.height() / 2;
    int cursorX = left;

    // 折叠箭头：只有有孩子的行才画。图标取自系统图标字体（与 AiUI 一样），
    // 字体缺失时 `drawGlyph` 的兜底几何会接手。
    if (hasChildren(index)) {
      const int code = isExpanded(index) ? 0xE70D : 0xE76C;  // chevron-down / right
      const Rect chevron{cursorX, centerY - chevronSide / 2,
                         cursorX + chevronSide, centerY + chevronSide / 2};
      if (!canvas.drawGlyph(code, chevron, t.textMuted)) {
        // 后端画不了这个码点：画一个实心三角形，至少能看出「这里能展开」。
        Path arrow;
        if (isExpanded(index)) {
          arrow.moveTo(0.0f, 0.0f);
          arrow.lineTo(2.0f, 0.0f);
          arrow.lineTo(1.0f, 1.0f);
        } else {
          arrow.moveTo(0.0f, 0.0f);
          arrow.lineTo(1.0f, 1.0f);
          arrow.lineTo(0.0f, 2.0f);
        }
        arrow.close();
        canvas.fillPath(
            arrow.scaled(static_cast<float>(chevronSide) / 2.0f,
                         static_cast<float>(cursorX), static_cast<float>(centerY)),
            t.textMuted);
      }
      cursorX += chevronSide + scale(kChevronGap);
    } else {
      cursorX += chevronPixels + scale(kChevronGap);
    }

    // 行图标：有 `icon` 就画（同一棵树所有行共用一个图，因为数据里没有
    // 「每行一个图标」这一层）。
    if (icon != nullptr) {
      const Rect iconBox{cursorX, centerY - iconSide / 2, cursorX + iconSide,
                         centerY + iconSide / 2};
      icon->drawInto(canvas, iconBox, active ? t.activeInk : t.iconMuted);
      cursorX += iconSide + scale(iconGap);
    }

    const std::string label = labelOf(index);
    const int right = std::max(cursorX + scale(4),
                               box.right - scale(treePadX) - scrollBarReserve());
    canvas.drawText(ellipsize(label, right - cursorX, pixel, bold),
                    Rect{cursorX, box.top, right, box.bottom},
                    active ? t.activeInk : t.text, pixel, bold, 0);
  }
  canvas.popClip();
}

// ── 交互 ──

bool TreeView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  if (scrollBarMouseDown(windowX, windowY)) return true;

  const int row = rowAt(windowX, windowY);
  pressedRow_ = row;
  pressed = true;
  if (row < 0) {
    invalidate();
    return true;
  }
  const int index = visible_[static_cast<std::size_t>(row)];

  // 点箭头只折叠 / 展开，不改选中——用户在整理树的结构，不是选内容。
  const Rect chevron = chevronRect(row);
  const Point local{windowX - abs.left, windowY - abs.top};
  if (!chevron.isEmpty() && chevron.contains(local.x, local.y)) {
    toggleRow(index);
    return true;
  }

  // AiUI 的规矩：点**已选中且已展开**的节点 = 折叠，其余情况 = 选中并展开。
  //
  // 为什么「选中」与「展开」要绑在一起：只有一个左键动作，而树最常见的两个
  // 意图（「我要这个」「我要看它下面」）在点一个有孩子的行时同时成立。拆成
  // 「先点选中、再点展开」会让展开多一次点击，而单纯想选中一个有孩子的行时
  // 它顺手展开——这正是资源管理器 / 所有树控件的习惯。
  if (index == selected && hasChildren(index) && isExpanded(index)) {
    toggleRow(index);
    return true;
  }
  if (index != selected) {
    selected = index;
    invalidate();
    if (onSelect) onSelect(Value(static_cast<long long>(selected)));
  }
  if (hasChildren(index) && !isExpanded(index)) setExpanded(index, true);
  return true;
}

bool TreeView::dispatchMouseUp(int windowX, int windowY) {
  const bool wasDragging = scrollBarMouseUp();
  const bool handled = View::dispatchMouseUp(windowX, windowY);
  pressedRow_ = -1;
  return wasDragging || handled;
}

void TreeView::dispatchMouseMove(int windowX, int windowY) {
  // ── 必须调 `ScrollView::`，不是 `View::` ──
  //
  // 滚动条的显隐（指针进来就露出、移出就收起）与拖拽都在那一层。调 `View::`
  // 等于把整条逻辑跳过：树里的滚动条永远不出现，而列表里一切正常——同一份
  // 基类，两个子类一个对一个不对，症状是「只有树没有滚动条」。
  ScrollView::dispatchMouseMove(windowX, windowY);
  const int row = rowAt(windowX, windowY);
  if (row != hotRow_) {
    hotRow_ = row;
    invalidate();
  }
}

void TreeView::dispatchMouseLeave() {
  ScrollView::dispatchMouseLeave();
  if (hotRow_ >= 0) {
    hotRow_ = -1;
    invalidate();
  }
}

bool TreeView::dispatchKey(const std::string& key) {
  if (!focused || visible_.empty()) return false;

  const auto found = std::find(visible_.begin(), visible_.end(), selected);
  int row = found == visible_.end() ? 0 : static_cast<int>(found - visible_.begin());

  if (key == "Up" || key == "Down") {
    row += key == "Up" ? -1 : 1;
    row = std::max(0, std::min(static_cast<int>(visible_.size()) - 1, row));
    const int next = visible_[static_cast<std::size_t>(row)];
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (key == "Return" || key == "Space") {
    if (selected >= 0 && hasChildren(selected)) {
      toggleRow(selected);
      return true;
    }
    return true;
  }
  if (key == "Left") {
    if (selected >= 0 && hasChildren(selected) && isExpanded(selected)) {
      setExpanded(selected, false);
      return true;
    }
    // 已经折起来（或没有孩子）时往父节点走：这是所有树的习惯。
    const int depth = depthOf(selected);
    if (depth == 0) return true;
    for (int probe = row - 1; probe >= 0; --probe) {
      const int index = visible_[static_cast<std::size_t>(probe)];
      if (depthOf(index) < depth) {
        selected = index;
        ensureSelectedVisible();
        invalidate();
        if (onSelect) onSelect(Value(static_cast<long long>(selected)));
        break;
      }
    }
    return true;
  }
  if (key == "Right") {
    if (selected >= 0 && hasChildren(selected) && !isExpanded(selected)) {
      setExpanded(selected, true);
      return true;
    }
    // 已展开：落到第一个孩子上。
    if (row + 1 < static_cast<int>(visible_.size())) {
      const int index = visible_[static_cast<std::size_t>(row + 1)];
      if (depthOf(index) > depthOf(selected)) {
        selected = index;
        ensureSelectedVisible();
        invalidate();
        if (onSelect) onSelect(Value(static_cast<long long>(selected)));
      }
    }
    return true;
  }
  return false;
}

// ── 属性 ──

bool TreeView::setProperty(const std::string& name, const Value& value) {
  if (name == "items") {
    items.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) items.push_back(item.toString());
    } else if (!value.isNone()) {
      items.push_back(value.toString());
    }
    // 展开状态跟着 items 一起重置：下标留着、含义已经不是那一行，那种
    // 「折叠状态错位」在脚本层完全看不出来。但 `expanded` 表达过的那份意愿
    // 要重新执行一次（见那个分支的注释）。
    expanded_.assign(items.size(), expandDefault_);
    selected = -1;
    hotRow_ = -1;
    rebuildRows();
    setScrollOffset(0);
    requestLayout();
    return true;
  }
  if (name == "selected") {
    const int next = static_cast<int>(value.toInt());
    const auto found = std::find(visible_.begin(), visible_.end(), next);
    if (next >= 0 && found == visible_.end()) {
      // 选中的行可能在被折叠的子树里。展开它的祖先链而不是报错：脚本
      // 「展开到某个节点」的写法就是设 selected。
      if (next >= static_cast<int>(items.size())) {
        diagnose("ui: tree.selected 超出范围（" + std::to_string(next) + "）");
        return true;
      }
      for (int probe = next - 1; probe >= 0; --probe) {
        if (depthOf(probe) < depthOf(next)) {
          expanded_[static_cast<std::size_t>(probe)] = true;
          if (depthOf(probe) == 0) break;
        }
      }
      expanded_[static_cast<std::size_t>(next)] = false;
      rebuildRows();
    }
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (name == "expanded") {
    // 整棵树的开关：`tree.expanded = True` 展开全部，False 收起全部。
    //
    // 这是一个**状态**而不是一次性动作：XML 里 `expanded="true"` 常常写在
    // `items` 前面（属性的书写顺序不该有意义），那样一次性展开作用在一份
    // 空数据上，随后 `items` 一到就全被重置成折叠——症状是「设了 expanded
    // 却没展开」。所以记下这个意愿，`items` 到达时再执行一次。
    expandDefault_ = value.toBool();
    if (value.toBool()) {
      expandAll();
    } else {
      collapseAll();
    }
    return true;
  }
  if (name == "row_height") {
    rowHeight = std::max(1, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "indent") {
    indent = std::max(0, static_cast<int>(value.toInt()));
    contentWidthCache_ = -1;
    requestLayout();
    return true;
  }
  if (name == "pad_x") {
    treePadX = std::max(0, static_cast<int>(value.toInt()));
    contentWidthCache_ = -1;
    requestLayout();
    return true;
  }
  return ScrollView::setProperty(name, value);
}

Value TreeView::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "expanded") return Value(!visible_.empty() && visible_.size() == items.size());
  if (name == "row_height") return Value(static_cast<long long>(rowHeight));
  if (name == "indent") return Value(static_cast<long long>(indent));
  if (name == "pad_x") return Value(static_cast<long long>(treePadX));
  // 可见行数：折叠之后它变小，这是「折叠真的生效」唯一的脚本可见证据。
  if (name == "visible_count") {
    return Value(static_cast<long long>(visible_.size()));
  }
  if (name == "count") return Value(static_cast<long long>(items.size()));
  // `text` 是选中行的标签（去掉缩进），与 ListView 的 `text` 同义。
  if (name == "text") {
    if (selected < 0 || selected >= static_cast<int>(items.size())) return Value("");
    return Value(labelOf(selected));
  }
  return ScrollView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
