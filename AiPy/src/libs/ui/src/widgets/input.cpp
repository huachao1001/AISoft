// `Input`：单行文本编辑（焦点、光标、选区、按码点编辑、密码掩码、尾部图标）。
//
// 绘制、插入点、推进量三者同源——见那段「光标位置为什么曾经是错的」。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

namespace {

// 按完整码点前后移动。
//
// 按字节删会把一个汉字劈成两半，剩下的字节是非法序列，画出来是方块。凡是
// 「光标/插入点移动一格」都必须走这里，不能字面写 `--at` / `++at`。
//
// 为什么在匿名命名空间而不是 `view_kit`：整个库只有这一个文件按码点移动
// 光标。放进共用层就只是把一个私有实现挪到公共位置，代价是多一次跨 obj
// 调用（本项目关 `/GL`，无法内联）。
std::size_t previousCodepoint(const std::string& text, std::size_t from) {
  if (from == 0) return 0;
  std::size_t at = from - 1;
  while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
  return at;
}

std::size_t nextCodepoint(const std::string& text, std::size_t from) {
  if (from >= text.size()) return text.size();
  std::size_t at = from + 1;
  while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) {
    ++at;
  }
  return at;
}

}  // namespace

// ── Input ──
//
// ── 绘制与插入点必须同源 ──
//
// 这里有一条贯穿全文件的约定：**文字的 x 坐标只有一个来源**，就是
// `native::runOffsets`。绘制走 `drawRun`（字体排版原点即 textRect().left），
// 插入点走 offsets 表，滚动量走 `native::advanceText`。三者用的是同一份
// GDI+ StringFormat（见 native_gdiplus.cpp 的 applyRunFormat）。
//
// 早先这里是「`drawText` 画、`measureText` 前缀量」：`DrawString` 左侧自带
// em/6 的排版留白，于是字形整体右移两三个像素，而插入点没跟着移——用户
// 看到的就是「输入框里的光标位置不对」。这不是差一像素的小事：光标压在
// 第一个字上，看起来像坏了。

Input::Input() {
  // 主题角色：换深色时输入框自己跟着变，脚本不必逐个改色。
  backgroundRole = &Theme::inputBg;
  borderRole = &Theme::controlBorder;
  textRole = &Theme::text;
  foreground = 0xFF202020;
  borderWidth = 1;
  borderRadius = 7;
  paddingLeft = paddingRight = 0;  // 内边距由 padX 管，见 textRect()
  paddingTop = paddingBottom = 0;
  fontSize = 14;
  minHeight = 32;
  // 指针进去要变成 I 形光标——那是「这里能打字」唯一的视觉线索。
  //
  // 早先库里完全没有光标形状：窗口类固定 `IDC_ARROW`，`WM_SETCURSOR` 也没
  // 处理，所以输入框与普通面板看起来一模一样。用户报的原话是「鼠标移动
  // 过去时也要变为编辑状态图标」。
  cursor = "text";
}

Color Input::effectiveBorderColor() const {
  // 用户显式设过的描边永远赢：那是刻意的选择，不该被聚焦态盖掉。
  if (borderColor != kNoColor) return borderColor;
  // 聚焦时用 `inputFocus` —— 它现在与 `accent` 同值（见 Theme 里那段）。
  //
  // 为什么经过 role 而不是直接取 accent：`inputFocus` 仍然是「输入框聚焦」
  // 这个语义的落点，将来真要给聚焦描边单独换色时只改主题一处。早先两者
  // 取值不同（#60A5FA vs #2563EB），同一屏里出现两种蓝，用户报的就是这条。
  if (focused) return theme().inputFocus;
  if (borderRole != nullptr) return theme().*borderRole;
  return kNoColor;
}

std::string Input::displayText() const {
  if (!password) return text;
  // 掩码用 U+2022（一个码点一个圆点）：字节数与原文不同，但插入点按
  // displayText 的排版表走，所以二者只要**码点数相同**就一致。
  std::string out;
  for (std::size_t at = 0; at < text.size();) {
    const std::size_t next = nextCodepoint(text, at);
    out += "\xE2\x80\xA2";
    at = next;
  }
  return out;
}

// 每个插入点的 x（相对排版原点）。长度 = 码点数 + 1。
//
// 缓存判据是「显示文本 + 字号 + DPI」：光标移动、悬停、重画都不必重排，
// 而重排一次要走一趟 GDI+ 的 MeasureCharacterRanges（比逐字前缀快得多）。
// 每个插入点的 x（相对排版原点）。长度 = 码点数 + 1。
//
// 缓存判据是「显示文本 + 字号 + DPI」：光标移动、悬停、重画都不必重排，
// 而重排一次要走一趟前缀测量。
std::vector<int> Input::caretOffsets() const {
  const std::string shown = displayText();
  const int pixel = scale(fontSize);
  const int fontKey = pixel * 2 + (bold ? 1 : 0);
  if (offsetsKey_ == shown && offsetsFont_ == fontKey && !offsets_.empty()) {
    return offsets_;
  }

  std::vector<int> found = native::runOffsets(shown, pixel, bold);
  // 后端给不出可用边界时退回逐前缀推进。那样虽然慢，但坐标仍是同一套
  // 排版算出来的，不会像早先那样与绘制差几个像素。
  if (found.empty() && !shown.empty()) {
    found.push_back(0);
    for (std::size_t at = 0; at < shown.size();) {
      const std::size_t next = nextCodepoint(shown, at);
      found.push_back(native::advanceText(shown.substr(0, next), pixel, bold));
      at = next;
    }
  }
  if (found.empty()) found.push_back(0);

  // 插入点必须单调不减：字形可能略微重叠（负 bearing），若右缘比前一个
  // 插入点还小，光标会往回跳。夹平后视觉上始终向右推进。
  for (std::size_t i = 1; i < found.size(); ++i) {
    if (found[i] < found[i - 1]) found[i] = found[i - 1];
  }

  offsets_ = found;
  offsetsKey_ = shown;
  offsetsFont_ = fontKey;
  return offsets_;
}

int Input::xForByte(std::size_t byteIndex) const {
  const std::vector<int> offsets = caretOffsets();
  // 数一数 byteIndex 之前有几个码点。这是唯一能把「字节下标」映射到
  // 「第几个插入点」的办法：两者在中文与 emoji 上不是一个数。
  std::size_t count = 0;
  for (std::size_t at = 0; at < byteIndex && at < text.size();) {
    at = nextCodepoint(text, at);
    ++count;
  }
  if (count >= offsets.size()) return offsets.back();
  return offsets[count];
}

std::size_t Input::hitTestByte(int localX) const {
  const std::vector<int> offsets = caretOffsets();
  const Rect area = textRect();
  // 局部坐标 → 文本坐标系（加上当前滚动量）
  const int target = localX - area.left + scroll_;

  // 找最近的插入点。用「中点」而不是「起点」：点在一个字的右半边时光标
  // 应该跳到下一个字之前，这是所有编辑器的习惯。
  std::size_t best = 0;
  int bestDiff = 0;
  bool first = true;
  std::size_t at = 0;
  for (std::size_t index = 0; index < offsets.size(); ++index) {
    const int diff = target > offsets[index] ? target - offsets[index]
                                             : offsets[index] - target;
    if (first || diff < bestDiff) {
      bestDiff = diff;
      best = at;
      first = false;
    }
    if (index + 1 < offsets.size()) at = nextCodepoint(text, at);
  }
  return best;
}

int Input::lineAdvance() const {
  const int lh = native::lineHeight(scale(fontSize), bold);
  return multiline ? lh + scale(3) : lh;
}

std::vector<Input::VisualLine> Input::layoutLines() const {
  const std::string shown = displayText();
  const int pixel = scale(fontSize);
  const int fontKey = pixel * 2 + (bold ? 1 : 0);
  const int width = std::max(1, textRect().width());
  if (!lines_.empty() && linesKey_ == shown && linesFont_ == fontKey &&
      linesWidth_ == width) {
    return lines_;
  }

  std::vector<VisualLine> out;
  std::size_t paraStart = 0;
  while (true) {
    const std::size_t newline = shown.find('\n', paraStart);
    const std::size_t paraEnd =
        newline == std::string::npos ? shown.size() : newline;
    const std::string para = shown.substr(paraStart, paraEnd - paraStart);
    std::vector<std::size_t> bytes;
    bytes.push_back(0);
    for (std::size_t at = 0; at < para.size();) {
      at = nextCodepoint(para, at);
      bytes.push_back(at);
    }
    std::vector<int> off = native::runOffsets(para, pixel, bold);
    if (off.size() != bytes.size()) {
      off.clear();
      for (std::size_t k = 0; k < bytes.size(); ++k) {
        if (k == 0) {
          off.push_back(0);
        } else {
          off.push_back(
              native::advanceText(para.substr(0, bytes[k]), pixel, bold));
        }
      }
    }
    for (std::size_t k = 1; k < off.size(); ++k) {
      if (off[k] < off[k - 1]) off[k] = off[k - 1];
    }
    const std::size_t count = bytes.size() - 1;
    auto emit = [&](std::size_t from, std::size_t to) {
      VisualLine line;
      line.start = paraStart + bytes[from];
      line.end = paraStart + bytes[to];
      const int base = off[from];
      line.offsets.reserve(to - from + 1);
      for (std::size_t k = from; k <= to; ++k) {
        line.offsets.push_back(off[k] - base);
      }
      out.push_back(std::move(line));
    };
    std::size_t lineStart = 0;
    for (std::size_t cp = 0; cp < count; ++cp) {
      if (cp > lineStart && off[cp + 1] - off[lineStart] > width) {
        emit(lineStart, cp);
        lineStart = cp;
      }
    }
    emit(lineStart, count);
    if (newline == std::string::npos) break;
    paraStart = paraEnd + 1;
  }

  lines_ = out;
  linesKey_ = shown;
  linesFont_ = fontKey;
  linesWidth_ = width;
  return lines_;
}

int Input::xInLine(const VisualLine& line, std::size_t byteIndex) const {
  if (line.offsets.empty()) return 0;
  const std::string shown = displayText();
  const std::size_t clamped =
      std::min(std::max(byteIndex, line.start), line.end);
  std::size_t at = line.start;
  std::size_t cp = 0;
  while (at < clamped && at < line.end) {
    at = nextCodepoint(shown, at);
    ++cp;
  }
  if (cp >= line.offsets.size()) return line.offsets.back();
  return line.offsets[cp];
}

std::size_t Input::lineHitByte(const VisualLine& line, int localX) const {
  const Rect area = textRect();
  const int target = localX - area.left;
  const std::vector<int>& offsets = line.offsets;
  std::size_t best = 0;
  int bestDiff = 0;
  bool first = true;
  for (std::size_t index = 0; index < offsets.size(); ++index) {
    const int diff = target > offsets[index] ? target - offsets[index]
                                             : offsets[index] - target;
    if (first || diff < bestDiff) {
      bestDiff = diff;
      best = index;
      first = false;
    }
  }
  const std::string shown = displayText();
  std::size_t at = line.start;
  for (std::size_t cp = 0; cp < best && at < line.end; ++cp) {
    at = nextCodepoint(shown, at);
  }
  return std::min(at, line.end);
}

int Input::caretLineIndex() const {
  const std::vector<VisualLine> lines = layoutLines();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (caret_ < lines[i].end) return static_cast<int>(i);
    if (caret_ == lines[i].end) {
      // 软折行边界上光标显示在下一行行首；硬换行仍留在本行行尾。
      if (i + 1 < lines.size() && lines[i + 1].start == lines[i].end) continue;
      return static_cast<int>(i);
    }
  }
  return static_cast<int>(lines.size() - 1);
}

std::size_t Input::hitTestByte(int localX, int localY) const {
  if (!multiline) return hitTestByte(localX);
  const Rect area = textRect();
  const std::vector<VisualLine> lines = layoutLines();
  const int step = lineAdvance();
  const int contentY = localY - area.top + scrollY_;
  int index = contentY <= 0 ? 0 : contentY / step;
  if (index >= static_cast<int>(lines.size())) {
    index = static_cast<int>(lines.size()) - 1;
  }
  return lineHitByte(lines[static_cast<std::size_t>(index)], localX);
}

bool Input::moveCaretVertical(int direction, bool extend) {
  const std::vector<VisualLine> lines = layoutLines();
  const int index = caretLineIndex();
  int target = index + direction;
  if (target < 0) target = 0;
  if (target >= static_cast<int>(lines.size())) {
    target = static_cast<int>(lines.size()) - 1;
  }
  if (target == index) return true;
  const int x = xInLine(lines[static_cast<std::size_t>(index)], caret_);
  const Rect area = textRect();
  const std::size_t byte =
      lineHitByte(lines[static_cast<std::size_t>(target)], area.left + x);
  return moveCaret(byte, extend);
}

bool Input::selectionRange(std::size_t* begin, std::size_t* end) const {
  if (selectBegin_ == selectEnd_) return false;
  *begin = std::min(selectBegin_, selectEnd_);
  *end = std::max(selectBegin_, selectEnd_);
  return true;
}

void Input::selectAll() {
  selectBegin_ = 0;
  selectEnd_ = text.size();
  caret_ = text.size();
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
}

void Input::selectRange(std::size_t begin, std::size_t end) {
  // 夹到 [0, size]：脚本可能用一个过期的下标调它（文本刚被改过）。
  // 不夹的话 `text.substr` 会抛，而这里的契约是「尽量选中」。
  const std::size_t size = text.size();
  begin = std::min(begin, size);
  end = std::min(end, size);
  selectBegin_ = begin;
  selectEnd_ = end;
  caret_ = end;
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
}

std::string Input::selectedText() const {
  std::size_t begin = 0;
  std::size_t end = 0;
  // 密码框返回**原文**：它是「用户选中的内容」，而不是「屏幕上那串圆点」。
  // 用户按 Ctrl+C 期待拿到能粘到别处的密码，圆点没有用处。
  if (!selectionRange(&begin, &end)) return std::string();
  return text.substr(begin, end - begin);
}

bool Input::copySelection() {
  const std::string part = selectedText();
  if (part.empty()) return false;
  return native::setClipboardText(part);
}

bool Input::cutSelection() {
  const std::string part = selectedText();
  if (part.empty()) return false;
  // 先复制再删：`setClipboardText` 可能失败（剪贴板被别的进程占着），
  // 那时**不能删**——删了就等于「剪切」把内容弄丢了一半。
  if (!native::setClipboardText(part)) return false;
  eraseRange(std::min(selectBegin_, selectEnd_), std::max(selectBegin_, selectEnd_));
  return true;
}

bool Input::pasteClipboard() {
  std::string pasted;
  if (!native::clipboardText(&pasted)) return false;
  if (pasted.empty()) return false;
  // 单行输入框里换行与制表符没有位置，换成空格；多行输入框保留换行。
  std::string cleaned;
  cleaned.reserve(pasted.size());
  for (std::size_t at = 0; at < pasted.size(); ++at) {
    char ch = pasted[at];
    if (ch == '\r') {
      if (at + 1 < pasted.size() && pasted[at + 1] == '\n') continue;
      ch = '\n';
    }
    if (ch == '\t') ch = ' ';
    if (ch == '\n' && !multiline) ch = ' ';
    cleaned.push_back(ch);
  }
  insertText(cleaned);
  return true;
}

void Input::deleteSelection() {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!selectionRange(&begin, &end)) return;
  eraseRange(begin, end);
  selectBegin_ = selectEnd_ = caret_;
}

Rect Input::textRect() const {
  const Rect all = localRect();
  const int pad = scale(padX);
  const int left = all.left + pad +
                   (icon != nullptr ? scale(iconSize > 0 ? iconSize : fontSize + 4) +
                                          scale(iconGap)
                                    : 0);
  const int right = all.right - pad -
                    (tailIconVisible ? scale(tailIconSize) + scale(tailIconGap) : 0);
  const int linePixels = native::lineHeight(scale(fontSize), bold);
  // 多行输入框把首行固定在框内上方的固定留白处，剩余高度用于纵向滚动。
  const int top = multiline ? all.top + scale(15)
                            : all.top + (all.height() - linePixels) / 2;
  const int bottom = multiline ? all.bottom : top + linePixels;
  // 右边界与 ensureCaretVisible 共用同一个口径：可视区只有一个来源，
  // 否则滚动量和裁剪范围会各算一套，末字刚好卡在两者之间被切掉。
  return Rect{left, top, std::max(left, right), bottom};
}

Rect Input::tailIconRect() const {
  if (!tailIconVisible) return Rect{};
  const Rect all = localRect();
  const int size = scale(tailIconSize);
  const int pad = scale(padX + 2);
  const int right = all.right - pad;
  const int centerY = all.top + all.height() / 2;
  return Rect{right - size, centerY - size / 2, right, centerY + size / 2};
}

Size Input::measureSelf(const Size& available) {
  // 输入框自己不定宽：要么父给（match），要么用一个够用的默认值。
  return Size{available.width > 0 ? available.width : 160,
              native::lineHeight(scale(fontSize), bold)};
}

void Input::ensureCaretVisible() {
  const Rect area = textRect();
  if (multiline) {
    const std::vector<VisualLine> lines = layoutLines();
    const int step = lineAdvance();
    const int lineH = native::lineHeight(scale(fontSize), bold);
    const int index = caretLineIndex();
    const int lineTop = index * step;
    const int lineBottom = lineTop + lineH;
    const int room = area.height();
    if (lineTop < scrollY_) {
      scrollY_ = lineTop;
    } else if (lineBottom > scrollY_ + room) {
      scrollY_ = lineBottom - room;
    }
    const int total = static_cast<int>(lines.size() - 1) * step + lineH;
    const int maxScroll = std::max(0, total - room);
    scrollY_ = std::min(std::max(0, scrollY_), maxScroll);
    scroll_ = 0;
    return;
  }
  const int room = area.width();
  if (room <= 0) {
    scroll_ = 0;
    return;
  }

  // 光标本体也占宽度：滚动量要把它的宽度算进去，否则插入点会贴着右边界、
  // 只露一半，看起来像末尾被裁。
  const int bar = std::max(1, scale(1));
  const int caretX = xForByte(caret_);
  const int limit = std::max(0, room - bar);

  if (caretX - scroll_ < 0) {
    scroll_ = caretX;
  } else if (caretX - scroll_ > limit) {
    scroll_ = caretX - limit;
  }

  // 滚动量不能超过内容宽度：文本删短后若沿用旧值，整行会被推到左边界之外，
  // 看起来就像输入框空了。内容宽用**插入点表**的末值，与绘制同一口径——
  // 早先这里另算一次 advanceText，两条路径差 1px 就会让滚动量超出去。
  const std::vector<int> offsets = caretOffsets();
  const int contentWidth = offsets.empty() ? 0 : offsets.back();
  scroll_ = std::min(std::max(0, scroll_), std::max(0, contentWidth - room));
}

void Input::focusAt(int localX) {
  int localY = textRect().top;
  if (multiline) {
    const int index = caretLineIndex();
    localY = textRect().top + index * lineAdvance();
  }
  focusAtPoint(localX, localY);
}

void Input::focusAtPoint(int localX, int localY) {
  // Shift 按住时点击是「扩展选区」，不是「重新放光标」。
  //
  // 这一条必须在**这里**判：`Window::mouseDown` 会先调 `focusAt` 再分派
  // `dispatchMouseDown`，如果 focusAt 无条件清选区，锚点在分派之前就没了，
  // 于是 Shift+点击永远选不出东西。
  if (shiftGesture()) {
    if (selectBegin_ == selectEnd_) selectBegin_ = caret_;
    extendCaretTo(localX, localY);
    return;
  }
  placeCaretAt(localX, localY);
}

// 这次手势按着 Shift 吗。状态在 `Window` 上（平台层按真实键盘填，脚本也能
// 显式给），控件自己不去问系统——否则自动化里无法触发「Shift+点击」。
bool Input::shiftGesture() const {
  const Window* host = window();
  return host != nullptr && host->gestureShift();
}

void Input::syncWindowState() {
  // 每一帧绘制前跑一次。只在**拿到焦点**时补一次光标坐标，重复下发没有必要
  // （`updateImeCaret` 在每次光标移动时已经做过了），而输入法每帧收一条
  // `ImmSetCompositionWindow` 会明显拖慢组字。
  if (!focused) {
    imeReported_ = false;
    return;
  }
  if (imeReported_) return;
  imeReported_ = true;
  updateImeCaret();
}

void Input::updateImeCaret() {
  // 输入法只在**聚焦**的控件上开候选框；失焦时上报坐标会让候选框跟着一个
  // 已经不接受输入的地方跑。
  if (!focused) return;
  Window* host = window();
  if (host == nullptr) return;
  const Rect area = textRect();
  // 局部坐标 → 客户区坐标：输入法要的是窗口客户区坐标，而 textRect 是本视图
  // 的局部坐标。absoluteBounds 是「本视图左上角在窗口坐标系里的位置」。
  const Rect abs = absoluteBounds();
  int caretX = abs.left + area.left + xForByte(caret_) - scroll_;
  int caretY = abs.top + area.top;
  int caretH = area.height();
  if (multiline) {
    const std::vector<VisualLine> lines = layoutLines();
    const int index = caretLineIndex();
    caretX = abs.left + area.left +
             xInLine(lines[static_cast<std::size_t>(index)], caret_);
    caretY = abs.top + area.top + index * lineAdvance() - scrollY_;
    caretH = native::lineHeight(scale(fontSize), bold);
  }
  host->setImeCaret(caretX, caretY, caretH);
}

void Input::toggleCaretBlink() {
  // 拖动选区时不闪：用户正在看选区，一闪一闪的竖线只是噪音。系统输入框在
  // 按下期间也是这样。
  if (selecting_) return;
  caretVisible = !caretVisible;
  invalidate();
}

void Input::placeCaretAt(int localX, int localY) {
  caret_ = hitTestByte(localX, localY);
  // 单击不保留选区：这是所有编辑器的习惯。Shift+点击才扩展选区，见
  // `extendCaretTo`。
  selectBegin_ = selectEnd_ = caret_;
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
}

void Input::extendCaretTo(int localX, int localY) {
  // 锚点（selectBegin_）不动，只移动另一端。这样从右往左拖也能选中，
  // 而且中途折返（拖过头再拖回来）会自然地缩小选区。
  caret_ = hitTestByte(localX, localY);
  selectEnd_ = caret_;
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
}

bool Input::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  // 焦点由 `Window::mouseDown` 在分派之前就给了（它会调 `focusAt`），这里
  // 只负责**手势**。按在尾部图标上不开始拖选：那是行内按钮的位置。
  if (tailIconVisible && tailIconRect().contains(windowX - abs.left,
                                                  windowY - abs.top)) {
    return false;
  }

  const int localX = windowX - abs.left;
  const int localY = windowY - abs.top;
  const bool shift = shiftGesture();
  if (shift) {
    // 焦点已经由 `Window::mouseDown` 调过 `focusAt`，它按「Shift = 扩展」
    // 处理了锚点与光标。这里只需要进入拖选状态——按住 Shift 继续拖应该也
    // 继续扩，与系统输入框一致。
    selecting_ = true;
    pressed = true;
    return true;
  }

  // 普通按下：放光标、清选区、开始拖选（拖动时才真的形成选区）。
  // 光标位置 `focusAt` 已经放好了（同一坐标、同一套命中），不再算一遍。
  caret_ = hitTestByte(localX, localY);
  selectBegin_ = selectEnd_ = caret_;
  selecting_ = true;
  pressed = true;
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
  return true;
}

bool Input::dispatchMouseUp(int windowX, int windowY) {
  const bool wasSelecting = selecting_;
  selecting_ = false;
  pressed = false;
  if (!wasSelecting) return false;
  (void)windowX;
  (void)windowY;
  // 不调基类：基类会按「按下 + 松开都在本视图内」触发 onClick。输入框的
  // 点击语义是「已经放好光标了」，再报一次只会让脚本收到一次无意义的点击。
  return true;
}
void Input::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  if (!selecting_) return;
  // 指针可以拖到控件外：那时按边界收，与系统输入框一致（拖出左边界 = 选到
  // 开头）。`hitTestByte` 自己会夹到最近的插入点，所以不需要额外夹。
  const Rect abs = absoluteBounds();
  extendCaretTo(windowX - abs.left, windowY - abs.top);
}

// 指针离开窗口：结束拖选。
//
// 为什么 `selecting_` 必须在这里清：它只在「按下」置位、「松开」清零，而指针
// 拖出窗口之后在窗口外松手时，那条 `WM_LBUTTONUP` 落在别的窗口上——我们收
// 不到。于是 `selecting_` 永远是 true，指针回到窗口里一移动就继续扩选区，
// 看起来像「拖出去再回来还能接着取消选择」。用户报的正是这个。
//
// 选区本身保留（用户已经选中的那些字不该凭空消失），只是不再跟随指针。
bool Input::continuesGestureOutsideWindow() const {
  return selecting_ || View::continuesGestureOutsideWindow();
}

void Input::cancelGesture() {
  if (!selecting_) return;
  selecting_ = false;
  pressed = false;
  invalidate();
}

// 失焦：取消选区。
//
// 与 `cancelGesture` 的区别是**选区**去哪：指针离开窗口时选区留着（用户只是
// 把鼠标移开了），而焦点走了之后选区必须清掉——那段高亮已经没有主人了。
//
// 光标位置留在原处（`caret_` 不动）：用户点回来时应该还在刚才那个位置，
// 而不是跳回开头。这同样是系统输入框的行为。
void Input::clearFocus() {
  const bool hadSelection = selectBegin_ != selectEnd_;
  selectBegin_ = selectEnd_ = caret_;
  // `selecting_` 一起清：焦点在拖动中途被抢走（Alt+Tab、弹窗）时，那段
  // 手势已经不成立了，留着会让指针回来时继续扩选。
  selecting_ = false;
  View::clearFocus();
  if (hadSelection) invalidate();
}

bool Input::dispatchWheel(int windowX, int windowY, int delta) {
  if (!visible || !enabled || !multiline) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const Rect area = textRect();
  const int lineH = native::lineHeight(scale(fontSize), bold);
  const int step = lineAdvance();
  const std::vector<VisualLine> lines = layoutLines();
  const int total = static_cast<int>(lines.size() - 1) * step + lineH;
  const int maxScroll = std::max(0, total - area.height());
  if (maxScroll <= 0) return false;
  int next = scrollY_ - (delta * step) / 120;
  if (next == scrollY_ && delta != 0) next = scrollY_ + (delta > 0 ? -1 : 1);
  scrollY_ = std::min(std::max(0, next), maxScroll);
  invalidate();
  return true;
}

bool Input::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  // 双击全选——与所有系统输入框一致。`Window::doubleClick` 已经先给了焦点。
  selectAll();
  selecting_ = false;
  return true;
}

void Input::setCaretToEnd() {
  caret_ = text.size();
  selectBegin_ = selectEnd_ = caret_;
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
}

void Input::eraseRange(std::size_t begin, std::size_t end) {
  if (begin >= end || end > text.size()) return;
  text.erase(begin, end - begin);
  caret_ = begin;
  selectBegin_ = selectEnd_ = caret_;
  ensureCaretVisible();
  updateImeCaret();
  resetCaretBlink();
  invalidate();
  if (onInput) onInput(Value(text));
}

void Input::insertText(const std::string& utf8) {
  deleteSelection();
  text.insert(caret_, utf8);
  caret_ += utf8.size();
  selectBegin_ = selectEnd_ = caret_;
  ensureCaretVisible();
  updateImeCaret();
  resetCaretBlink();
  invalidate();
  if (onInput) onInput(Value(text));
}

void Input::backspace() {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (selectionRange(&begin, &end)) {
    deleteSelection();
    return;
  }
  if (caret_ == 0 || text.empty()) return;
  eraseRange(previousCodepoint(text, caret_), caret_);
}

void Input::eraseForward() {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (selectionRange(&begin, &end)) {
    deleteSelection();
    return;
  }
  if (caret_ >= text.size()) return;
  eraseRange(caret_, nextCodepoint(text, caret_));
}

void Input::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int radius = scale(borderRadius);
  const Theme& t = theme();

  // ── 底色与描边 ──
  //
  // 这里**不描边**：`View::draw` 在子树画完之后统一描（那样整条线才落在
  // 界内、圆角也不被裁）。早先两处都描一次，1px 线于是变成一条深一条浅的
  // 双线——用户看到的「边框像重影」。聚焦色由 `effectiveBorderColor()` 给。
  const Rect area = textRect();
  if (area.isEmpty()) return;

  const int pixelSize = scale(fontSize);
  const Color ink = textRole != nullptr ? t.*textRole : foreground;

  // 文本裁剪到「padX 之后、尾图标之前」的矩形：滚动时不会溢出圆角，也
  // 不会盖到尾图标。用圆角裁剪而不是矩形：文案贴着上/下边缘时方角会在
  // 圆角处露出来。
  canvas.pushClipRound(Rect{all.left + scale(padX), all.top,
                            area.right + scale(tailIconGap), all.bottom},
                       radius);

  // ── 选区 ──
  //
  // 先画底色再画字：选区是字后面的高亮块。起止各加半个字宽没有意义——
  // 按插入点画就是这个字符格的范围，与系统的观感一致。
  std::size_t selBegin = 0;
  std::size_t selEnd = 0;
  const std::string shown = displayText();
  const std::vector<VisualLine> lines = multiline ? layoutLines()
                                                  : std::vector<VisualLine>{};
  const int step = lineAdvance();
  const int lineH = native::lineHeight(pixelSize, bold);
  if (selectionRange(&selBegin, &selEnd)) {
    if (multiline) {
      for (std::size_t i = 0; i < lines.size(); ++i) {
        const VisualLine& ln = lines[i];
        const std::size_t b = std::max(selBegin, ln.start);
        const std::size_t e = std::min(selEnd, ln.end);
        const int top = area.top + static_cast<int>(i) * step - scrollY_;
        const int bottom = top + lineH;
        if (bottom < area.top || top > area.bottom) continue;
        if (b < e) {
          const int x1 = area.left + xInLine(ln, b);
          const int x2 = area.left + xInLine(ln, e);
          if (x2 > x1) canvas.fillRect(Rect{x1, top, x2, bottom}, t.selBg);
        }
        // 换行符被选中时，行尾补一小段高亮，提示选区跨到了下一行。
        if (ln.end < shown.size() && shown[ln.end] == '\n' &&
            selBegin <= ln.end && selEnd > ln.end) {
          const int x1 = area.left + (ln.offsets.empty() ? 0 : ln.offsets.back());
          canvas.fillRect(Rect{x1, top, x1 + scale(4), bottom}, t.selBg);
        }
      }
    } else {
      const int x1 = area.left + xForByte(selBegin) - scroll_;
      const int x2 = area.left + xForByte(selEnd) - scroll_;
      if (x2 > x1) {
        canvas.fillRect(Rect{x1, area.top, x2, area.bottom}, t.selBg);
      }
    }
  }

  if (shown.empty()) {
    // 占位提示与光标可以并存：空输入框也要能看见插入点。
    if (!cue.empty()) {
      const Rect cueBox{area.left, area.top, area.right, area.top + lineH};
      canvas.drawText(cue, multiline ? cueBox : area, t.textFaint, pixelSize,
                      bold, 0);
    }
  } else if (multiline) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const VisualLine& ln = lines[i];
      const int top = area.top + static_cast<int>(i) * step - scrollY_;
      if (top + lineH < area.top || top > area.bottom) continue;
      if (ln.end <= ln.start) continue;
      const std::string seg = shown.substr(ln.start, ln.end - ln.start);
      const Rect lineBox{area.left, top, area.right, top + lineH};
      canvas.drawRunAt(seg, ln.offsets, area.left, lineBox, ink, pixelSize,
                       bold);
    }
  } else {
    // ── 逐字画在自己的插入点上，不整串一次画 ──
    //
    // 整串绘制看起来更"正统"，但它会让**已经输入的字**每次按键都动一下：
    // `ClearTypeGridFit` 按整串重新分摊亚像素推进量，字符串一变长分摊就变。
    // 实测「末尾多一个字母」时，24 次里 7 次前面的字形像素变了——用户的原话
    // 是「还没满时，输入新的字，前面的字会轻微后挪」。
    //
    // 逐字绘制时每个字画在 `caretOffsets()[i]` 上（前缀推进量），于是它的
    // 位置只取决于前面有几个字。同一个探针下这个数是 0。
    //
    // 代价是字对之间失去 kerning（中文没有，英文只有 "AV" 这类少数组合）。
    // 输入框里这个取舍是对的：**打字时画面稳定**比几个字距更重要，而系统自带
    // 的输入框同样不保证 kerning。
    canvas.drawRunAt(shown, caretOffsets(), area.left - scroll_, area, ink, pixelSize,
                     bold);
  }

  if (focused && caretVisible) {
    // 1px 竖线 + 普通填充：实测 fillRect 在整数坐标下就是单列实色。
    // 位置与字形同源（xForByte 走的是同一份排版表），所以不会压着字。
    const int bar = std::max(1, scale(1));
    if (multiline) {
      const int index = caretLineIndex();
      const VisualLine& ln = lines[static_cast<std::size_t>(index)];
      const int caretX = area.left + xInLine(ln, caret_);
      const int caretY = area.top + index * step - scrollY_;
      canvas.fillRect(Rect{caretX, caretY, caretX + bar, caretY + lineH},
                      t.accent);
    } else {
      const int caretX = area.left + xForByte(caret_) - scroll_;
      canvas.fillRect(Rect{caretX, area.top, caretX + bar, area.bottom},
                      t.accent);
    }
  }
  canvas.popClip();

  // 多行内容超出可视区时，在右侧画一条细滚动条。
  if (multiline) {
    const int lineH = native::lineHeight(pixelSize, bold);
    const int total = static_cast<int>(lines.size() - 1) * step + lineH;
    const int room = area.height();
    const int maxScroll = std::max(0, total - room);
    if (maxScroll > 0 && room > 0) {
      const int barW = std::max(scale(4), 3);
      const int bx = all.right - scale(8);
      const Rect track{bx, area.top, bx + barW, area.top + room};
      canvas.fillRoundRect(track, std::max(1, barW / 2), 0x22000000);
      int thumbH = room * room / total;
      if (thumbH < scale(20)) thumbH = scale(20);
      if (thumbH > room) thumbH = room;
      const int thumbTop =
          area.top + (room - thumbH) * scrollY_ / maxScroll;
      const Rect thumb{bx, thumbTop, bx + barW, thumbTop + thumbH};
      canvas.fillRoundRect(thumb, std::max(1, barW / 2), 0x66000000);
    }
  }

  // 尾部图标画在裁剪区之外：它不在文本流里，不该被文字裁剪影响。
  if (tailIconVisible && tailIcon != nullptr) {
    tailIcon->drawInto(canvas, tailIconRect(), t.textHead);
  }
}

Value Input::getProperty(const std::string& name) const {
  if (name == "cue") return Value(cue);
  if (name == "password") return Value(password);
  if (name == "multiline") return Value(multiline);
  if (name == "pad_x") return Value(static_cast<long long>(padX));
  // 尾部图标回的是**资源名**（`"search"`），不是 Icon 对象：XML 里写的就是
  // 名字，脚本设完再读回来该拿到同一个东西。Icon 对象没有可比较的形状，
  // 回对象会让「设了没生效」无法断言。
  if (name == "tail_icon") {
    return tailIconVisible && tailIcon ? Value(tailIcon->name()) : Value();
  }
  if (name == "tail_icon_size") return Value(static_cast<long long>(tailIconSize));
  if (name == "tail_icon_gap") return Value(static_cast<long long>(tailIconGap));
  // 选区用两个字节下标给（[begin, end)）：脚本要做「替换选中」这类事
  // 就得拿到这个，而 `text[:a] + text[b:]` 正是它要的形状。
  if (name == "selection") return selectionIndices();
  // 选中的文字（密码框给原文）。`copy()` 的返回值只说明剪贴板写成功，
  // 断言「选中了哪几个字」只能靠它。
  if (name == "selected") return Value(selectedText());
  // 插入点的字节下标。只读：光标位置由点击/按键决定，脚本要挪它应当用
  // `select_range`（那同时定义了选区），而不是直接赋值一个可能越界的下标。
  if (name == "caret") return Value(static_cast<long long>(caret_));
  return View::getProperty(name);
}

// 选区下标的 Value 形式。`getProperty("selection")` 与属性表里的只读项
// 共用这一份：两处各写一遍必然有一处漏掉「没有选区时返回 None」。
Value Input::selectionIndices() const {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!selectionRange(&begin, &end)) return Value();
  Value::List out;
  out.push_back(Value(static_cast<long long>(begin)));
  out.push_back(Value(static_cast<long long>(end)));
  return Value::list(std::move(out));
}

bool Input::setProperty(const std::string& name, const Value& value) {
  if (name == "cue") {
    cue = value.toString();
    invalidate();
    return true;
  }
  if (name == "password") {
    password = value.toBool();
    // 换显示形态后排版表整份失效（掩码与原文的码点数相同，但字形宽度不同）。
    offsetsKey_.clear();
    lines_.clear();
    ensureCaretVisible();
    invalidate();
    return true;
  }
  if (name == "multiline") {
    multiline = value.toBool();
    offsetsKey_.clear();
    lines_.clear();
    scroll_ = 0;
    scrollY_ = 0;
    ensureCaretVisible();
    invalidate();
    return true;
  }
  if (name == "tail_icon") {
    if (value.isNone()) {
      tailIcon.reset();
      tailIconVisible = false;
    } else if (value.type() == Value::Type::kObject) {
      tailIcon = unwrapIcon(value);
      tailIconVisible = tailIcon != nullptr;
    } else {
      std::string error;
      tailIcon = Icon::create(value.toString(), &error);
      if (!tailIcon) {
        diagnose("ui: " + error);
      }
      tailIconVisible = tailIcon != nullptr;
    }
    requestLayout();
    return true;
  }
  if (name == "tail_icon_size") {
    tailIconSize = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "tail_icon_gap") {
    tailIconGap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "pad_x") {
    padX = std::max(0, static_cast<int>(value.toInt()));
    lines_.clear();
    requestLayout();
    return true;
  }
  const bool handled = View::setProperty(name, value);
  // 文字换了、字号换了，排版表都要重算。不清的话光标会按旧表定位。
  // 同时要夹住选区：`text` 变短后旧的字节下标可能指到结尾之外，绘制时
  // `substr(begin, end-begin)` 会抛出去。
  if (handled && (name == "text" || name == "font_size" || name == "bold")) {
    offsetsKey_.clear();
    lines_.clear();
    const std::size_t size = text.size();
    caret_ = std::min(caret_, size);
    selectBegin_ = std::min(selectBegin_, size);
    selectEnd_ = std::min(selectEnd_, size);
    ensureCaretVisible();
  }
  return handled;
}

bool Input::dispatchKey(const std::string& key) {
  // 只在有焦点时响应：否则在别的控件上按退格会删掉这个框里的字。
  if (!focused) return false;

  // ── 修饰键 ──
  //
  // 名字形如 `"Ctrl+C"` / `"Shift+Left"`。**先剥修饰键再比基名**，这样
  // 「Ctrl+Left」不会误中「Left」。剥完还要知道有没有 Ctrl/Shift，所以
  // 分开存两个布尔而不是全塞进一个字符串。
  std::string base = key;
  bool ctrl = false;
  bool shift = false;
  if (base.compare(0, 5, "Ctrl+") == 0) {
    ctrl = true;
    base.erase(0, 5);
  }
  if (base.compare(0, 6, "Shift+") == 0) {
    shift = true;
    base.erase(0, 6);
  }

  if (ctrl) {
    if (base == "A") {
      selectAll();
      return true;
    }
    if (base == "C") {
      return copySelection();
    }
    if (base == "X") {
      return cutSelection();
    }
    if (base == "V") {
      return pasteClipboard();
    }
    if (multiline && base == "Home") {
      return moveCaret(0, shift);
    }
    if (multiline && base == "End") {
      return moveCaret(text.size(), shift);
    }
  }

  if (base == "Backspace") {
    backspace();
    return true;
  }
  if (base == "Delete") {
    eraseForward();
    return true;
  }
  if (multiline && (base == "Up" || base == "Down")) {
    return moveCaretVertical(base == "Up" ? -1 : 1, shift);
  }
  // ── 移动光标 ──
  //
  // Shift 按住 = 扩展选区（锚点不动，光标走）；否则移动光标并清选区。
  // 这是系统输入框的规矩，也是「Shift+点击」「Shift+Left」共用的一套语义。
  if (base == "Left") {
    std::size_t begin = 0;
    std::size_t end = 0;
    const bool hadSelection = selectionRange(&begin, &end);
    // 有选区且**没按 Shift** 时收到选区左端，再按一次才继续往左——与系统
    // 输入框一致。按着 Shift 时不管有没有选区，都是「从光标再往左扩一格」。
    const std::size_t target =
        (!shift && hadSelection) ? begin : previousCodepoint(text, caret_);
    return moveCaret(target, shift);
  }
  if (base == "Right") {
    std::size_t begin = 0;
    std::size_t end = 0;
    const bool hadSelection = selectionRange(&begin, &end);
    const std::size_t target =
        (!shift && hadSelection) ? end : nextCodepoint(text, caret_);
    return moveCaret(target, shift);
  }
  if (base == "Home") {
    if (multiline) {
      const std::vector<VisualLine> lines = layoutLines();
      const int index = caretLineIndex();
      return moveCaret(lines[static_cast<std::size_t>(index)].start, shift);
    }
    return moveCaret(0, shift);
  }
  if (base == "End") {
    if (multiline) {
      const std::vector<VisualLine> lines = layoutLines();
      const int index = caretLineIndex();
      return moveCaret(lines[static_cast<std::size_t>(index)].end, shift);
    }
    return moveCaret(text.size(), shift);
  }
  if (base == "Return") {
    if (multiline) {
      // 多行输入框：Shift+Enter 插入换行，单独 Enter 仍触发提交。
      if (shift || !onSubmit) {
        insertText("\n");
        return true;
      }
      onSubmit(Value(text));
      return true;
    }
    if (onSubmit) {
      onSubmit(Value(text));
      return true;
    }
  }
  // 回车仍然冒泡给窗口（脚本常常把它当「确认」）；这里只是先给 onSubmit
  // 一次机会，消费与否由它自己决定——没有 onSubmit 时不拦。
  return false;
}

// 把光标移到 target。`extend` 为真时保留锚点（Shift 扩展选区），否则清掉。
bool Input::moveCaret(std::size_t target, bool extend) {
  const std::size_t size = text.size();
  const std::size_t from = caret_;
  const std::size_t to = std::min(target, size);
  if (extend) {
    // 锚点只在「本次扩展之前没有选区」时建立：那之前光标在哪，锚点就在哪。
    // 不建的话第一次 Shift+Left 会从 0 开始，于是把整段前缀都选上——那是
    // 「Shift+Home」的行为，不是「往左扩一格」。
    if (selectBegin_ == selectEnd_) selectBegin_ = from;
    selectEnd_ = to;
    caret_ = to;
  } else {
    caret_ = to;
    selectBegin_ = selectEnd_ = to;
  }
  ensureCaretVisible();
  updateImeCaret();
  invalidate();
  return true;
}

bool Input::dispatchText(const std::string& utf8) {
  if (!focused || utf8.empty()) return false;
  // 过滤控制字符：换行由「回车」表达，不该被当成文本插进来。
  std::string filtered;
  filtered.reserve(utf8.size());
  for (char ch : utf8) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    if (byte < 0x20 || byte == 0x7F) continue;
    filtered.push_back(ch);
  }
  if (filtered.empty()) return false;
  insertText(filtered);
  return true;
}

}  // namespace ui
}  // namespace aipy
