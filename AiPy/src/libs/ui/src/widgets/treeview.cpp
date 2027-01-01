// `TreeView`：缩进行数组 + 展开 / 折叠。它是「行数会变的列表」。
//
// ── 为什么继承 RecyclerView 而不是 ScrollView ──
//
// 用户的要求是「树是一个自定义的列表」。两者只差三件事：
//
//   * 行数从 `visible_` 来（折叠会改变它），不是适配器条数；
//   * 每行多画一段缩进与一个折叠箭头（树的骨架）；
//   * 点箭头 / 点已展开的行要折叠，而不是「选中」。
//
// 其余全部相同：回收池、滚动、滚动条、选中、悬停、键盘。所以它继承列表，
// 只覆写数据入口与点击语义——而不是复制一份池子。早先两者各自 `drawSelf`
// 画行，结果是列表的滚动条比树细一档、悬停也不变粗（同一个库里两套实现）。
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

}  // namespace

TreeView::TreeView() {
  rowHeight = 30;
  indent = 14;
  treePadX = 10;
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

// 「这一行有子节点」。
//
// 两条判据缺一不可：
//   * 下一行比我深 —— 子节点已经加载，扁平数组里紧跟在父节点之后；
//   * 标签以目录后缀结尾 —— **还没加载**的目录。真实文件树是点开才读盘的，
//     此时数据里根本还没有子行，只看深度会得出「这是文件」：连箭头都不画，
//     于是永远点不开。
//
// ── 为什么后缀是一个可配置项，而不是写死的 `/` ──
//
// 早先这条判据写死成 `label.back() == '/'`，于是**任何**以斜杠结尾的行都被
// 当成可展开目录。而 `items` 只是「缩进 + 文本」，库根本无从分辨「这一行是
// 目录」还是「这个文件名恰好以斜杠结尾」——数据侧用什么标记，只有数据侧
// 知道。TreeView 不去猜，交给使用者声明：
//
//     tree.dir_suffix = "/"    # 默认：末尾斜杠是目录
//     tree.dir_suffix = ""     # 关掉这条判据：有子节点完全靠下一行更深
//
// 置空之后「懒加载目录」自然不可用（数据里没有子行，也没有标记可依），
// 那正是「这一层没有未加载的子节点」的诚实表达。
bool TreeView::hasChildren(int index) const {
  if (index < 0 || index >= static_cast<int>(items.size())) return false;
  if (!dirSuffix.empty()) {
    const std::string label = labelOf(index);
    if (label.size() >= dirSuffix.size() &&
        label.compare(label.size() - dirSuffix.size(), dirSuffix.size(),
                      dirSuffix) == 0) {
      return true;
    }
  }
  if (index + 1 >= static_cast<int>(items.size())) return false;
  return depthOf(index + 1) > depthOf(index);
}

// 子项**已经在数据里**（不是「可能有、但还没读」）。
//
// 与 `hasChildren` 的差别就是「目录标记是否算数」：`hasChildren` 回答「能
// 不能展开」，这个回答「展开之后下面真的有东西」。
bool TreeView::hasLoadedChildren(int index) const {
  if (index < 0 || index + 1 >= static_cast<int>(items.size())) return false;
  return depthOf(index + 1) > depthOf(index);
}

std::vector<int> TreeView::visibleRows() const { return visible_; }

int TreeView::itemIndexOfRow(int row) const {
  if (row < 0 || row >= static_cast<int>(visible_.size())) return -1;
  return visible_[static_cast<std::size_t>(row)];
}

// 一行的**路径键**：根到它自己的标签串起来。
//
// 为什么需要它：`items` 只有「缩进 + 文本」，而同一个父目录下两行可以长得
// 一模一样（`alpha/bin/` 与 `beta/bin/` 的文本都是 `"  bin/"`）。重新赋值
// `items` 时如果要恢复展开 / 选中，按文本匹配会把 A 的状态搬到 B 上，症状
// 是「展开一个目录，另一个跟着展开」。
//
// 键用「祖先链的标签」而不是祖先的下标：懒加载会在中间插行，下标全变。
// 标签在同一个父下唯一（文件名唯一），这正是文件树本身的性质。
//
// 分隔符用 `\x1f`（单元分隔符）：标签里出现它的概率可以忽略，而用 `/` 会
// 让 `a/b` 与 `a` 下面那个 `b` 撞成同一个键。
std::string TreeView::rowKey(int index) const {
  if (index < 0 || index >= static_cast<int>(items.size())) return std::string();
  std::vector<std::string> chain;
  const int depth = depthOf(index);
  chain.push_back(labelOf(index));
  int want = depth - 1;
  for (int probe = index - 1; probe >= 0 && want >= 0; --probe) {
    if (depthOf(probe) != want) continue;
    chain.push_back(labelOf(probe));
    --want;
  }
  std::string out;
  for (std::size_t i = chain.size(); i > 0; --i) {
    if (!out.empty()) out.push_back('\x1f');
    out += chain[i - 1];
  }
  return out;
}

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
  // 可见行变了：池子里的行视图要按新行号重绑。
  notifyDataSetChanged();
}

void TreeView::setExpanded(int index, bool expanded) {
  if (index < 0 || index >= static_cast<int>(expanded_.size())) return;
  if (expanded_[static_cast<std::size_t>(index)] == expanded) return;
  expanded_[static_cast<std::size_t>(index)] = expanded;
  // 通知放在这里，而不是 `toggleRow` 里：展开有三条入口（点箭头、点已选中
  // 的行、点未选中的行时「选中并展开」），把通知挂在其中一条上，另外两条
  // 就不会懒加载——症状是「有的目录点得开、有的点不开」，而两者看起来是
  // 同一个动作。`setExpanded` 是唯一真正改状态的地方。
  if (expanded && onExpand) {
    onExpand(Value(static_cast<long long>(index)));
  }
  rebuildRows();
  // 行数变少之后原来的偏移可能越界（`clampScroll` 在 setScrollOffset 里）。
  setScrollOffset(scrollOffset());
  invalidate();
}

bool TreeView::isExpanded(int index) const {
  if (index < 0 || index >= static_cast<int>(expanded_.size())) return false;
  return expanded_[static_cast<std::size_t>(index)];
}

void TreeView::expandAll() {
  expanded_.assign(items.size(), false);
  // 只展开**子项已经在数据里**的那些行。
  //
  // 为什么不是「所有目录」：真实文件树是点开才读盘的，一个还没读过的目录
  // 如果被标成已展开，箭头会朝下而下面空着——看起来像「展开失败了」。
  // 「全部展开」的含义是「把已知层级全摊开」，读盘仍由展开动作触发。
  for (std::size_t i = 0; i < items.size(); ++i) {
    expanded_[i] = hasLoadedChildren(static_cast<int>(i));
  }
  rebuildRows();
  invalidate();
}

void TreeView::collapseAll() {
  expanded_.assign(items.size(), false);
  rebuildRows();
  invalidate();
}

void TreeView::toggleItem(int index) { toggleRow(index); }

void TreeView::toggleRow(int index) {
  if (!hasChildren(index)) return;
  setExpanded(index, !isExpanded(index));
  // 折叠之后选中项可能落进被藏起来的子树里：那时把它挪到这一行上——否则
  // `selected` 指向一行看不见的东西，脚本读 `tree.text` 会拿到一个画面里
  // 并不存在的选中项，而 `ensureSelectedVisible()` 也找不着它。
  if (selected < 0) return;
  if (std::find(visible_.begin(), visible_.end(), selected) != visible_.end()) return;
  selected = index;
  if (onSelect) onSelect(Value(static_cast<long long>(selected)));
}

// ── 行数据（覆写 RecyclerView）──
//
// 行号是**可见行**的序号；`itemImpl` 给出去的是那一行的标签。折叠让行号
// 变化时，行视图被重绑，所以自定义行视图不会拿到错的那一条。

int TreeView::rowCountImpl() const { return static_cast<int>(visible_.size()); }

Value TreeView::itemImpl(int index) const {
  if (index < 0 || index >= static_cast<int>(visible_.size())) return Value();
  return Value(labelOf(visible_[static_cast<std::size_t>(index)]));
}

// 脚本回调要的是 items 下标：`selected` / `items` / `text` 全套都用它，
// 而折叠让可见行号与它分叉。给可见行号的话，脚本按它查自己的数据表时
// 折叠一次就整行错位——症状是「图标与文件名对不上」。
int TreeView::binderIndex(int row) const {
  return itemIndexOfRow(row);
}

// 树的选中是 **items 下标**，只要还在数据里就算数——不必可见。
//
// 基类那条判据（`selected < rowCountImpl()`）在这里是错的：`rowCountImpl()`
// 是可见行数，折起一支子树它就变小，于是「展开/收起目录」这个动作会顺带把
// 选中清成 -1。用户感受到的就是「点了没反应，要再点一次」——第一次点击确实
// 改了树，但它同时报告了「没选中」。
bool TreeView::selectionStillValid() const {
  return selected < static_cast<int>(items.size());
}

ViewPtr TreeView::createRowView(int index) {
  (void)index;
  // 与列表的默认行视图同形：自动省略的 Label。缩进与箭头画在 `drawSelf`，
  // 所以左右内缩在这里留 0（`bindRowView` 会再压一次，理由见那里）。
  auto label = std::make_shared<Label>();
  label->ellipsis = true;
  return label;
}

void TreeView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  if (!view) return;
  if (index < 0 || index >= static_cast<int>(visible_.size())) return;
  view->text = item.isNone() ? std::string() : item.toString();
  // 缩进与箭头是树的骨架，画在 `drawSelf`，所以行视图左边让出那段。
  //
  // 默认行视图从列表继承来的是 `listPadX` 的左右内缩，那是「一列文本」的
  // 形状；树里这段空白已经由 x 表达，留着会让每层多缩一次。
  view->paddingLeft = 0;
  view->paddingRight = 0;
  view->marginLeft = 0;
  view->x = rowLead(index);
  view->width = kMatchSize;
}

// ── 几何 ──
//
// 一行的布局是：
//
//   [padX][depth×indent][箭头][gap][图标][gap][文字]
//
// **每级只右移 `indent`**，箭头与图标都跟着这一级整体右移。早先试过让缩进
// 单位等于「箭头 + 间隙 + 额外量」，结果每级实际右移 36 设计值——比标准文件
// 树（约 16~20）大一倍，子目录看上去离左边缘很远。症状正是用户报的
// 「子级目录的左侧间距太大」。
//
// `chevronSlot()` 是箭头那一格的常数宽度。目录行画箭头、文件行空着，两列都
// 必须占同样的宽——否则同一层的目录会比文件向左突出一格，那是最容易看出
// 「不齐」的地方。

// 箭头那一格占多宽（设计值）：箭头本身 + 它与图标的间隙。
int TreeView::chevronSide() const {
  return chevronSize > 0 ? chevronSize : fontSize;
}

int TreeView::chevronSlot() const { return chevronSide() + kChevronGap; }

// 一行里内容（箭头 / 图标）起点的横向偏移（设计值）。
int TreeView::rowLead(int visibleIndex) const {
  if (visibleIndex < 0 || visibleIndex >= static_cast<int>(visible_.size())) return 0;
  const int index = visible_[static_cast<std::size_t>(visibleIndex)];
  return treePadX + depthOf(index) * indent + chevronSlot();
}

int TreeView::contentWidth() const {
  if (contentWidthCache_ >= 0) return contentWidthCache_;
  const int pixel = scale(fontSize);
  const int indentPixels = scale(indent);
  const int slotPixels = scale(chevronSlot());
  const int pad = scale(treePadX) * 2;
  int widest = 0;
  for (int index : visible_) {
    const int depth = depthOf(index);
    const int textWidth = native::measureText(labelOf(index), pixel, bold).width;
    // 与 `rowLead` 同一套算法：缩进 + 箭头格 + 文字。少算箭头格的表现是
    // 「最深层那几行的文字被截断，而横向滚动条已经到头」。
    widest = std::max(widest, depth * indentPixels + slotPixels + textWidth + pad);
  }
  contentWidthCache_ = widest;
  return contentWidthCache_;
}

Rect TreeView::chevronRect(int visibleIndex) const {
  if (visibleIndex < 0 || visibleIndex >= static_cast<int>(visible_.size())) {
    return Rect{};
  }
  const int index = visible_[static_cast<std::size_t>(visibleIndex)];
  if (!hasChildren(index)) return Rect{};
  const Rect row = rowRect(visibleIndex);
  const int depth = depthOf(index);
  const int side = scale(chevronSide());
  // 箭头贴在这一级缩进区的左端，紧随其后的才是图标——与 `rowLead` 里
  // 「缩进 + 箭头格」的顺序一致。文件行空着同一个格子，所以同层的目录与
  // 文件图标对齐。
  const int left = row.left + scale(treePadX) + depth * scale(indent);
  const int centerY = row.top + row.height() / 2;
  return Rect{left, centerY - side / 2, left + side, centerY + side / 2};
}

// ── 滚动 / 布局 ──

int TreeView::wheelStep() const { return std::max(1, rowHeight) * 3; }

// 树的 `selected` 是 **items 下标**，不是可见行号：折叠之后两者不同。
// 所以「把它滚进视口」必须先用 `visible_` 反查。
void TreeView::ensureSelectedVisible() {
  if (selected < 0) return;
  const auto found = std::find(visible_.begin(), visible_.end(), selected);
  if (found == visible_.end()) return;
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;
  const int area = viewportHeight();
  if (area <= 0) return;
  const int row = static_cast<int>(found - visible_.begin());
  const int top = row * rowPixels;
  int target = scrollOffset();
  if (top < target) {
    target = top;
  } else if (top + rowPixels > target + area) {
    target = top + rowPixels - area;
  }
  setScrollOffset(target);
}

Size TreeView::measureSelf(const Size& available) {
  const int rows = static_cast<int>(visible_.size());
  return Size{available.width > 0 ? available.width : 180,
              rows > 0 ? rows * scale(rowHeight) : scale(rowHeight)};
}

// ── 绘制 ──
//
// 选中与悬停底色由 `RecyclerView::drawSelf` 画（两者必须一模一样，否则同屏的
// 列表与树会出现两种选中色）。这里只补树的骨架：折叠箭头与行图标。

void TreeView::drawSelf(Canvas& canvas) {
  RecyclerView::drawSelf(canvas);

  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;

  const int chevronSidePixels = scale(chevronSide());
  const int iconSide = iconSize > 0 ? scale(iconSize) : chevronSidePixels;
  // 行图标是「整棵树共用一个」：数据里没有「每行一个图标」这一层。
  const Color iconInk = icon != nullptr ? t.iconMuted : t.textMuted;

  canvas.pushClip(all);
  const int rowCountNow = static_cast<int>(visible_.size());
  const int first = std::max(0, scrollOffset() / rowPixels);
  const int last = std::min(rowCountNow - 1, (scrollOffset() + all.height()) / rowPixels);

  for (int row = first; row <= last; ++row) {
    const int index = visible_[static_cast<std::size_t>(row)];
    const Rect box = rowRect(row);
    const int base = box.left + scale(treePadX) + depthOf(index) * scale(indent);
    const int centerY = box.top + box.height() / 2;

    if (hasChildren(index)) {
      const Rect chevron = chevronRect(row);
      bool drawn = false;
      if (vectorChevrons) {
        // VS Code 同款 16px 网格折线箭头：只画一根 1.5px 抗锯齿线，
        // 比把系统图标字体的墨迹硬缩到 13px 更干净、也不会受字体缺失影响。
        const float unit = static_cast<float>(chevronSidePixels) / 16.0f;
        const float thickness =
            std::max(1.0f, static_cast<float>(scale(15)) / 10.0f);
        Path arrow;
        if (isExpanded(index)) {
          arrow.moveTo(3.2f, 5.6f);
          arrow.lineTo(8.0f, 10.4f);
          arrow.lineTo(12.8f, 5.6f);
        } else {
          arrow.moveTo(5.6f, 3.2f);
          arrow.lineTo(10.4f, 8.0f);
          arrow.lineTo(5.6f, 12.8f);
        }
        canvas.strokePathF(arrow.scaled(unit, static_cast<float>(chevron.left),
                                        static_cast<float>(chevron.top)),
                           thickness, t.textMuted);
        drawn = true;
      } else {
        // 折叠箭头：只有有孩子的行才画。图标取自系统图标字体（与 AiUI 一样），
        // 字体缺失时 `drawGlyph` 的兜底几何会接手。
        const int code = isExpanded(index) ? 0xE70D : 0xE76C;  // chevron-down / right
        drawn = canvas.drawGlyph(code, chevron, t.textMuted);
      }
      if (!drawn) {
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
        canvas.fillPath(arrow.scaled(static_cast<float>(chevronSidePixels) / 2.0f,
                                     static_cast<float>(chevron.left),
                                     static_cast<float>(centerY)),
                        t.textMuted);
      }
    }

    // 行图标从箭头右边起，文字再从图标右边起（`rowLead` 是同一套算法）。
    // 用 `chevronSlot()` 而不是只加箭头宽：那一格含箭头与它的间隙，与
    // 行视图的起点必须是同一个数，否则图标与文字各偏一点。
    if (icon != nullptr) {
      const int iconLeft = base + scale(chevronSlot());
      icon->drawInto(canvas, Rect{iconLeft, centerY - iconSide / 2,
                                 iconLeft + iconSide, centerY + iconSide / 2},
                     iconInk);
    }
  }
  canvas.popClip();
}

// ── 交互 ──

// 按下即处理选中 / 折叠。为什么放在「按下」而不是「松开」：树的点法有
// 「点箭头折叠」这种**一次点击只有一个结果**的语义，而列表的「按下记下、
// 松开确认」是为「按错了拖开可以取消」准备的。树的这个行为与资源管理器
// 一致——按下去就展开。
void TreeView::onRowPressed(int row, int windowX, int windowY) {
  if (row < 0 || row >= static_cast<int>(visible_.size())) return;
  const Rect abs = absoluteBounds();
  const int index = visible_[static_cast<std::size_t>(row)];

  // 点箭头只折叠 / 展开，不改选中——用户在整理树的结构，不是选内容。
  const Rect chevron = chevronRect(row);
  const Point local{windowX - abs.left, windowY - abs.top};
  if (!chevron.isEmpty() && chevron.contains(local.x, local.y)) {
    toggleRow(index);
    return;
  }

  // 先选中，再看要不要切换展开——**一次点击恰好一个结果**。
  //
  // ── 为什么不能把「已选中」当成切换的前提 ──
  //
  // 早先的条件是「已选中 **且** 已展开」才收拢，其余情况只选中再展开。于是
  // 「已展开但没选中」的目录第一次点击只会选中它，可见行数一行都不变：
  //
  //     click_a_1 v=5 sel=1 changed=False     ← 点了，什么都没发生
  //     click_a_2 v=4 sel=1 changed=True      ← 再点一次才收拢
  //
  // 而「已展开且没选中」是树里最常见的一屏——`tree.expanded = True`（示例
  // 里的「全部展开」）之后每一行都是这个状态。用户看到的就是「偶尔要点两次
  // 才能收拢」：偶尔指的正是「这一行此刻不是选中态」。
  //
  // 现在只要有孩子就切换，与选中与否无关。收拢一个尚未选中的目录同时也是
  // 「我要这一项」，两个意图合并进同一次按下——与「选中并展开」对称。
  if (index != selected) {
    selected = index;
    invalidate();
    if (onSelect) onSelect(Value(static_cast<long long>(selected)));
  }
  // 点行只选中、不折叠时，折叠只能由箭头那一半负责（上面已处理）。
  if (toggleOnPress && hasChildren(index)) toggleRow(index);
}

// 松开时什么也不做：树的动作全在按下那一半。必须覆写——基类会按可见行号
// 去选中，而树的 `selected` 是 items 下标，折叠之后两者会错位。
void TreeView::onRowReleased(int row, int windowX, int windowY) {
  (void)row;
  (void)windowX;
  (void)windowY;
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
    if (selected >= 0 && hasChildren(selected)) toggleRow(selected);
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
  if (name == "dir_suffix") {
    dirSuffix = value.isNone() ? std::string() : value.toString();
    rebuildRows();
    return true;
  }
  if (name == "toggle_on_press") {
    toggleOnPress = value.toBool();
    return true;
  }
  if (name == "items") {
    // ── 先记下旧行的展开状态，按**路径键**匹配到新列表 ──
    //
    // 为什么不能按下标保留：懒加载就是在中间插行，插入点之后每一行的下标
    // 都变了。
    //
    // 为什么不能只按文本：同一个父目录下两行可以长得完全一样——`bin/` 出现
    // 在 `alpha/` 与 `beta/` 底下时，文本是同一个 `"  bin/"`。按文本恢复会
    // 把 `alpha/bin` 的展开状态搬到 `beta/bin` 上，症状是「展开一个目录，
    // 另一个目录跟着展开」。所以键是「祖先链上的标签 + 自己这一层的文本」。
    // 祖先链用标签而不是下标：下标在插行之后同样会变。
    std::vector<std::string> wasExpanded;
    for (std::size_t i = 0; i < items.size() && i < expanded_.size(); ++i) {
      if (expanded_[i]) wasExpanded.push_back(rowKey(static_cast<int>(i)));
    }
    const int keepScroll = scrollOffset();
    const std::string wasSelected =
        selected >= 0 && selected < static_cast<int>(items.size())
            ? rowKey(selected)
            : std::string();

    items.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) items.push_back(item.toString());
    } else if (!value.isNone()) {
      items.push_back(value.toString());
    }
    // ── 新行默认「折叠」，不是「跟上 `expanded` 的意愿」 ──
    //
    // `expanded_` 说的是「**这一行**展开了」，而一行如果还没有子项在数据里，
    // 标记成展开只会让箭头朝下、下面却空着——用户看到的是「三级目录默认
    // 打开，打开里面什么都没有」。
    //
    // 所以「整棵树展开」这个意愿只作用于**子项已经加载**的行，与 `expandAll`
    // 是同一条判据。懒加载插入的新行（三级目录）此时还没有子项，于是折叠；
    // 点它一次才读盘、插入、再展开——一次点击一个结果。
    //
    // 早先这里是 `assign(items.size(), expandDefault_)`：只要调用过
    // `tree.expanded = True`（示例的「全部展开」按钮就是它），此后每一次
    // 懒加载插入的行都会一出生就带「已展开」标记，而下面的数据还没来得及
    // 读。症状因此分两半：箭头朝下（看着是打开的），内容为空；且第一次
    // 点击是在「收拢」一个本来就没有内容的行，行数一行不变——又变回「要点
    // 两次」。
    expanded_.assign(items.size(), false);
    if (expandDefault_) {
      for (std::size_t i = 0; i < items.size(); ++i) {
        expanded_[i] = hasLoadedChildren(static_cast<int>(i));
      }
    }
    // 首屏（`items` 第一次到达）没有「旧状态」可言，用 `expanded` 那份意愿
    // 即可；之后每次重新赋值都是「数据变了」，要按路径键恢复。
    if (!wasExpanded.empty() || !wasSelected.empty()) {
      for (std::size_t i = 0; i < items.size(); ++i) {
        const std::string key = rowKey(static_cast<int>(i));
        if (std::find(wasExpanded.begin(), wasExpanded.end(), key) !=
            wasExpanded.end()) {
          expanded_[i] = true;
        }
      }
    }
    // 选中项同理：按下标记住、按路径键找回来。找不到就退回「没选中」，而
    // 不是留一个指向别的行的旧下标。
    selected = -1;
    if (!wasSelected.empty()) {
      for (std::size_t i = 0; i < items.size(); ++i) {
        if (rowKey(static_cast<int>(i)) == wasSelected) {
          selected = static_cast<int>(i);
          break;
        }
      }
    }
    rebuildRows();
    // 展开/刷新会重设 items；保留原滚动位置，避免点击项在鼠标下发生偏移。
    setScrollOffset(keepScroll);
    requestLayoutInternal();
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
    notifyDataSetChanged();
    return true;
  }
  if (name == "indent") {
    indent = std::max(0, static_cast<int>(value.toInt()));
    contentWidthCache_ = -1;
    // 行视图的 x 由 `bindRowView` 算，改了缩进必须重绑一次。
    notifyDataSetChanged();
    return true;
  }
  if (name == "pad_x") {
    treePadX = std::max(0, static_cast<int>(value.toInt()));
    contentWidthCache_ = -1;
    notifyDataSetChanged();
    return true;
  }
  if (name == "chevron_size") {
    chevronSize = std::max(0, static_cast<int>(value.toInt()));
    contentWidthCache_ = -1;
    notifyDataSetChanged();
    return true;
  }
  if (name == "vector_chevrons") {
    vectorChevrons = value.toBool();
    invalidate();
    return true;
  }
  return RecyclerView::setProperty(name, value);
}

Value TreeView::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "expanded") return Value(!visible_.empty() && visible_.size() == items.size());
  if (name == "indent") return Value(static_cast<long long>(indent));
  if (name == "pad_x") return Value(static_cast<long long>(treePadX));
  if (name == "chevron_size") return Value(static_cast<long long>(chevronSize));
  if (name == "vector_chevrons") return Value(vectorChevrons);
  if (name == "dir_suffix") return Value(dirSuffix);
  // 可见行数：折叠之后它变小，这是「折叠真的生效」唯一的脚本可见证据。
  if (name == "visible_count") {
    return Value(static_cast<long long>(visible_.size()));
  }
  if (name == "count") return Value(static_cast<long long>(items.size()));
  // `text` 是选中行的标签（去掉缩进），与列表的 `text` 同义。
  if (name == "text") {
    if (selected < 0 || selected >= static_cast<int>(items.size())) return Value("");
    return Value(labelOf(selected));
  }
  return RecyclerView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
