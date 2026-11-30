// `ListView`：一列由使用者定义的行，滚动、选中、行视图回收都在这里。
//
// ── 为什么是「池子 + 适配器」而不是「一串字符串」──
//
// 见头文件那段。这里只记实现上的关键事实：**行视图是 children_**。它们由
// 基类负责绘制、命中、主题继承，列表只负责「摆在哪、绑哪条数据」。于是
// 自定义行视图（一个 XML 建出来的子树）自动得到全部 View 能力，不必为列表
// 另开一套绘制协议。
//
// ── 池子多大 ──
//
// 视口内的行 + 上下各一个缓冲。缓冲是为了「滚到边界不闪」：下一行已经在
// 池子里绑好了，这一帧就能画出来。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"

#include <algorithm>
#include <string>

namespace aipy {
namespace ui {

// ── ListView ──

ListView::ListView() {
  rowHeight = 30;
  listPadX = 12;
  fontSize = 14;
  minHeight = 0;
}

// ── 数据源 ──

int ListView::rowCountImpl() const {
  // 适配器优先：两者都给时以它为真相，避免「items 与 count 各说一套」。
  if (countSource) return std::max(0, countSource());
  return static_cast<int>(items.size());
}

int ListView::rowCount() const { return rowCountImpl(); }

Value ListView::itemImpl(int index) const {
  if (index < 0 || index >= rowCountImpl()) return Value();
  if (itemSource) return itemSource(index);
  if (index < static_cast<int>(items.size())) {
    return Value(items[static_cast<std::size_t>(index)]);
  }
  return Value();
}

Value ListView::itemAt(int index) const { return itemImpl(index); }

// ── 行视图 ──

ViewPtr ListView::createRowView(int index) {
  (void)index;
  // 没有工厂：造一个 Label 当行视图。**不是**自己画文字——那会让「有工厂」
  // 与「没工厂」成为两条绘制路径，而两条路最终一定会在某个细节上分叉
  // （行内边距、省略号、悬停底色）。统一成「每行总是一个 View」。
  auto label = std::make_shared<Label>();
  label->ellipsis = true;
  // 文字的内缩只给默认行视图：XML 建出来的子树自带 padding，覆盖它等于
  // 把使用者的布局改掉。
  label->paddingLeft = listPadX;
  label->paddingRight = listPadX;
  return label;
}

void ListView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  (void)index;
  if (!view) return;
  view->text = item.isNone() ? std::string() : item.toString();
}

void ListView::recycleRowView(const ViewPtr& view, int index) {
  (void)view;
  (void)index;
}

int ListView::contentHeight() const {
  return rowCountImpl() * scale(rowHeight);
}

int ListView::wheelStep() const {
  // 一格滚三行：一行太慢、一屏太快。
  return std::max(1, rowHeight) * 3;
}

// 基类的 `onScrollChanged` 会 `Window::requestLayout()`，对列表同样正确：
// 行视图的位置含滚动量。
void ListView::onScrollChanged() { requestLayoutInternal(); }

void ListView::requestLayoutInternal() {
  if (Window* host = window()) host->requestLayout();
  invalidate();
}

Rect ListView::rowRect(int index) const {
  // 行从**视口**左上角起算：列表的 `padding` 是内缩，行不该压在上面。
  //
  // 右边界就是视口右边界——滚动条是**浮层**，叠在内容上而不是让行缩一点。
  // 让位会让末字在「内容刚好溢出」与「不溢出」之间跳一次，而且一屏几个列表
  // 并排时每行的可见宽度都会因为别人有没有溢出而不同。
  const Rect area = viewportRect();
  const int rowPixels = scale(rowHeight);
  const int top = area.top + index * rowPixels - scrollOffset();
  return Rect{area.left, top, area.right, top + rowPixels};
}

int ListView::rowAt(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return -1;
  const Rect area = viewportRect();
  const int top = abs.top + area.top;
  const int bottom = abs.top + area.bottom;
  const int left = abs.left + area.left;
  const int right = abs.left + area.right;
  if (windowY < top || windowY >= bottom) return -1;
  if (windowX < left || windowX >= right) return -1;
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return -1;
  const int row = (windowY - top + scrollOffset()) / rowPixels;
  if (row < 0 || row >= rowCountImpl()) return -1;
  return row;
}

void ListView::ensureSelectedVisible() {
  // `selected` 是行号（数据下标）；子类可能另有含义，所以让子类覆写时
  // 自己算。这里只负责「把第 selected 行滚进视口」。
  const int count = rowCountImpl();
  if (selected < 0 || selected >= count) return;
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;
  const int area = viewportHeight();
  // 还没排布过（高度未知）时只保证非负，不决定滚多远。
  //
  // 早先这里照常算：`content - all.height()` 在高度为 0 时等于整份内容，
  // 于是「布局之前设一次 selected」会把滚动量设成**最底部**的那个位置。
  // 布局之后没人再纠正它，症状是列表从头显示却点到别的行——`rowAt` 用的
  // 是加上滚动量的坐标，两者对不上。
  if (area <= 0) {
    setScrollOffset(0);
    return;
  }
  const int top = selected * rowPixels;
  const int bottom = top + rowPixels;
  int target = scrollOffset();
  if (top < target) {
    target = top;
  } else if (bottom > target + area) {
    target = bottom - area;
  }
  setScrollOffset(target);
}

// ── 池子 ──
//
// `syncRows` 是 RecyclerView 的 `onLayoutChildren` 的对应物：按当前滚动位置
// 算出应该看见哪几行，把多余的回收、缺的造出来，并让每个行视图绑对行号。

ViewPtr ListView::buildRow(int index) {
  ViewPtr view;
  if (!spare_.empty()) {
    view = spare_.back();
    spare_.pop_back();
    View::add(view);
  } else {
    view = rowFactory ? rowFactory(index) : createRowView(index);
    if (!view) return ViewPtr();
    View::add(view);
  }
  // 行视图的尺寸由列表决定：行高是列表的属性，一个行视图不该能改变它。
  view->x = 0;
  view->y = 0;
  view->width = kMatchSize;
  view->height = rowHeight;
  view->marginLeft = 0;
  view->marginRight = 0;
  view->marginTop = 0;
  view->marginBottom = 0;
  return view;
}

void ListView::bindRow(const ViewPtr& view, int index) {
  if (!view) return;
  boundRows_[view.get()] = index;
  const Value item = itemImpl(index);
  bindRowView(view, index, item);
  if (rowBinder) rowBinder(view, index, item);
  // 行号换了，行视图里的内容也换了：让它的测量作废。
  view->requestLayout();
}

void ListView::releaseRow(const ViewPtr& view) {
  if (!view) return;
  const auto at = boundRows_.find(view.get());
  if (at != boundRows_.end()) {
    recycleRowView(view, at->second);
    if (rowRecycler) rowRecycler(view, at->second);
    boundRows_.erase(at);
  }
  View::remove(view);
  // 放回空闲池而不是丢掉：下次滚回来时直接复用，不再走一次工厂。
  spare_.push_back(view);
}

void ListView::syncRows() {
  const int count = rowCountImpl();
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0 || count <= 0) {
    // 没有数据（或行高为 0）：池子整个清空，否则会留下一屏旧行视图。
    const std::vector<ViewPtr> stale = holders_;
    for (const ViewPtr& view : stale) releaseRow(view);
    holders_.clear();
    return;
  }

  const int area = viewportHeight();
  const int first = std::max(0, scrollOffset() / rowPixels - 1);
  const int last = std::min(count - 1, (scrollOffset() + area) / rowPixels + 1);
  // `first` 必须不大于 `last`：内容高度为 0（还没排布过）时 `last` 可能是
  // -1，而 `first` 是 0。位图的跨度按 `last - first + 1` 分配，负数就是
  // 一次越界写——症状是「窗口开着的某一帧突然消失」。
  if (last < first) return;
  // ── 第一步：把窗口外的回收 ──
  //
  // 先算好要留下的，再统一挪：边遍历 `holders_` 边 `releaseRow`（它会改
  // `holders_`）是典型的迭代器失效。
  std::vector<ViewPtr> keep;
  std::vector<ViewPtr> drop;
  keep.reserve(holders_.size());
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at != boundRows_.end() && at->second >= first && at->second <= last) {
      keep.push_back(view);
    } else {
      drop.push_back(view);
    }
  }
  for (const ViewPtr& view : drop) releaseRow(view);
  holders_.swap(keep);

  // ── 第二步：把新进窗口的行补上 ──
  //
  // 用一张「已绑行号」的位图找空位，而不是每次线性扫 `holders_`：一行一条
  // 数据时线性扫是 O(行数²)，几万行下会卡住一帧。
  const int span = last - first + 1;
  std::vector<char> taken(static_cast<std::size_t>(span), 0);
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at == boundRows_.end()) continue;
    const int slot = at->second - first;
    if (slot >= 0 && slot < span) taken[static_cast<std::size_t>(slot)] = 1;
  }
  for (int row = first; row <= last; ++row) {
    const int slot = row - first;
    if (taken[static_cast<std::size_t>(slot)] != 0) continue;
    ViewPtr view = buildRow(row);
    if (!view) break;
    holders_.push_back(view);
    bindRow(view, row);
  }
}

ViewPtr ListView::rowViewAt(int index) const {
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at != boundRows_.end() && at->second == index) return view;
  }
  return ViewPtr();
}

void ListView::notifyDataSetChanged() {
  if (selected >= rowCountImpl()) selected = -1;
  // 条数或内容变了：行视图要重绑，所以先全部回收再排一次。
  //
  // 不做「只重绑可见那几个」的增量：脚本改的是自己的数据，库这边完全判断
  // 不出哪几条变了（适配器只回答「第 n 条是什么」，没有版本号）。全量回收的
  // 代价是一屏十几个行视图的绑定，比「猜错了漏更新」便宜。
  const std::vector<ViewPtr> stale = holders_;
  for (const ViewPtr& view : stale) releaseRow(view);
  holders_.clear();
  requestLayoutInternal();
}

// ── 布局 ──

// 基类 `ScrollView::layoutChildren` 算的是「子视图外接矩形」，对池子不适用：
// 池子里只有可见那几条，内容高度由 `contentHeight()` 回答。
void ListView::layoutChildren(const Rect& content) {
  (void)content;
  // 数据可能凭空变少（`notify()` 之后条数缩了）：先把滚动量夹回合法范围。
  //
  // 基类 `ScrollView::layoutChildren` 里本来有那么一句，但列表覆写了它。
  // 漏掉的症状是「缩表时崩溃」——`first` 会算到 `last` 之后，池子的跨度成为
  // 负数，按它分配位图就是一次越界写。
  setScrollOffset(scrollOffset());
  syncRows();
  const int rowPixels = scale(rowHeight);
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at == boundRows_.end()) continue;
    const Rect rect = rowRect(at->second);
    // 行视图的 `x` 由 `bindRowView` 给（树的缩进），这里只确定纵向与右边界。
    const int left = rect.left + scale(view->x);
    view->layout(Rect{left, rect.top, rect.right, rect.top + rowPixels});
  }
}

Size ListView::measureSelf(const Size& available) {
  const int rows = rowCountImpl();
  return Size{available.width > 0 ? available.width : 160,
              rows > 0 ? rows * scale(rowHeight) : scale(rowHeight)};
}

// ── 绘制 ──

void ListView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int rowPixels = scale(rowHeight);
  if (rowPixels <= 0) return;

  // 选中 / 悬停底色画在行视图**下面**：行视图是使用者定义的，它自己的底色
  // 优先（一个不透明的卡片会盖住选中色，那是使用者说的）。
  //
  // 悬停用内缩的药丸、选中用整行铺满：两个状态要一眼分得清「选中的是这一行」
  // 与「鼠标在这一行上」。树共用这一层，所以两者不会再各画一套。
  canvas.pushClip(all);
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at == boundRows_.end()) continue;
    const int row = at->second;
    const Rect box = rowRect(row);
    if (row == selected) {
      canvas.fillRect(box, t.selBg);
    } else if (row == hoverRow_) {
      const Rect pill = box.inset(scale(4), scale(2), scale(4), scale(2));
      if (!pill.isEmpty()) canvas.fillRoundRect(pill, scale(5), t.hover);
    }
  }
  canvas.popClip();
}

// ── 交互 ──

void ListView::onRowPressed(int row, int windowX, int windowY) {
  (void)row;
  (void)windowX;
  (void)windowY;
}

void ListView::onRowReleased(int row, int windowX, int windowY) {
  (void)windowX;
  (void)windowY;
  if (!enabled || row < 0) return;
  if (row >= rowCountImpl()) return;
  if (row != selected) {
    selected = row;
    ensureSelectedVisible();
    invalidate();
    if (onSelect) onSelect(Value(static_cast<long long>(selected)));
  } else if (onActivate) {
    // 再点一次同一行 = 激活（双击的等价物）。为什么不接双击：本库的鼠标
    // 消息没有「第几次点击」，而两次单击的间隔在脚本层也判断不了。
    onActivate(Value(static_cast<long long>(selected)));
  }
}

bool ListView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  // 先给滚动条：点在滑块或轨道上就由基类处理，不该顺带选中一行。
  if (scrollBarMouseDown(windowX, windowY)) return true;
  const int row = rowAt(windowX, windowY);
  pressedRow_ = row;
  pressed = true;
  onRowPressed(row, windowX, windowY);
  invalidate();
  return true;
}

bool ListView::dispatchMouseUp(int windowX, int windowY) {
  // 松开时先问「是不是在结束一次滚动条拖动」。
  const bool wasDragging = scrollBarMouseUp();
  bool handled = View::dispatchMouseUp(windowX, windowY);
  if (wasDragging) handled = true;
  const int wasPressed = pressedRow_;
  const int row = rowAt(windowX, windowY);
  pressedRow_ = -1;
  // 只在「按下与松开落在同一行」时成立：拖出去再松手是取消。
  if (!wasDragging && row >= 0 && row == wasPressed) {
    onRowReleased(row, windowX, windowY);
  }
  invalidate();
  return handled || wasPressed >= 0;
}

// ── 键盘 ──

void ListView::moveSelection(int next) {
  const int count = rowCountImpl();
  if (count <= 0) return;
  next = std::max(0, std::min(count - 1, next));
  if (next == selected) return;
  selected = next;
  ensureSelectedVisible();
  invalidate();
  if (onSelect) onSelect(Value(static_cast<long long>(selected)));
}

bool ListView::dispatchKey(const std::string& key) {
  if (!focused || rowCountImpl() == 0) return false;
  if (key == "Up" || key == "Down") {
    moveSelection(selected + (key == "Up" ? -1 : 1));
    return true;
  }
  if (key == "Home" || key == "End") {
    moveSelection(key == "Home" ? 0 : rowCountImpl() - 1);
    return true;
  }
  if (key == "Return") {
    if (onActivate && selected >= 0) {
      onActivate(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  return false;
}

// ── 悬停 ──

void ListView::dispatchMouseMove(int windowX, int windowY) {
  // 交给 `ScrollView`：滚动条的显隐、滑块加粗、拖拽都在那一层（见那里的
  // 注释——子类若调 `View::` 会整条跳过，症状是「列表有滚动条、树没有」）。
  ScrollView::dispatchMouseMove(windowX, windowY);
  // 拖滚动条时不算悬停在某一行上：那一行的药丸会跟着指针上下翻页。
  if (!absoluteBounds().contains(windowX, windowY) || !enabled) {
    if (hoverRow_ >= 0) {
      hoverRow_ = -1;
      invalidate();
    }
    return;
  }
  const int row = rowAt(windowX, windowY);
  if (row != hoverRow_) {
    hoverRow_ = row;
    invalidate();
  }
}

void ListView::dispatchMouseLeave() {
  ScrollView::dispatchMouseLeave();
  if (hoverRow_ >= 0) {
    hoverRow_ = -1;
    invalidate();
  }
}

// ── 属性 ──

bool ListView::setProperty(const std::string& name, const Value& value) {
  if (name == "items") {
    items.clear();
    if (value.type() == Value::Type::kList) {
      for (const Value& item : value.asList()) items.push_back(item.toString());
    } else if (!value.isNone()) {
      items.push_back(value.toString());
    }
    // 设了 items 就清掉适配器：两者并存时「哪一个是真相」会有两个答案，
    // 而症状是「改了 items 显示的还是旧数据」。
    countSource = nullptr;
    itemSource = nullptr;
    if (selected >= rowCountImpl()) selected = -1;
    ensureSelectedVisible();
    notifyDataSetChanged();
    return true;
  }
  if (name == "selected") {
    const int next = static_cast<int>(value.toInt());
    if (next < -1 || next >= rowCountImpl()) {
      diagnose("ui: list.selected 超出范围（" + std::to_string(next) + "）");
      return true;
    }
    if (next != selected) {
      selected = next;
      ensureSelectedVisible();
      invalidate();
      if (onSelect) onSelect(Value(static_cast<long long>(selected)));
    }
    return true;
  }
  if (name == "row_height") {
    rowHeight = std::max(1, static_cast<int>(value.toInt()));
    notifyDataSetChanged();
    return true;
  }
  if (name == "pad_x") {
    listPadX = std::max(0, static_cast<int>(value.toInt()));
    notifyDataSetChanged();
    return true;
  }
  return ScrollView::setProperty(name, value);
}

Value ListView::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "row_height") return Value(static_cast<long long>(rowHeight));
  if (name == "count") return Value(static_cast<long long>(rowCountImpl()));
  // 此刻真正存在的行视图数。这是「回收真的发生了」唯一的脚本可见证据：
  // 一万条数据下它必须远小于 count。
  if (name == "live_rows") {
    return Value(static_cast<long long>(holders_.size()));
  }
  // `text` 读回来是当前选中行：脚本写 `print(lst.text)` 比 `lst.items[lst.selected]`
  // 自然，而后者在都没有选中时会下标越界。
  if (name == "text") {
    if (selected < 0 || selected >= rowCountImpl()) return Value("");
    const Value item = itemImpl(selected);
    return item.isNone() ? Value("") : Value(item.toString());
  }
  return ScrollView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
