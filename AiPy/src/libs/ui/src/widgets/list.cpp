// `RecyclerView`：按可见窗口回收复用项视图；`ListView` 只决定「一项长什么样」。
//
// ── 为什么回收池在这一层，而不在 `ListView` ──
//
// 回收与轴向没有关系：一屏能看见几个，就只需要几个。早先池子长在列表里，
// 于是「横向列表」只能靠 `ScrollView` 拼一个横排容器——内容一多就得整排都
// 建出来，回收那套完全用不上。池子上移之后，横向与纵向是同一份代码，只差
// 三处几何（主轴长度、交叉轴长度、主轴坐标怎么算）。
//
// ── 为什么名字还带 row ──
//
// `rowCount` / `rowRect` / `live_rows` 已经是公开约定（示例、测试、文档都
// 在用）。横向时「一行」读起来别扭，但换一套名字意味着同一件事有两个叫法，
// 使用者得在「列表的行」与「列表的项」之间来回翻译。轴向是属性，词表不变。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <string>
#include <vector>

namespace aipy {
namespace ui {

namespace {

// 悬停高亮的内缩量（相对项框）。
//
// ── 为什么两个方向都是 0 ──
//
// 纵向列表的「交叉轴」是宽度：早先左右各缩 4px，画出来是一条比列表窄一圈
// 的药丸，左右两边露出列表底色——看起来像「高亮没对齐列表」，而它每行都
// 一样宽，用户第一眼就会注意那条缝。资源管理器的悬停是一条**通栏**横带，
// 这里照它的样子来。
//
// 主轴（纵向列表里是高度）也铺满整行：悬停与选中的底色高度必须一致，
// 否则同一行在两种状态间切换时底色会上下跳 2px（22px ↔ 18px），看起来
// 像两套控件。相邻行同时悬停只可能有一行（指针只在一行上），不需要
// 额外内缩来区分。
constexpr int kHoverInsetMain = 0;
constexpr int kHoverInsetCross = 0;

}  // namespace

// ── RecyclerView ──

RecyclerView::RecyclerView() {
  rowHeight = 30;
  listPadX = 12;
  minHeight = 0;
}

// ── 数据源 ──

int RecyclerView::rowCountImpl() const {
  // 适配器优先：两者都给时以它为真相，避免「items 与 count 各说一套」。
  if (countSource) return std::max(0, countSource());
  return static_cast<int>(items.size());
}

int RecyclerView::rowCount() const { return rowCountImpl(); }

Value RecyclerView::itemImpl(int index) const {
  if (index < 0 || index >= rowCountImpl()) return Value();
  if (itemSource) return itemSource(index);
  if (index < static_cast<int>(items.size())) {
    return Value(items[static_cast<std::size_t>(index)]);
  }
  return Value();
}

Value RecyclerView::itemAt(int index) const { return itemImpl(index); }

// ── 轴向几何 ──
//
// `horizontal()` 在头文件里内联（只是一次枚举比较）。

int RecyclerView::itemPitch() const { return scale(std::max(1, rowHeight)) + scale(rowGap); }

int RecyclerView::itemExtentHint(int index) const {
  (void)index;
  return scale(rowHeight);
}

// 交叉轴上每项占多长：列表是整条，网格是 `crossExtent / columns`。
//
// 这是网格与列表**唯一**的几何差别——主轴仍是「一排接一排」地排队，只是
// 一排里装得下几项。所以没有第二个池子、没有第二套轴向代码：`columns()`
// 为 1 时下面每一处都和加网格之前逐字节相同。
int RecyclerView::cellExtent() const {
  const int cols = std::max(1, columns());
  const int total = crossExtent();
  return cols <= 1 ? total : total / cols;
}

int RecyclerView::mainViewport() const {
  return horizontal() ? viewportWidth() : viewportHeight();
}

int RecyclerView::crossExtent() const {
  // 纵向列表：一行铺满视口宽（滚动条是浮层，不让位）；横向列表：一项铺满
  // 视口高，项之间靠主轴排列。
  return horizontal() ? viewportHeight() : viewportWidth();
}

int RecyclerView::itemMainPos(int index) const {
  // `itemPitch` 用统一的 `rowHeight` 算，而不是逐项累加 `itemExtentHint`：
  // 拖动滚动条时位置要能 O(1) 算出来（滑块位置与项位置必须用同一个公式，
  // 否则拖到一半项会跳）。子类若要有更高的项，覆写 `itemExtentHint` 只能
  // 改变窗口的取整，不影响主轴排布——那是有意的取舍：变高会让「第 n 项在
  // 哪里」变成一次前缀和，而滚动条需要一个闭式解。
  //
  // 网格里「第 n 项」的主轴位置由它所在的**排**决定：一排 `columns` 项共用
  // 同一个主轴起点。多出来的那个除法就是网格的全部代价，闭式解仍然成立。
  return (index / std::max(1, columns())) * itemPitch();
}

int RecyclerView::mainCoordOf(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  const Rect area = viewportRect();
  const int origin = horizontal() ? abs.left + area.left : abs.top + area.top;
  const int at = horizontal() ? windowX : windowY;
  return at - origin;
}

int RecyclerView::crossCoordOf(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  const Rect area = viewportRect();
  return horizontal() ? windowY - (abs.top + area.top) : windowX - (abs.left + area.left);
}

// ── 项视图 ──

void RecyclerView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  (void)index;
  if (!view) return;
  view->text = item.isNone() ? std::string() : item.toString();
}

void RecyclerView::recycleRowView(const ViewPtr& view, int index) {
  (void)view;
  (void)index;
}

// 内容的**主轴长度**。纵向是高度、横向是宽度——`ScrollView` 的两个方向
// 各问一个函数，所以这里按轴向分发一次。
//
// 网格里主轴长度按**排数**算，不是按项数：一排 `columns` 项只占一行高。
// 用项数算的症状是「最后几排滚不到」——滚动范围比内容长出一截，滚到底
// 还有一大片空白。
int RecyclerView::contentHeight() const {
  const int rows = rowsCount();
  const int total = rows * itemPitch();
  // 横向列表的纵向内容就是视口高：项铺满了交叉轴，纵向没有东西可滚。
  if (horizontal()) return viewportHeight();
  return total;
}

int RecyclerView::contentWidth() const {
  // 纵向：内容宽度就是视口宽（横向滚动没有意义，项本来就铺满）；横向：
  // 主轴是宽度，内容长度等于 itemPitch × 排数。
  if (!horizontal()) return viewportWidth();
  return rowsCount() * itemPitch();
}

int RecyclerView::rowsCount() const {
  const int count = rowCountImpl();
  const int cols = std::max(1, columns());
  if (count <= 0) return 0;
  return (count + cols - 1) / cols;
}

int RecyclerView::wheelStep() const {
  // 一格滚三项：一项太慢、一屏太快。
  return std::max(1, rowHeight) * 3;
}

// 基类的 `onScrollChanged` 会 `Window::requestLayout()`，对列表同样正确：
// 项视图的位置含滚动量。
void RecyclerView::onScrollChanged() { requestLayoutInternal(); }

void RecyclerView::requestLayoutInternal() {
  if (Window* host = window()) host->requestLayout();
  invalidate();
}

Rect RecyclerView::rowRect(int index) const {
  // 项从**视口**左上角起算：列表的 `padding` 是内缩，项不该压在上面。
  //
  // 交叉轴：纵向列表里项铺满视口宽（滚动条是浮层，不让位）；横向列表里项
  // 铺满视口高。网格里则按 `columns` 均分交叉轴——每项的交叉轴长度是
  // `cellExtent()`，它在排内的位置由 `index % columns` 决定。
  //
  // 主轴：起点减滚动量，长度是 `rowHeight`（不含 gap）；网格里同一排的所有
  // 项共用这个起点（`itemMainPos` 已经按排算好）。
  const Rect area = viewportRect();
  const int cols = std::max(1, columns());
  const int extent = scale(std::max(1, rowHeight));
  const int start = itemMainPos(index) - mainOffset();
  const int cross = cellExtent();
  const int slot = index % cols;
  if (horizontal()) {
    const int top = area.top + cross * slot;
    const int left = area.left + start;
    return Rect{left, top, left + extent, top + cross};
  }
  const int left = area.left + cross * slot;
  const int top = area.top + start;
  return Rect{left, top, left + cross, top + extent};
}

int RecyclerView::rowAt(int windowX, int windowY) const {
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return -1;
  const Rect area = viewportRect();
  const int main = mainCoordOf(windowX, windowY);
  if (main < 0) return -1;
  if (main >= mainViewport()) return -1;
  const int cross = crossCoordOf(windowX, windowY);
  if (cross < 0) return -1;
  if (cross >= crossExtent()) return -1;
  const int pitch = itemPitch();
  if (pitch <= 0) return -1;
  const int cols = std::max(1, columns());
  const int row = (main + mainOffset()) / pitch;
  if (row < 0) return -1;
  const int index = row * cols + cross / std::max(1, cellExtent());
  if (index < 0 || index >= rowCountImpl()) return -1;
  // 落在 gap 里不算命中：否则点两项之间的空隙也会选中。
  const int within = (main + mainOffset()) % pitch;
  if (within >= scale(std::max(1, rowHeight))) return -1;
  // 交叉轴上落在格子的留白里（`cellExtent` 除不尽时最后一格会短一点）不算。
  if (cross / std::max(1, cellExtent()) >= cols) return -1;
  return index;
}

void RecyclerView::ensureSelectedVisible() {
  // `selected` 是数据下标；子类可能另有含义，所以让子类覆写时自己算。这里
  // 只负责「把第 selected 项滚进视口」。
  const int count = rowCountImpl();
  if (selected < 0 || selected >= count) return;
  const int extent = scale(std::max(1, rowHeight));
  if (extent <= 0) return;
  const int area = mainViewport();
  // 还没排布过（主轴长度未知）时只保证非负，不决定滚多远。
  //
  // 早先这里照常算：`content - all.length()` 在长度为 0 时等于整份内容，
  // 于是「布局之前设一次 selected」会把滚动量设成**最末尾**的那个位置。
  // 布局之后没人再纠正它，症状是列表从头显示却点到别的项——`rowAt` 用的
  // 是加上滚动量的坐标，两者对不上。
  if (area <= 0) {
    setMainOffset(0);
    return;
  }
  // 用 `itemMainPos` 而不是 `selected * itemPitch`：网格里同一排的项共用
  // 一个主轴起点，乘下标会把第 2 项算到第二排上去，于是「选中第 2 项却滚到
  // 第 2 排」——画面里能看到它，但它不在应有的位置。
  const int start = itemMainPos(selected);
  const int end = start + extent;
  int target = mainOffset();
  if (start < target) {
    target = start;
  } else if (end > target + area) {
    target = end - area;
  }
  setMainOffset(target);
}

// ── 池子 ──
//
// `syncRows` 是 RecyclerView 的 `onLayoutChildren` 的对应物：按当前滚动位置
// 算出应该看见哪几项，把多余的回收、缺的造出来，并让每个项视图绑对下标。

ViewPtr RecyclerView::buildRow(int index) {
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
  // 项视图的位置与主轴长度由列表决定：项长是列表的属性（它要算滚多远、
  // 滑块多长），一个项视图不该能改变它。
  view->x = 0;
  view->y = 0;
  view->marginLeft = 0;
  view->marginRight = 0;
  view->marginTop = 0;
  view->marginBottom = 0;
  if (horizontal()) {
    // 横向：宽度是项长；高度是交叉轴上一格的长度（列表里那是整个视口高）。
    view->width = rowHeight;
    view->height = columns() > 1 ? cellExtent() : kMatchSize;
  } else {
    // 纵向：高度是项长；宽度是交叉轴上一格的宽度。列表里一格就是整条。
    view->width = columns() > 1 ? cellExtent() : kMatchSize;
    view->height = rowHeight;
  }
  // ── 交叉轴尺寸必须是「确定值」，不能留给模板自己 ──
  //
  // 网格里每一格的宽 = `cellExtent()`，而模板常常写 `width="match"`
  // （`row.xml` 就是这样，它本来是给 200px 宽的横向列表用的）。`match` 在
  // 网格里会继续向父容器要宽度，测出来的是整条视口宽，于是三列的内容互相
  // 叠在一起——用户看到的是「项都挤在一起、显示不完整」。
  //
  // 为什么在 `bindRow` 之后再定一次而不是这里一次到位：`bindRowView` 会把
  // 树的行视图 `x`/`width` 改掉（缩进是树的骨架），那是**有意的**覆写。所以
  // 这里只记下「这一项应有的交叉轴长度」，布局时再按子类的说法夹一次。
  return view;
}

void RecyclerView::bindRow(const ViewPtr& view, int index) {
  if (!view) return;
  const int payload = binderIndex(index);
  boundRows_[view.get()] = index;
  const Value item = itemImpl(index);
  bindRowView(view, index, item);
  if (rowBinder) rowBinder(view, payload, item);
  // 下标换了，项视图里的内容也换了：让它的测量作废。
  view->requestLayout();
}

void RecyclerView::releaseRow(const ViewPtr& view) {
  if (!view) return;
  const auto at = boundRows_.find(view.get());
  if (at != boundRows_.end()) {
    const int payload = binderIndex(at->second);
    recycleRowView(view, at->second);
    if (rowRecycler) rowRecycler(view, payload);
    boundRows_.erase(at);
  }
  View::remove(view);
  // 放回空闲池而不是丢掉：下次滚回来时直接复用，不再走一次工厂。
  spare_.push_back(view);
}

void RecyclerView::syncRows() {
  const int count = rowCountImpl();
  const int pitch = itemPitch();
  if (pitch <= 0 || count <= 0) {
    // 没有数据（或项长为 0）：池子整个清空，否则会留下一屏旧项视图。
    const std::vector<ViewPtr> stale = holders_;
    for (const ViewPtr& view : stale) releaseRow(view);
    holders_.clear();
    return;
  }

  const int area = mainViewport();
  // 视口对应的**排**范围（-1/+1 是两端各一个缓冲）。网格里一排装 `columns`
  // 项，所以排范围要再乘回 `columns` 才是 item 下标范围——直接用排号当下标
  // 的症状是「网格只显示了第一列」。
  const int cols = std::max(1, columns());
  const int firstRow = std::max(0, mainOffset() / pitch - 1);
  const int lastRow = std::min(rowsCount() - 1, (mainOffset() + area) / pitch + 1);
  const int first = firstRow * cols;
  const int last = std::min(count - 1, (lastRow + 1) * cols - 1);
  // `first` 必须不大于 `last`：内容长度为 0（还没排布过）时 `last` 可能是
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

  // ── 第二步：把新进窗口的项补上 ──
  //
  // 用一张「已绑下标」的位图找空位，而不是每次线性扫 `holders_`：一项一条
  // 数据时线性扫是 O(项数²)，几万项下会卡住一帧。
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

ViewPtr RecyclerView::rowViewAt(int index) const {
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at != boundRows_.end() && at->second == index) return view;
  }
  return ViewPtr();
}

void RecyclerView::notifyDataSetChanged() {
  // 越界检查必须让子类自己回答，不能直接比 `rowCountImpl()`。
  //
  // 列表里两者相同，树里不同：`rowCountImpl()` 是**可见行数**（折叠会变小），
  // 而 `selected` 是 **items 下标**（数据里有多少条就多大）。用可见行数去夹
  // items 下标时，只要折起一支子树、可见行数掉到选中下标之下，选中项就会被
  // 判成越界、当场清成 -1——症状正是「点开/收起目录要再点一次」：第一次点击
  // 展开了子树、同时也把选中清了，脚本的回调看到「没选中」于是不动。
  if (selected >= 0 && !selectionStillValid()) selected = -1;
  // 条数或内容变了：项视图要重绑，所以先全部回收再排一次。
  //
  // 不做「只重绑可见那几个」的增量：脚本改的是自己的数据，库这边完全判断
  // 不出哪几条变了（适配器只回答「第 n 条是什么」，没有版本号）。全量回收的
  // 代价是一屏十几个项视图的绑定，比「猜错了漏更新」便宜。
  const std::vector<ViewPtr> stale = holders_;
  for (const ViewPtr& view : stale) releaseRow(view);
  holders_.clear();
  // 数据重绑后旧的可见行号不再指向同一项：悬停态必须清掉，否则下一帧
  // 会把行内操作按钮画在错的一行上，而且指针没动时不会重新触发 on_hover。
  const bool hadHover = hoverRow_ >= 0;
  hoverRow_ = -1;
  if (hadHover && onHover) onHover(Value(static_cast<long long>(-1)));
  requestLayoutInternal();
}

// ── 布局 ──

// 基类 `ScrollView::layoutChildren` 算的是「子视图外接矩形」，对池子不适用：
// 池子里只有可见那几条，内容长度由 `contentHeight()` 回答。
void RecyclerView::layoutChildren(const Rect& content) {
  (void)content;
  // 数据可能凭空变少（`notify()` 之后条数缩了）：先把滚动量夹回合法范围。
  //
  // 基类 `ScrollView::layoutChildren` 里本来有那么一句，但列表覆写了它。
  // 漏掉的症状是「缩表时崩溃」——`first` 会算到 `last` 之后，池子的跨度成为
  // 负数，按它分配位图就是一次越界写。
  setMainOffset(mainOffset());
  syncRows();
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at == boundRows_.end()) continue;
    const Rect rect = rowRect(at->second);
    // 项视图的 `x` 由 `bindRowView` 给（树的缩进）：纵向时它把左边界往里推
    // （行仍然铺满到视口右边），横向时整项沿主轴平移。
    const int shift = scale(view->x);
    if (horizontal()) {
      view->layout(Rect{rect.left + shift, rect.top, rect.right + shift, rect.bottom});
    } else {
      view->layout(Rect{rect.left + shift, rect.top, rect.right, rect.bottom});
    }
  }
}

Size RecyclerView::measureSelf(const Size& available) {
  // 主轴长度按**排**算（网格里一排装 `columns` 项），不是按项数：用项数
  // 量出来的网格会比画出来的高 `columns` 倍。
  const int rows = rowsCount();
  const int total = rows > 0 ? rows * itemPitch() : itemPitch();
  // 横向列表的「自然尺寸」在主轴上，纵向在高度上：`wrap` 时量出来的应当
  // 是「这些项排下来有多长」，否则放进横排容器里会塌成 0。
  if (horizontal()) {
    return Size{total > 0 ? total : scale(rowHeight),
                available.height > 0 ? available.height : scale(rowHeight)};
  }
  return Size{available.width > 0 ? available.width : 160,
              total > 0 ? total : scale(rowHeight)};
}

// ── 绘制 ──

void RecyclerView::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int extent = scale(std::max(1, rowHeight));
  if (extent <= 0) return;
  // 每帧重算：没有选中项（或选中项滚出视口）时必须是 -1，而不是留着上一帧
  // 那个行号。
  selectedRowPainted_ = -1;

  // 选中 / 悬停底色画在项视图**下面**：项视图是使用者定义的，它自己的底色
  // 优先（一个不透明的卡片会盖住选中色，那是使用者说的）。
  //
  // 悬停用内缩的药丸、选中用整项铺满：两个状态要一眼分得清「选中的是这一
  // 项」与「鼠标在这一项上」。树共用这一层，所以两者不会再各画一套。
  canvas.pushClip(all);
  for (const ViewPtr& view : holders_) {
    const auto at = boundRows_.find(view.get());
    if (at == boundRows_.end()) continue;
    const int row = at->second;
    const Rect box = rowRect(row);
    // 选中状态的比较必须走 `binderIndex`（行号 → 数据下标）。
    //
    // 列表里两者相同，树里不同：`selected` 对树存的是 **items 下标**，而
    // 这里的 `row` 是可见行号。折叠一次之后两套下标就分叉，于是高亮落在
    // 错误的那一行上——用户报的「点对了行、选中的底色却在别的行」。状态
    // 一直是对的（点击走的是 items 下标），错的只是「这一行该不该高亮」。
    //
    // `hoverRow_` 反过来是**可见行号**（`rowAt` 的结果），所以它直接比。
    if (binderIndex(row) == selected) {
      // 记下这一帧真正铺了选中色的行。脚本层没有截图能力，而「selected
      // 是对的、底色画在别处」这种缺陷在状态里完全看不出来——只有「这一帧
      // 落在哪」能断言。与 `icon_box` / `text_box` 是同一条思路。
      selectedRowPainted_ = row;
      canvas.fillRect(box, t.selBg);
    } else if (row == hoverRow_) {
      // ── 悬停高亮铺满列表的整个宽度 ──
      //
      // 不用 `rowRect` 的横向范围：它从 `viewportRect()` 起算，而后者扣掉了
      // 列表的 `pad_x`。于是高亮左右各差一个 padding（AiZip 是 12px），
      // 画面上就是「高亮比列表窄一圈、两边各露一条白」。
      //
      // 资源管理器里悬停是一条通栏横带，这里照它的样子：横向从控件内框的
      // 左右边缘起，纵向与选中项一样铺满整行（`kHoverInsetMain = 0`）。
      const int along = scale(horizontal() ? kHoverInsetCross : kHoverInsetMain);
      const int across = scale(horizontal() ? kHoverInsetMain : kHoverInsetCross);
      const Rect band = horizontal()
                            ? box.inset(along, across, along, across)
                            : box.inset(across, along, across, along);
      Rect pill = band;
      if (!horizontal()) {
        // 纵向列表：整行宽度都用，不跟 pad_x 走。
        const Rect frame = contentRect();
        pill = Rect{frame.left, band.top, frame.right, band.bottom};
      }
      if (!pill.isEmpty()) {
        // 交叉轴上不内缩（通栏）时用直角：圆角在一条贴边的横带上会把四个角
        // 各切掉一小块，看起来像「高亮比行窄一点」。缩进时才需要圆角把药丸
        // 与周围分开。
        if (across > 0) {
          canvas.fillRoundRect(pill, scale(5), t.hover);
        } else {
          canvas.fillRect(pill, t.hover);
        }
      }
    }
  }
  canvas.popClip();
}

// ── 交互 ──

void RecyclerView::onRowPressed(int row, int windowX, int windowY) {
  (void)row;
  (void)windowX;
  (void)windowY;
}

void RecyclerView::onRowReleased(int row, int windowX, int windowY) {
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
    // 再点一次同一项 = 激活（双击的等价物）。为什么不接双击：本库的鼠标
    // 消息没有「第几次点击」，而两次单击的间隔在脚本层也判断不了。
    onActivate(Value(static_cast<long long>(selected)));
  }
}

bool RecyclerView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  // 先给滚动条：点在滑块或轨道上就由基类处理，不该顺带选中一项。
  if (scrollBarMouseDown(windowX, windowY)) return true;
  // 行内交互控件（例如右侧的 + / − 操作按钮）优先接住按下：否则列表会
  // 先开始拖拽 / 选中，按钮永远收不到 click。
  for (auto it = holders_.rbegin(); it != holders_.rend(); ++it) {
    if ((*it)->dispatchMouseDown(windowX, windowY)) return true;
  }
  const int row = rowAt(windowX, windowY);
  pressedRow_ = row;
  pressed = true;
  // 记下起点：后面若移动超过阈值就转成往外拖，否则仍按普通点击处理。
  if (row >= 0 && onDragStart) {
    dragArmed_ = true;
    dragRow_ = row;
    dragStartX_ = windowX;
    dragStartY_ = windowY;
  }
  onRowPressed(row, windowX, windowY);
  invalidate();
  return true;
}

bool RecyclerView::dispatchMouseUp(int windowX, int windowY) {
  // 一次按下以抬起结束，无论有没有转成拖拽都要撤掉待命状态。
  dragArmed_ = false;
  dragRow_ = -1;
  // 松开时先问「是不是在结束一次滚动条拖动」。
  const bool wasDragging = scrollBarMouseUp();
  bool handled = View::dispatchMouseUp(windowX, windowY);
  if (wasDragging) handled = true;
  const int wasPressed = pressedRow_;
  const int row = rowAt(windowX, windowY);
  pressedRow_ = -1;
  // 只在「按下与松开落在同一项」时成立：拖出去再松手是取消。
  if (!wasDragging && row >= 0 && row == wasPressed) {
    onRowReleased(row, windowX, windowY);
  }
  invalidate();
  return handled || wasPressed >= 0;
}

// 双击 = 「再点一次同一项」。
//
// ── 为什么列表要覆写，而 `View` 的默认实现不够 ──
//
// 窗口类注册了 `CS_DBLCLKS`（双击标题栏最大化要用它），于是系统会把**第二次
// 点击**改判成 `WM_LBUTTONDBLCLK`，**不再发 `WM_LBUTTONDOWN`**。`View` 的默认
// 实现把 DBLCLK 当成一次完整点击（按下 + 松开），那对「点击 = 松开时判定」的
// 控件（按钮、复选框）已经够了。
//
// 列表不够：它的动作在**按下**那一半（`onRowPressed`），松开那半只是个确认。
// 走默认实现时 `dispatchMouseUp` 会按可见行号去选中，而树的 `selected` 是
// items 下标——折叠之后两者错位，双击就会选中错的那一项。所以这里自己派发，
// 并且语义写成「再点一次同一行」，与 `onRowReleased` 里「再点一次 = 激活」
// 是同一条约定；树那边落到它的 `onRowPressed`（点已展开的节点 = 折叠）。
bool RecyclerView::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  if (scrollBarMouseDown(windowX, windowY)) return true;
  // 行内按钮双击按两次点击处理（第二次是 WM_LBUTTONDBLCLK，不走 DOWN）。
  for (auto it = holders_.rbegin(); it != holders_.rend(); ++it) {
    if ((*it)->dispatchDoubleClick(windowX, windowY)) return true;
  }
  const int row = rowAt(windowX, windowY);
  if (row < 0) return false;
  // 当成一次完整点击派发。`pressedRow_` 保持 -1：紧随其后的那条
  // `WM_LBUTTONUP` 不该再算一次「按下与松开落在同一项」。
  pressedRow_ = -1;
  onRowPressed(row, windowX, windowY);
  onRowReleased(row, windowX, windowY);
  invalidate();
  return true;
}

// ── 键盘 ──

void RecyclerView::moveSelection(int next) {
  const int count = rowCountImpl();
  if (count <= 0) return;
  next = std::max(0, std::min(count - 1, next));
  if (next == selected) return;
  selected = next;
  ensureSelectedVisible();
  invalidate();
  if (onSelect) onSelect(Value(static_cast<long long>(selected)));
}

bool RecyclerView::dispatchKey(const std::string& key) {
  if (!focused || rowCountImpl() == 0) return false;
  // 主轴方向上讲「前 / 后」，所以横向用左右键、纵向用上下键。另一对键也
  // 接住：一个横向列表被放在竖排容器里时，用户按↓的意图仍然是「下一项」。
  const bool back = key == "Up" || key == "Left";
  const bool forward = key == "Down" || key == "Right";
  if (back || forward) {
    moveSelection(selected + (back ? -1 : 1));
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

void RecyclerView::dispatchMouseMove(int windowX, int windowY) {
  // 按下某行后移动够远：转成往外拖。
  //
  // 阈值与系统拖动判定同一量级（约 4 个设计像素），点一下不会误触发。
  // 交给系统之后本次按下即告结束——拖拽期间鼠标由系统接管，我们收不到
  // 后续事件，所以待命状态必须清掉，免得松手时又走一遍抬起逻辑。
  if (dragArmed_) {
    const int threshold = (std::max)(2, scale(4));
    const int dx = windowX - dragStartX_;
    const int dy = windowY - dragStartY_;
    if (dx * dx + dy * dy >= threshold * threshold) {
      const int row = dragRow_;
      dragArmed_ = false;
      dragRow_ = -1;
      pressedRow_ = -1;
      pressed = false;
      // 拖之前先让这一行成为选中项：脚本回调读 `selected` 时不能还是旧的。
      const int item = binderIndex(row);
      if (selected != item) {
        selected = item;
        ensureSelectedVisible();
        if (onSelect) onSelect(Value(static_cast<long long>(selected)));
      }
      std::vector<std::string> paths;
      if (onDragStart) paths = onDragStart(row);
      if (!paths.empty() && window() != nullptr) {
        native::startFileDrag(window()->nativeHandle(), paths);
      }
      invalidate();
      return;
    }
  }
  // 交给 `ScrollView`：滚动条的显隐、滑块加粗、拖拽都在那一层（见那里的
  // 注释——子类若调 `View::` 会整条跳过，症状是「列表有滚动条、树没有」）。
  ScrollView::dispatchMouseMove(windowX, windowY);
  // 拖滚动条时不算悬停在某一项上：那一项的药丸会跟着指针翻页。
  if (!absoluteBounds().contains(windowX, windowY) || !enabled) {
    updateHoverRow(-1);
    return;
  }
  updateHoverRow(rowAt(windowX, windowY));
}

void RecyclerView::dispatchMouseLeave() {
  ScrollView::dispatchMouseLeave();
  updateHoverRow(-1);
}

void RecyclerView::updateHoverRow(int row) {
  if (row == hoverRow_) return;
  hoverRow_ = row;
  if (onHover) onHover(Value(static_cast<long long>(row)));
  invalidate();
}

void RecyclerView::cancelGesture() {
  ScrollView::cancelGesture();
  if (dragArmed_) {
    dragArmed_ = false;
    dragRow_ = -1;
    invalidate();
  }
}

// ── 属性 ──

bool RecyclerView::setProperty(const std::string& name, const Value& value) {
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
  if (name == "orientation") {
    // 轴向变了，项视图的主轴长度与交叉轴长度都要换一套：全部回收重建。
    //
    // **必须自己写成员**：这一支截住了赋值，`View::setProperty` 收不到，
    // 而 `orientation` 就在那一层——漏了它的症状是「设了横向、读回来还是
    // 纵向」，但几何却按横向算（几何读的是成员），两者矛盾。
    const Orientation next = value.toString() == "horizontal" ? Orientation::kHorizontal
                                                              : Orientation::kVertical;
    if (next != orientation) {
      orientation = next;
      // 换轴向之后原来的偏移属于另一个轴：横向容器里留着纵向的 `scroll`
      // 没有意义，反之亦然。
      setScrollOffset(0);
      setScrollOffsetX(0);
      notifyDataSetChanged();
      requestLayoutInternal();
    }
    return true;
  }
  // `scroll` 读写主轴：横向列表写 `scroll = 240` 就是「横向滚到 240」。
  // 为什么不让脚本自己选 `scroll` / `scroll_x`：同一个列表换个轴向就要改
  // 脚本，而「滚到第 n 项」与轴向无关。
  if (name == "scroll" || name == "scroll_y") {
    setMainOffset(static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "row_height") {
    rowHeight = std::max(1, static_cast<int>(value.toInt()));
    notifyDataSetChanged();
    return true;
  }
  if (name == "row_gap") {
    rowGap = std::max(0, static_cast<int>(value.toInt()));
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

Value RecyclerView::getProperty(const std::string& name) const {
  if (name == "items") {
    Value::List out;
    for (const std::string& item : items) out.push_back(Value(item));
    return Value::list(std::move(out));
  }
  if (name == "selected") return Value(static_cast<long long>(selected));
  if (name == "row_height") return Value(static_cast<long long>(rowHeight));
  if (name == "row_gap") return Value(static_cast<long long>(rowGap));
  if (name == "count") return Value(static_cast<long long>(rowCountImpl()));
  // `scroll` 读的是主轴（见 `setProperty` 那段）：横向列表里它就是横向偏移。
  if (name == "scroll" || name == "scroll_y") {
    return Value(static_cast<long long>(mainOffset()));
  }
  // 此刻真正存在的项视图数。这是「回收真的发生了」唯一的脚本可见证据：
  // 一万条数据下它必须远小于 count。
  if (name == "live_rows") {
    return Value(static_cast<long long>(holders_.size()));
  }
  // `text` 读回来是当前选中项：脚本写 `print(lst.text)` 比
  // `lst.items[lst.selected]` 自然，而后者在都没有选中时会下标越界。
  if (name == "text") {
    if (selected < 0 || selected >= rowCountImpl()) return Value("");
    const Value item = itemImpl(selected);
    return item.isNone() ? Value("") : Value(item.toString());
  }
  return ScrollView::getProperty(name);
}

// ── GridView ──
//
// 全部内容就是「交叉轴上一排装几项」。其余（池子、轴向、选中、滚动、适配器）
// 都在 `RecyclerView` 里——网格不是第二个控件，是列表的一个几何参数。

GridView::GridView() {
  // 网格的格通常比一行文字高：默认 90 高、6 的间距，视觉上才是「格子」而不是
  // 「一列被切成了三份」。
  rowHeight = 90;
  rowGap = 6;
  listPadX = 0;
}

Size GridView::measureSelf(const Size& available) {
  // 没有数据时也别塌成 0：网格的「自然尺寸」是「一排格子有多高」，写成 0 会让
  // 放进竖排容器里的空网格整块消失（与列表同一个理由）。
  const int pitch = itemPitch();
  if (horizontal()) {
    const int rows = rowsCount();
    return Size{rows > 0 ? rows * pitch : pitch,
                available.height > 0 ? available.height : scale(rowHeight)};
  }
  const int rows = rowsCount();
  return Size{available.width > 0 ? available.width : 160,
              rows > 0 ? rows * pitch : pitch};
}

ViewPtr GridView::createRowView(int index) {
  (void)index;
  auto label = std::make_shared<Label>();
  label->ellipsis = true;
  // 格子里文字居中：方格四周留白一样多，靠左会在每格堆出一条参差的左边。
  label->textAlign = 1;
  label->paddingLeft = 6;
  label->paddingRight = 6;
  return label;
}

void GridView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  (void)index;
  if (!view) return;
  view->text = item.isNone() ? std::string() : item.toString();
}

bool GridView::setProperty(const std::string& name, const Value& value) {
  if (name == "columns") {
    // 列数变了，交叉轴上的格子数跟着变：整池回收重建（项的宽高都变了）。
    const int next = static_cast<int>(value.toInt());
    const int clamped = next > 0 ? next : 1;
    if (clamped != columnCount) {
      columnCount = clamped;
      notifyDataSetChanged();
      requestLayoutInternal();
    }
    return true;
  }
  return RecyclerView::setProperty(name, value);
}

Value GridView::getProperty(const std::string& name) const {
  if (name == "columns") return Value(static_cast<long long>(columnCount));
  // 主轴上的排数（= ceil(count / columns)）。它与 `count` 不同，而滚动范围
  // 是按它算的——脚本断言「滚到底能看到最后一项」时需要的正是这个数。
  if (name == "rows") return Value(static_cast<long long>(rowsCount()));
  return RecyclerView::getProperty(name);
}

// ── ListView ──
//
// 这一层只决定「一项长什么样」：默认是一个自动省略的 `Label`，绑定就是把
// 文本写进去。轴向、回收池、选中、滚动全在 `RecyclerView` 里。

ListView::ListView() {
  // 一行文字的列表：纵向、行高 30 是最常见的形态，构造函数里给出默认值。
  // 轴向用基类 `View::orientation`（默认就是纵向）。
}

ViewPtr ListView::createRowView(int index) {
  (void)index;
  // 没有工厂：造一个 Label 当项视图。**不是**自己画文字——那会让「有工厂」
  // 与「没工厂」成为两条绘制路径，而两条路最终一定会在某个细节上分叉
  // （项内边距、省略号、悬停底色）。统一成「每一项总是一个 View」。
  auto label = std::make_shared<Label>();
  label->ellipsis = true;
  // 文字的内缩只给默认项视图：XML 建出来的子树自带 padding，覆盖它等于
  // 把使用者的布局改掉。
  label->paddingLeft = listPadX;
  label->paddingRight = listPadX;
  // 横向时文字要竖直居中：Label 自己会居中，这里不用再做什么。
  return label;
}

void ListView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  (void)index;
  if (!view) return;
  view->text = item.isNone() ? std::string() : item.toString();
}

}  // namespace ui
}  // namespace aipy
