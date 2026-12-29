// `GroupView`：线性布局（主轴排队 + 交叉轴对齐 + weight 分配）。
//
// 为什么容器与控件不是两种类型：`View` 是 Frame（子视图叠在各自 x/y），
// `GroupView` 是 Linear，两者的差别只有 `layoutChildren`。没有 `ViewGroup`——
// 「有没有子视图」是数据，不是类型。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── GroupView：线性布局 ──

GroupView::GroupView() { orientation = Orientation::kVertical; }

bool GroupView::setProperty(const std::string& name, const Value& value) {
  if (name == "gap" || name == "spacing") {
    gap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  return View::setProperty(name, value);
}

Value GroupView::getProperty(const std::string& name) const {
  if (name == "gap" || name == "spacing") {
    return Value(static_cast<long long>(gap));
  }
  return View::getProperty(name);
}

Size GroupView::measureSelf(const Size& available) {
  // 主轴累加、交叉轴取最大。这里**不算权重**：权重只在有确定空间时才有意义，
  // 而 measure 的 available 可能按内容无限（父视图包住我们）。
  const bool horizontal = orientation == Orientation::kHorizontal;
  const int gapPixels = scale(gap);
  int main = 0;
  int cross = 0;
  int count = 0;

  for (const ViewPtr& child : children_) {
    if (!child->visible) continue;
    if (child->hasPosition) continue;

    const Size want = child->measure(available);
    main += (horizontal ? want.width : want.height) +
            (horizontal ? scale(child->marginLeft) + scale(child->marginRight)
                        : scale(child->marginTop) + scale(child->marginBottom));
    cross = std::max(cross, horizontal ? want.height : want.width);
    ++count;
  }
  // 间距只加在「相邻两项之间」：n 个 child 有 n-1 个间隔。
  if (count > 1) main += gapPixels * (count - 1);

  Size out = horizontal ? Size{main, cross} : Size{cross, main};
  // 「量出来可以比给的空间大」这件事必须夹住，否则症状是容器宽度翻倍。
  //
  // 这对应测量规格里的 AT_MOST：父容器给的是「最多这么多」，子视图回报
  // 超过它就是在违反契约。真实踩到的形态是两栏布局——
  //
  //   columns(横排, 内容宽 1870)
  //     left (竖排, 没写 width)   里面的 ListView/ProgressBar 都按
  //     right(竖排, 没写 width)   「撑满可用宽度」回报，于是各自量出 1870
  //
  // 横排把两者一加得到 3754，右栏被整块排到窗口外。而**症状**是「后面那些
  // 控件根本没有显示」——人第一反应会去查是不是控件没建出来，很难想到是
  // 两倍的宽度。
  //
  // 夹到 available 之后，横排的宽度回到 1870，`weight` 那一遍再把剩余空间
  // 分给两栏，右栏就回到了窗口里。为什么不在这里改「传给子视图的宽度」：
  // 传一个更小的宽度需要知道兄弟占多少，而那是第二遍才有的信息。
  if (available.width > 0) out.width = std::min(out.width, available.width);
  if (available.height > 0) out.height = std::min(out.height, available.height);
  return out;
}

void GroupView::layoutChildren(const Rect& content) {
  if (children_.empty()) return;

  const bool horizontal = orientation == Orientation::kHorizontal;
  const int mainRoom = horizontal ? content.width() : content.height();
  const int crossRoom = horizontal ? content.height() : content.width();
  const int gapPixels = scale(gap);

  // 两遍扫描：第一遍量出每个子视图的主轴尺寸与权重总额，第二遍才摆。
  // 一遍做不到——按权重分配要知道「其余兄弟占掉多少」，而那取决于后面还没
  // 量的兄弟。
  struct Plan {
    ViewPtr view;
    int mainSize = 0;
    float weight = 0.0f;
  };
  std::vector<Plan> plans;
  plans.reserve(children_.size());

  double totalWeight = 0.0;
  int fixedTotal = 0;

  for (const ViewPtr& child : children_) {
    if (!child->visible || child->hasPosition) continue;

    const int marginStart =
        horizontal ? scale(child->marginLeft) : scale(child->marginTop);
    const int marginEnd =
        horizontal ? scale(child->marginRight) : scale(child->marginBottom);

    const int specified = horizontal ? child->width : child->height;
    int mainSize = 0;
    if (specified >= 0) {
      mainSize = scale(specified);
    } else if (specified == kMatchSize) {
      // 主轴上的 match 不在这一遍定量。
      //
      // 「撑满父容器」在竖直排布里只能有一种解释：吃掉其余兄弟剩下的空间。
      // 早先这里直接给 mainRoom，于是第二个视图与第一个重叠、还溢出
      // 一整份高度——而脚本看到的是「有点挤」，不会想到是布局算错了。
      //
      // 它因此与 weight 同一类：尺寸由剩余空间决定。先按 0 记账，到第二遍
      // 再把剩余量分给它（和带权重的兄弟一起均分）。
      mainSize = 0;
    } else {
      const Size want = child->measure(
          horizontal ? Size{mainRoom, crossRoom} : Size{crossRoom, mainRoom});
      mainSize = horizontal ? want.width : want.height;
    }

    if (child->weight > 0.0f || specified == kMatchSize) {
      // match 给一份「隐式权重」：没有显式权重时它独占剩余空间，有显式
      // 权重时按权重分。为什么不让 match 直接等于「全部剩余」：那样它
      // 和 weight 就成了两套互斥的规则，而脚本混用时得到的结果无法预测。
      const float share = child->weight > 0.0f ? child->weight : 1.0f;
      totalWeight += share;
      // 弹性项自己的外边距也是固定开销，必须先扣掉：分配时算的是「剩下的
      // 可用空间」，而外边距不属于可用空间。漏扣的症状是这一行总宽超出
      // 父容器，最右边那个控件（浏览按钮）被右边界裁掉一截——
      // 看起来像按钮被别的东西压住，其实是整行溢出了。
      fixedTotal += marginStart + marginEnd;
      plans.push_back(Plan{child, 0, share});
    } else {
      fixedTotal += mainSize + marginStart + marginEnd;
      plans.push_back(Plan{child, mainSize, 0.0f});
    }
  }

  // 间距先占掉：它是固定开销，比权重先扣——否则「按钮条铺满」时会多出
  // 几个间距的溢出，最右边那个按钮被挤出容器（看起来像右边被切了一刀）。
  const int gapTotal =
      plans.size() > 1 ? gapPixels * static_cast<int>(plans.size() - 1) : 0;
  const int spare = std::max(0, mainRoom - fixedTotal - gapTotal);
  int offset = 0;
  double cumulativeWeight = 0.0;
  int allocated = 0;

  for (std::size_t index = 0; index < plans.size(); ++index) {
    Plan& plan = plans[index];
    // 间隔加在「这一项之前」：首项铺在起点上，之后每项前面留一个间距。
    if (index > 0) offset += gapPixels;
    const ViewPtr& child = plan.view;
    const int marginStart =
        horizontal ? scale(child->marginLeft) : scale(child->marginTop);
    const int marginEnd =
        horizontal ? scale(child->marginRight) : scale(child->marginBottom);

    int mainSize = plan.mainSize;
    if (plan.weight > 0.0f && totalWeight > 0.0) {
      // 对累计边界取整，避免逐项截断让等分的两栏在奇数宽度下漏掉最右一列。
      cumulativeWeight += plan.weight;
      const int end = static_cast<int>(spare * (cumulativeWeight / totalWeight));
      mainSize = end - allocated;
      allocated = end;
    }

    // 交叉轴尺寸
    const int crossSpecified = horizontal ? child->height : child->width;
    int crossSize = 0;
    if (crossSpecified >= 0) {
      crossSize = scale(crossSpecified);
    } else if (crossSpecified == kMatchSize) {
      crossSize = crossRoom;
    } else {
      const Size want = child->measure(
          horizontal ? Size{mainSize, crossRoom} : Size{crossRoom, mainSize});
      crossSize = horizontal ? want.height : want.width;
    }

    // 交叉轴对齐
    const int crossBase = horizontal ? content.top : content.left;
    int crossStart = crossBase;
    if (crossAlign == Align::kCenter) {
      crossStart = crossBase + (crossRoom - crossSize) / 2;
    } else if (crossAlign == Align::kEnd) {
      crossStart = crossBase + crossRoom - crossSize;
    }

    const int start = (horizontal ? content.left : content.top) + offset + marginStart;
    Rect childRect;
    if (horizontal) {
      childRect = Rect{start, crossStart, start + mainSize, crossStart + crossSize};
    } else {
      childRect = Rect{crossStart, start, crossStart + crossSize, start + mainSize};
    }
    child->layout(childRect);
    offset += mainSize + marginStart + marginEnd;
  }
}

}  // namespace ui
}  // namespace aipy
