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

// ── 三个矩形（相对内容区）──
//
// 与原版 `BreadcrumbBar` 同一条几何：返回按钮贴左、搜索框贴右、路径夹在
// 两者之间。三者的 y 都按「条高减去自身高再取半」居中。

Rect Breadcrumb::backRect() const {
  if (!showBack) return Rect{};
  const Rect all = contentRect();
  if (all.width() <= 0) return Rect{};
  const int w = scale(backWidth);
  const int h = scale(backHeight);
  const int top = all.top + (all.height() - h) / 2;
  const int left = all.left;
  return Rect{left, top, left + w, top + h};
}

Rect Breadcrumb::searchRect() const {
  if (!showSearch) return Rect{};
  const Rect all = contentRect();
  if (all.width() <= 0) return Rect{};
  const int h = scale(searchHeight);
  // 路径至少要留出「返回按钮 + 一段名字」的空间，否则窗口一收窄搜索框就
  // 把路径挤没，用户看不出自己在哪。
  const int reserved = scale(backWidth) + scale(120);
  const int room = all.width() - reserved;
  int w = scale(searchWidth);
  if (room < w) w = room;
  if (w < scale(120)) w = scale(120);
  const int top = all.top + (all.height() - h) / 2;
  const int right = all.right;
  return Rect{right - w, top, right, top + h};
}

int Breadcrumb::pathLimit() const {
  const Rect all = contentRect();
  const Rect search = searchRect();
  if (search.isEmpty()) return all.width();
  return search.left - all.left - scale(8);
}

Size Breadcrumb::measureSelf(const Size& available) {
  const int pixel = scale(fontSize);
  const int linePixels = native::lineHeight(pixel, bold);
  int total = 0;
  if (showBack) total += scale(backWidth) + scale(backGap);
  // 图标在首段之前，它是一个独立的宽度块（图标边长 + 与首段的间隙）。
  if (leadIcon != nullptr) total += scale(leadIconSize()) + scale(leadIconGap());
  for (const std::string& segment : segments) {
    total += native::measureText(segment, pixel, bold).width +
             scale(nodePadX) * 2 + scale(nodeGap);
  }
  if (showSearch) total += scale(searchWidth);
  const int rowPixels = linePixels + scale(nodePadY) * 2;
  return Size{available.width > 0 ? available.width : total, rowPixels};
}

std::vector<Breadcrumb::Node> Breadcrumb::buildNodes(int available) const {
  const int pixel = scale(fontSize);
  const int linePixels = native::lineHeight(pixel, bold);
  // 段块自身的高度：文字行高 + 上下各一份内边距。它决定胶囊底色的高。
  const int rowPixels = linePixels + scale(nodePadY) * 2;
  // ── 整段在控件里垂直居中 ──
  //
  // 控件通常比 rowPixels 高（AiZip 里是 40px 的条 + 13px 的字）。早先每个
  // 节点从 y=0 开始摆，于是胶囊贴着控件顶边、下面空出一大截——看起来像
  // 「面包屑没居中对齐」。这里把「控件高减去段块高」的一半作为基线，
  // 绘制和命中共用同一个偏移（两者都走这条函数）。
  //
  // 控件比段块还矮时取 0：负偏移会把文字推到控件外，那比贴顶更难看。
  //
  // 用 `contentRect().height()` 而不是 `height` 属性：后者是**声明值**，
  // `height="match"` 时它是 -2（kMatchSize）。实际高度要到布局完成之后
  // 才有——而绘制发生在布局之后，所以这里读得到。
  const int selfHeight = contentRect().height();
  const int top = selfHeight > rowPixels ? (selfHeight - rowPixels) / 2 : 0;

  // ── 首段带图标：图标在**胶囊内部** ──
  //
  // 原版 `BreadcrumbBar` 把 `home` 图标画在节点的矩形里（`textLeft` 从
  // 图标右边开始），于是「图标 + 名字」是同一个高亮块。早先我把图标画在
  // 胶囊外面，点名字会跳到根目录而点图标没反应，而且两者之间还多出一段
  // 与胶囊内边距重复的空白。
  const int iconBlock =
      leadIcon != nullptr ? scale(leadIconSize()) + scale(leadIconGap()) : 0;

  std::vector<Node> out;
  // 返回按钮之后才是路径起点：它们不是路径的一部分，点它不会「跳到某一层」。
  int left = 0;
  if (showBack) left = scale(backWidth) + scale(backGap);
  const int last = static_cast<int>(segments.size()) - 1;
  for (int i = 0; i <= last; ++i) {
    const std::string& segment = segments[static_cast<std::size_t>(i)];
    const int textWidth = native::measureText(segment, pixel, bold).width;
    // 只有首段带图标，且图标宽度算进这个胶囊。
    const int head = i == 0 ? iconBlock : 0;
    const int nodeWidth = head + textWidth + scale(nodePadX) * 2;
    // 末段之后不放分隔符。
    const int reserve = i < last ? scale(nodeGap) : 0;
    // 剩下的宽度不够就省略：面包屑是「定位工具」，宁可少显示一段也不能
    // 把后面的段挤出控件（那样用户看不出当前在哪）。
    if (available > 0 && left + nodeWidth + reserve > available) {
      const std::string dots =
          ellipsize(segment, available - left - reserve - head, pixel, bold);
      if (dots.empty()) break;
      out.push_back(Node{dots, Rect{left, top, available, top + rowPixels}});
      break;
    }
    out.push_back(Node{segment,
                       Rect{left, top, left + nodeWidth, top + rowPixels}});
    left += nodeWidth;
    if (i < last) left += scale(nodeGap);
  }
  return out;
}

void Breadcrumb::drawSelf(Canvas& canvas) {
  // 用内容区而不是整块区域：这样 `paddingLeft` / `paddingRight` 真的生效，
  // 面包屑可以按内容区的排版对齐，而不是永远贴着控件边缘。
  const Rect all = contentRect();
  const Theme& t = theme();
  const int pixel = scale(fontSize);
  const int rowPixels = native::lineHeight(pixel, bold) + scale(nodePadY) * 2;

  // ── 返回按钮 ──
  //
  // 悬停时铺一块浅底（与系统标题栏按钮同一种反馈），图标按是否可用来着色：
  // 不可用时用 `textFaint`，那种「看起来能点却没反应」的按钮最让人困惑。
  const Rect back = backRect().moved(all.left, all.top);
  if (showBack) {
    if (backHot_) canvas.fillRoundRect(back, scale(6), t.hover);
    IconPtr icon = Icon::create(backIcon, nullptr);
    if (icon != nullptr) {
      const int side = scale(fontSize + 5);
      const int top = back.top + (back.height() - side) / 2;
      const int left = back.left + (back.width() - side) / 2;
      icon->drawInto(canvas, Rect{left, top, left + side, top + side},
                     backEnabled ? t.ink : t.textFaint);
    }
  }

  // 首段图标画在**首段胶囊内部**（见 buildNodes 里那一段说明）：它的左边缘
  // 就是胶囊的左边缘加内边距，文字从图标右边开始。
  const std::vector<Node> nodes = buildNodes(pathLimit());
  const int last = static_cast<int>(nodes.size()) - 1;
  // 段的矩形是相对内容区算的，加上返回按钮那一段的偏移才是屏幕位置。
  const int shift = showBack ? scale(backWidth) + scale(backGap) : 0;
  const int iconSide = scale(leadIconSize());
  for (int i = 0; i <= last; ++i) {
    const Rect box = nodes[static_cast<std::size_t>(i)].box.moved(all.left + shift, all.top);
    if (i == last) {
      canvas.fillRoundRect(box, scale(4), t.currentBg);
    } else if (i == pressedIndex_ && pressed) {
      canvas.fillRoundRect(box, scale(4), t.hover);
    }
    // 首段左边留给图标。
    int textLeft = box.left;
    if (i == 0 && leadIcon != nullptr) {
      const int iconTop = box.top + (box.height() - iconSide) / 2;
      const int iconLeft = box.left + scale(nodePadX);
      // 应用图标是彩色的，tint 只用于判断「要不要画」。
      leadIcon->drawInto(canvas,
                         Rect{iconLeft, iconTop, iconLeft + iconSide,
                              iconTop + iconSide},
                         0xFFFFFFFFu);
      textLeft = iconLeft + iconSide + scale(leadIconGap());
    }
    canvas.drawText(nodes[static_cast<std::size_t>(i)].text,
                    Rect{textLeft, box.top, box.right - scale(nodePadX), box.bottom},
                    i == last ? t.currentInk : t.textMuted, pixel, bold, 0);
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

  // ── 搜索框 ──
  //
  // 自绘一个圆角输入框：底色 `lineSoft`、内容为空时画提示语、左侧放大镜。
  // 为什么不用 `Input` 子视图：那条路要挂一个真的子控件、接管焦点与键盘，
  // 而面包屑这一层已经有一整套命中逻辑，两者混在一起会出现「点搜索框却
  // 跳了目录」。原版也是自绘的。
  const Rect search = searchRect().moved(all.left, all.top);
  if (showSearch) {
    canvas.fillRoundRect(search, scale(7), searchHot_ ? t.line : t.lineSoft);
    const int iconSide = scale(14);
    const int iconTop = search.top + (search.height() - iconSide) / 2;
    int textLeft = search.left + scale(11);
    IconPtr lead = Icon::create(searchLeadIcon, nullptr);
    if (lead != nullptr) {
      lead->drawInto(canvas,
                     Rect{textLeft, iconTop, textLeft + iconSide, iconTop + iconSide},
                     t.textMuted);
      textLeft += iconSide + scale(5);
    }
    const bool empty = searchText.empty();
    canvas.drawText(empty ? searchCue : searchText,
                    Rect{textLeft, search.top, search.right - scale(11), search.bottom},
                    empty ? t.textFaint : t.ink, pixel, bold, 0);
  }
}

bool Breadcrumb::setProperty(const std::string& name, const Value& value) {
  if (name == "lead_icon") {
    // 这里只收**名字**（资源名或内置图标名），不收 Icon 对象：对象层解包
    // 需要 `kIconTable`，那是脚本层私有的。字符串在这一层用 `Icon::fromName`
    // 造，和 `ui.icon(...)` 走同一条路。
    if (value.isNone() || value.toString() == "") {
      leadIconName.clear();
      leadIcon = nullptr;
    } else {
      std::string error;
      leadIconName = value.toString();
      leadIcon = Icon::create(leadIconName, &error);
    }
    requestLayout();
    return true;
  }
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
  if (name == "show_back") {
    showBack = value.toBool();
    requestLayout();
    return true;
  }
  if (name == "back_enabled") {
    backEnabled = value.toBool();
    invalidate();
    return true;
  }
  if (name == "back_icon") {
    backIcon = value.toString();
    invalidate();
    return true;
  }
  if (name == "show_search") {
    showSearch = value.toBool();
    requestLayout();
    return true;
  }
  if (name == "search_cue") {
    searchCue = value.toString();
    invalidate();
    return true;
  }
  if (name == "search_text") {
    searchText = value.toString();
    invalidate();
    return true;
  }
  if (name == "search_width") {
    searchWidth = std::max(0, static_cast<int>(value.toInt()));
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
  if (name == "search_text") return Value(searchText);
  if (name == "lead_icon") return Value(leadIconName);
  if (name == "back_enabled") return Value(backEnabled);
  if (name == "show_back") return Value(showBack);
  if (name == "show_search") return Value(showSearch);
  if (name == "search_cue") return Value(searchCue);
  if (name == "back_icon") return Value(backIcon);
  if (name == "search_width") return Value(static_cast<long long>(searchWidth));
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
  //
  // 坐标要减去内容区左上角（含 padding）：`buildNodes` 给出的段矩形是从
  // 内容区起点算的，减掉整块边界会让「点了名字没反应」而点它的左边一点却
  // 有效——差的就是那一段 padding。
  const Rect content = contentRect();
  const int originX = abs.left + (content.left - localRect().left);
  const int originY = abs.top + (content.top - localRect().top);
  const int localX = windowX - originX;
  const int localY = windowY - originY;

  // 返回按钮与搜索框先判：它们压在路径区两端，让它们落进节点命中会让
  // 「点返回却跳了一层目录」。
  if (showBack && backRect().contains(localX, localY)) {
    backHot_ = true;
    pressed = true;
    invalidate();
    return true;
  }
  if (showSearch && searchRect().contains(localX, localY)) {
    searchHot_ = true;
    pressed = true;
    invalidate();
    return true;
  }

  // 总是现算：nodes_ 是上一帧的产物，窗口尺寸变了它就是错的。命中位置必须
  // 由当前矩形决定，不能信一帧前的缓存。
  const int shift = showBack ? scale(backWidth) + scale(backGap) : 0;
  const std::vector<Node> nodes = buildNodes(pathLimit());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (!nodes[i].box.moved(shift, 0).contains(localX, localY)) continue;
    pressedIndex_ = static_cast<int>(i);
    break;
  }
  invalidate();
  return true;
}

bool Breadcrumb::dispatchMouseUp(int windowX, int windowY) {
  const bool handled = View::dispatchMouseUp(windowX, windowY);
  const int pressedAt = pressedIndex_;
  const bool wasBack = backHot_;
  const bool wasSearch = searchHot_;
  pressedIndex_ = -1;
  backHot_ = false;
  searchHot_ = false;
  if (!visible || !enabled) return handled;

  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) {
    invalidate();
    return handled;
  }
  const Rect content = contentRect();
  const int originX = abs.left + (content.left - localRect().left);
  const int originY = abs.top + (content.top - localRect().top);
  const int localX = windowX - originX;
  const int localY = windowY - originY;

  if (wasBack) {
    if (backRect().contains(localX, localY) && backEnabled && onBack) {
      onBack(Value());
      return true;
    }
    invalidate();
    return handled;
  }
  if (wasSearch) {
    // 搜索框的输入由 `text_input` 吃（见 dispatchTextInput），这里只把焦点
    // 标记出来——没有真焦点时用户看不到「我已经在里面打字了」。
    invalidate();
    return true;
  }

  if (pressedAt < 0) return handled;
  const int shift = showBack ? scale(backWidth) + scale(backGap) : 0;
  const std::vector<Node> nodes = buildNodes(pathLimit());
  if (pressedAt >= static_cast<int>(nodes.size())) return handled;
  // 末段是「当前所在层」，点它没有意义（已经在里面了）。
  if (pressedAt + 1 >= static_cast<int>(nodes.size())) return handled;
  if (!nodes[static_cast<std::size_t>(pressedAt)].box.moved(shift, 0).contains(
          localX, localY)) {
    return handled;
  }
  if (onSelect) onSelect(Value(static_cast<long long>(pressedAt)));
  return true;
}

void Breadcrumb::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  if (!visible) return;
  const Rect abs = absoluteBounds();
  const Rect content = contentRect();
  const int localX = windowX - (abs.left + (content.left - localRect().left));
  const int localY = windowY - (abs.top + (content.top - localRect().top));
  const bool hotBack = showBack && abs.contains(windowX, windowY) &&
                       backRect().contains(localX, localY);
  const bool hotSearch = showSearch && abs.contains(windowX, windowY) &&
                         searchRect().contains(localX, localY);
  if (hotBack != backHot_ || hotSearch != searchHot_) {
    backHot_ = hotBack;
    searchHot_ = hotSearch;
    invalidate();
  }
}

void Breadcrumb::dispatchMouseLeave() {
  View::dispatchMouseLeave();
  if (backHot_ || searchHot_) {
    backHot_ = false;
    searchHot_ = false;
    invalidate();
  }
}

bool Breadcrumb::dispatchText(const std::string& utf8) {
  if (!visible || !enabled || !showSearch) return false;
  // 只有在搜索框「热着」时才吃键盘：没有真焦点控件，`searchHot_` 就是
  // 「用户刚点过搜索框」那个状态。否则整条面包屑会抢走主界面的按键。
  if (!searchHot_) return false;
  searchText += utf8;
  invalidate();
  if (onSearch) onSearch(Value(searchText));
  return true;
}

bool Breadcrumb::dispatchKey(const std::string& key) {
  if (!visible || !enabled || !showSearch || !searchHot_) return false;
  if (key == "Backspace") {
    if (searchText.empty()) return true;
    searchText.resize(searchText.size() - 1);
    invalidate();
    if (onSearch) onSearch(Value(searchText));
    return true;
  }
  if (key == "Escape") {
    searchText.clear();
    searchHot_ = false;
    invalidate();
    if (onSearch) onSearch(Value(searchText));
    return true;
  }
  if (key == "Return") {
    // 回车只表示「输入完了」，不额外做别的。
    return true;
  }
  return false;
}

void Breadcrumb::clearFocus() {
  View::clearFocus();
  // 焦点走了就把搜索框的「热」状态清掉：否则整条面包屑会继续吃键盘，
  // 而用户已经在列表里按方向键了。
  if (searchHot_) {
    searchHot_ = false;
    invalidate();
  }
}


}  // namespace ui
}  // namespace aipy
