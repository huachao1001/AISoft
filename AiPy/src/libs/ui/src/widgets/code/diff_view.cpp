// DiffView：修改前 / 修改后并排对比。
// 两个面板直接复用 CodeEditor（同一套语言配置、高亮、行号与滚动条），
// CodeView 负责布局，DiffView 负责差异计算、显示行对齐、颜色与滚动联动。
#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aipy {
namespace ui {

namespace {

struct Change {
  int a, removed, b, added;
};

// Git 的非空区段行号从 1 开始；空区段的行号表示插入点之前的行数。
bool parseRange(const char*& p, int& at, int& length) {
  auto number = [&](int& result) {
    const char* start = p;
    result = 0;
    while (*p >= '0' && *p <= '9') {
      if (result > 100000000) return false;
      result = result * 10 + (*p++ - '0');
    }
    return p != start;
  };
  length = 1;
  if (!number(at)) return false;
  if (*p == ',') {
    ++p;
    if (!number(length)) return false;
  }
  if (length) --at;
  return at >= 0;
}

std::vector<Change> gitChanges(const std::string& patch, int n, int m) {
  std::vector<Change> out;
  int i = 0, j = 0;
  std::size_t pos = 0;
  while ((pos = patch.find("\n@@ -", pos)) != std::string::npos) {
    pos += 5;
    const char* p = patch.c_str() + pos;
    Change h{};
    if (!parseRange(p, h.a, h.removed) || *p++ != ' ' || *p++ != '+' ||
        !parseRange(p, h.b, h.added) || h.a < i || h.b < j || h.a - i != h.b - j ||
        h.removed > n - h.a || h.added > m - h.b) return {};
    out.push_back(h);
    i = h.a + h.removed;
    j = h.b + h.added;
  }
  return out;
}

std::vector<std::string_view> linesOf(const std::string& text) {
  std::vector<std::string_view> lines;
  for (std::size_t start = 0; start < text.size();) {
    const auto end = text.find('\n', start);
    lines.emplace_back(text.data() + start,
                       (end == std::string::npos ? text.size() : end) - start);
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return lines;
}

// 两份普通文本没有 Git 区段时，对去掉相同首尾的中间部分做行级 LCS。
std::vector<Change> textChanges(const std::string& before, const std::string& after) {
  if (before == after) return {};
  const auto a = linesOf(before), b = linesOf(after);
  int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
  int start = 0;
  while (start < n && start < m && a[start] == b[start]) ++start;
  while (n > start && m > start && a[n - 1] == b[m - 1]) { --n; --m; }
  if (start == n && start == m) {
    // 唯一的变化是末尾换行符。
    return start ? std::vector<Change>{{start - 1, 1, start - 1, 1}} : std::vector<Change>{};
  }
  if (start == n || start == m || 1LL * (n - start) * (m - start) > 2000000) {
    return {{start, n - start, start, m - start}};
  }
  const int cols = m - start + 1;
  std::vector<int> table((n - start + 1) * cols);
  auto cell = [&](int i, int j) -> int& { return table[(i - start) * cols + j - start]; };
  for (int i = n - 1; i >= start; --i) {
    for (int j = m - 1; j >= start; --j) {
      cell(i, j) = a[i] == b[j] ? cell(i + 1, j + 1) + 1
                                : std::max(cell(i + 1, j), cell(i, j + 1));
    }
  }
  std::vector<Change> changes;
  int i = start, j = start;
  while (i < n || j < m) {
    if (i < n && j < m && a[i] == b[j]) { ++i; ++j; continue; }
    const int x = i, y = j;
    while (i < n || j < m) {
      if (i < n && j < m && a[i] == b[j]) break;
      if (j == m || (i < n && cell(i + 1, j) >= cell(i, j + 1))) ++i;
      else ++j;
    }
    changes.push_back({x, i - x, y, j - y});
  }
  return changes;
}

struct UnifiedRow {
  int kind = 0;  // 0 上下文，1 新增，2 删除，3 折叠的未修改区段
  int line = 0;
  int count = 0;
  std::string text;
};

// 单栏差异：删除行在前、新增行在后，过长的未修改区段折叠成一条提示。
std::vector<UnifiedRow> unifiedRows(const std::string& before,
                                    const std::string& after,
                                    const std::vector<Change>& changes) {
  const auto a = linesOf(before);
  const auto b = linesOf(after);
  const int n = static_cast<int>(a.size());
  const int m = static_cast<int>(b.size());
  std::vector<UnifiedRow> rows;
  int i = 0, j = 0;
  auto addContext = [&](int count) {
    for (int k = 0; k < count && i < n && j < m; ++k, ++i, ++j) {
      UnifiedRow row;
      row.kind = 0;
      row.line = j + 1;
      row.text = std::string(b[static_cast<std::size_t>(j)]);
      rows.push_back(std::move(row));
    }
  };
  for (const auto& h : changes) {
    addContext(std::min(std::max(0, h.a - i), std::max(0, h.b - j)));
    while (i < h.a && i < n) {
      UnifiedRow row;
      row.kind = 2;
      row.line = i + 1;
      row.text = std::string(a[static_cast<std::size_t>(i)]);
      rows.push_back(std::move(row));
      ++i;
    }
    while (j < h.b && j < m) {
      UnifiedRow row;
      row.kind = 1;
      row.line = j + 1;
      row.text = std::string(b[static_cast<std::size_t>(j)]);
      rows.push_back(std::move(row));
      ++j;
    }
    for (int k = 0; k < h.removed && i < n; ++k, ++i) {
      UnifiedRow row;
      row.kind = 2;
      row.line = i + 1;
      row.text = std::string(a[static_cast<std::size_t>(i)]);
      rows.push_back(std::move(row));
    }
    for (int k = 0; k < h.added && j < m; ++k, ++j) {
      UnifiedRow row;
      row.kind = 1;
      row.line = j + 1;
      row.text = std::string(b[static_cast<std::size_t>(j)]);
      rows.push_back(std::move(row));
    }
  }
  while (i < n && j < m) {
    UnifiedRow row;
    row.kind = 0;
    row.line = j + 1;
    row.text = std::string(b[static_cast<std::size_t>(j)]);
    rows.push_back(std::move(row));
    ++i;
    ++j;
  }
  while (i < n) {
    UnifiedRow row;
    row.kind = 2;
    row.line = i + 1;
    row.text = std::string(a[static_cast<std::size_t>(i)]);
    rows.push_back(std::move(row));
    ++i;
  }
  while (j < m) {
    UnifiedRow row;
    row.kind = 1;
    row.line = j + 1;
    row.text = std::string(b[static_cast<std::size_t>(j)]);
    rows.push_back(std::move(row));
    ++j;
  }
  const int context = 2;
  std::vector<UnifiedRow> out;
  std::size_t pos = 0;
  while (pos < rows.size()) {
    if (rows[pos].kind != 0) {
      out.push_back(std::move(rows[pos++]));
      continue;
    }
    std::size_t end = pos;
    while (end < rows.size() && rows[end].kind == 0) ++end;
    const int run = static_cast<int>(end - pos);
    if (run > context * 2 + 1) {
      for (int k = 0; k < context; ++k) out.push_back(std::move(rows[pos + k]));
      UnifiedRow bar;
      bar.kind = 3;
      bar.count = run - context * 2;
      out.push_back(std::move(bar));
      for (int k = run - context; k < run; ++k) out.push_back(std::move(rows[pos + k]));
    } else {
      for (std::size_t k = pos; k < end; ++k) out.push_back(std::move(rows[k]));
    }
    pos = end;
  }
  if (out.empty()) {
    UnifiedRow row;
    row.kind = 0;
    row.line = 1;
    out.push_back(std::move(row));
  }
  // 折叠提示条按两行高度占位，上下各留出间距，避免贴着相邻代码行。
  std::vector<UnifiedRow> spaced;
  spaced.reserve(out.size() + 4);
  for (UnifiedRow& row : out) {
    spaced.push_back(std::move(row));
    if (spaced.back().kind == 3) {
      UnifiedRow spacer;
      spacer.kind = 4;
      spaced.push_back(std::move(spacer));
    }
  }
  return spaced;
}

}  // namespace

struct DiffView::Impl {
  explicit Impl(DiffView* view) : owner(view) {}
  DiffView* owner;
  int removed = 0, added = 0;
  int beforeCount = 0, afterCount = 0;
  int scroll = 0;
  std::vector<unsigned char> removedFlag, addedFlag;
  std::vector<UnifiedRow> unifiedRows;
  std::string path, error;

  void syncEditors() {
    CodePane* editors[2] = {owner->leftPane().get(), owner->rightPane().get()};
    for (int i = 0; i < 2; ++i) {
      if (!editors[i]) continue;
      editors[i]->setProperty("language", Value(owner->language));
      editors[i]->setProperty(
          "font_size",
          Value(static_cast<long long>(owner->fontSize)));
      editors[i]->setProperty(
          "line_height",
          Value(static_cast<long long>(owner->lineHeight)));
      editors[i]->setProperty("line_numbers",
                              Value(!owner->unified && owner->lineNumbers));
      editors[i]->setProperty("pad_x", Value(static_cast<long long>(
                                          owner->unified ? 54 : 12)));
      editors[i]->setProperty("highlight", Value(owner->highlight));
      // 差异视图已有红绿行底色，点击时不再叠加灰色当前行高亮。
      editors[i]->setProperty("show_active_line", Value(false));
      editors[i]->setProperty("highlight_colors", owner->highlightColors);
      editors[i]->setProperty("read_only", Value(true));
    }
  }
};

DiffView::DiffView()
    : CodeView(std::make_shared<CodeEditor>(), std::make_shared<CodeEditor>()),
      impl_(new Impl(this)) {
  for (const auto& editor : {leftPane(), rightPane()}) {
    editor->setProperty("background", Value("transparent"));
    editor->setProperty("border_width", Value(0LL));
    editor->setProperty("pad_x", Value(12LL));
  }
  impl_->syncEditors();
  updateDiff();
}

DiffView::~DiffView() = default;

void DiffView::updateDiff(const std::string& patch) {
  const auto left = std::static_pointer_cast<CodeEditor>(leftPane());
  const auto right = std::static_pointer_cast<CodeEditor>(rightPane());
  left->setProperty("text", Value(before));
  right->setProperty("text", Value(after));
  const int n = impl_->beforeCount = left->lineCount();
  const int m = impl_->afterCount = right->lineCount();
  auto changes = gitChanges(patch, n, m);
  if (changes.empty()) changes = textChanges(left->text, right->text);
  impl_->removed = impl_->added = 0;
  for (const auto& h : changes) {
    impl_->removed += h.removed;
    impl_->added += h.added;
  }
  if (unified) {
    impl_->unifiedRows = unifiedRows(before, after, changes);
    std::string merged;
    for (std::size_t k = 0; k < impl_->unifiedRows.size(); ++k) {
      if (k) merged.push_back('\n');
      if (impl_->unifiedRows[k].kind != 3) merged += impl_->unifiedRows[k].text;
    }
    left->setProperty("text", Value(merged));
    impl_->scroll = 0;
    left->scrollTo(0);
    requestLayout();
    return;
  }
  impl_->unifiedRows.clear();

  // 连续删除和新增从同一显示行开始，较短一侧留空，之后的上下文重新对齐。
  std::vector<int> rowsA(n), rowsB(m);
  impl_->removedFlag.clear();
  impl_->addedFlag.clear();
  int i = 0, j = 0, row = 0;
  for (const auto& h : changes) {
    while (i < h.a) {
      rowsA[i++] = row;
      rowsB[j++] = row++;
    }
    const int end = row + std::max(h.removed, h.added);
    impl_->removedFlag.resize(end, 0);
    impl_->addedFlag.resize(end, 0);
    for (int k = 0; k < h.removed; ++k) {
      rowsA[i++] = row + k;
      impl_->removedFlag[row + k] = 1;
    }
    for (int k = 0; k < h.added; ++k) {
      rowsB[j++] = row + k;
      impl_->addedFlag[row + k] = 1;
    }
    row = end;
  }
  while (i < n || j < m) {
    if (i < n) rowsA[i++] = row;
    if (j < m) rowsB[j++] = row;
    ++row;
  }
  left->setDisplayRows(std::move(rowsA), row);
  right->setDisplayRows(std::move(rowsB), row);
  impl_->scroll = 0;
  left->scrollTo(0);
  right->scrollTo(0);
  requestLayout();
}

void DiffView::setTexts(std::string original, std::string modified,
                        const std::string& patch) {
  impl_->path.clear();
  impl_->error.clear();
  before = std::move(original);
  after = std::move(modified);
  updateDiff(patch);
  invalidateSelf();
}

bool DiffView::loadGit(const std::string& path) {
  std::string base, work, patch;
  if (!native::gitFileDiff(path, &base, &work, &patch, &impl_->error)) return false;
  impl_->path = path;
  impl_->error.clear();
  before = std::move(base);
  after = std::move(work);
  beforeTitle = "HEAD";
  afterTitle = "工作区";
  // 从文件后缀选择已有的高亮方案，语言别名交给 CodeEditor 统一处理。
  const auto dot = path.find_last_of('.');
  const auto slash = path.find_last_of("/\\");
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
    leftPane()->setProperty("language", Value(path.substr(dot + 1)));
    language = leftPane()->getProperty("language").toString();
  }
  impl_->syncEditors();
  updateDiff(patch);
  return true;
}

void DiffView::onSyncScroll(CodePane* source) {
  if (source) impl_->scroll = source->scrollPixels();
  // 两个编辑器使用同一套显示行，像素偏移相同即代表相同的对比位置。
  for (CodePane* pane : {leftPane().get(), rightPane().get()}) {
    if (pane != source && pane->visible) pane->scrollToPixels(impl_->scroll);
  }
  if (!source) impl_->scroll = primaryPane().scrollPixels();
}

bool DiffView::dispatchWheel(int x, int y, int delta) {
  if (!visible || !enabled || !absoluteBounds().contains(x, y)) return false;
  if (!syncScroll()) return View::dispatchWheel(x, y, delta);
  CodePane& pane = mode() == Mode::Split && rightPane()->absoluteBounds().contains(x, y)
                       ? *rightPane() : primaryPane();
  pane.scrollByWheel(delta);
  return true;
}

int DiffView::headerHeight() const { return unified ? 0 : scale(30); }

bool DiffView::onCollapsedRow(int windowX, int windowY) const {
  if (!unified) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const Rect box = leftPane()->bounds();
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  if (lx < box.left || lx >= box.right || ly < box.top) return false;
  const int line = leftPane()->linePixels();
  if (line <= 0) return false;
  const int contentY = ly - box.top + leftPane()->scrollPixels();
  const int index = contentY / line;
  if (index < 0 || index >= static_cast<int>(impl_->unifiedRows.size())) {
    return false;
  }
  // 只有折叠提示条本身拦截点击；上下空白占位行仍可起选。
  return impl_->unifiedRows[static_cast<std::size_t>(index)].kind == 3;
}

bool DiffView::dispatchMouseDown(int windowX, int windowY) {
  if (onCollapsedRow(windowX, windowY)) return true;
  return CodeView::dispatchMouseDown(windowX, windowY);
}

bool DiffView::dispatchMouseUp(int windowX, int windowY) {
  // 抬起事件必须交给编辑栏，否则拖选跨过折叠条松手会残留选中态。
  return CodeView::dispatchMouseUp(windowX, windowY);
}

bool DiffView::dispatchDoubleClick(int windowX, int windowY) {
  if (onCollapsedRow(windowX, windowY)) return true;
  return CodeView::dispatchDoubleClick(windowX, windowY);
}

void DiffView::dispatchMouseMove(int windowX, int windowY) {
  CodeView::dispatchMouseMove(windowX, windowY);
}

void DiffView::drawSelf(Canvas& canvas) {
  const Rect area = contentRect();
  if (area.isEmpty()) return;
  if (unified) {
    const CodePane& pane = *leftPane();
    const Rect box = pane.bounds();
    const int top = box.top;
    const int line = pane.linePixels();
    const int scroll = pane.scrollPixels();
    const int fontPx = std::max(1, scale(12));
    const int gutter = scale(52);
    const int sepX = area.left + gutter;
    for (std::size_t i = 0; i < impl_->unifiedRows.size(); ++i) {
      const UnifiedRow& row = impl_->unifiedRows[i];
      const int y = top + static_cast<int>(i) * line - scroll;
      if (y + line <= area.top || y >= area.bottom) continue;
      if (row.kind == 1) {
        canvas.fillRect(Rect{area.left, y, area.right, y + line}, 0xFFE6F4EA);
        canvas.fillRect(Rect{area.left, y, area.left + std::max(2, scale(4)),
                             y + line},
                        0xFF2DA44E);
      } else if (row.kind == 2) {
        canvas.fillRect(Rect{area.left, y, area.right, y + line}, 0xFFFBE9EB);
        canvas.fillRect(Rect{area.left, y, area.left + std::max(2, scale(4)),
                             y + line},
                        0xFFCF222E);
      } else if (row.kind == 3) {
        const int pad = scale(18);
        const int barH = scale(32);
        const int barTop = y + line - barH / 2;
        const Rect bar{area.left + pad, barTop,
                       area.right - pad, barTop + barH};
        canvas.fillRoundRect(bar, scale(5), 0xFFF3F3F3);
        const std::string label =
            std::to_string(row.count) + " unmodified lines";
        canvas.drawRun(label,
                       Rect{bar.left + scale(7), bar.top, bar.right - scale(7),
                            bar.bottom},
                       0xFF666666, std::max(1, scale(13)), false);
        continue;
      } else if (row.kind == 4) {
        continue;
      }
      canvas.fillRect(Rect{sepX, y, sepX + std::max(1, scale(1)), y + line},
                      0xFFE8EAED);
      const std::string number = std::to_string(row.line);
      const int w = native::advanceText(number, fontPx, false);
      const int nx = sepX - scale(10) - w;
      const Color numberInk = row.kind == 1
                                  ? 0xFF2DA44E
                                  : (row.kind == 2 ? 0xFFCF222E : 0xFF6B7280);
      canvas.drawRun(number, Rect{nx, y, nx + w + scale(4), y + line},
                     numberInk, fontPx, false);
    }
    return;
  }
  const int top = primaryPane().bounds().top;
  canvas.fillRect(Rect{area.left, area.top, area.right, top}, 0xFFF3F4F6);
  const int pad = scale(12);
  // 标题和行底色使用分栏布局给出的实际矩形，拖动后仍与编辑器对齐。
  auto drawPane = [&](const CodePane& pane, const std::string& title,
                      const std::vector<unsigned char>& changed, Color color) {
    if (!pane.visible) return;
    const Rect box = pane.bounds();
    if (box.width() > 2 * pad) {
      canvas.drawRun(title, Rect{box.left + pad, area.top, box.right - pad, top},
                     0xFF374151, std::max(1, scale(12)), true);
    }
    if (box.isEmpty()) return;
    const int line = pane.linePixels();
    const int scroll = pane.scrollPixels();
    canvas.pushClip(box);
    for (int i = scroll / line; i < static_cast<int>(changed.size()); ++i) {
      const int y = top + i * line - scroll;
      if (y >= box.bottom) break;
      if (changed[i]) canvas.fillRect(Rect{box.left, y, box.right, y + line}, color);
    }
    canvas.popClip();
  };
  drawPane(*leftPane(), beforeTitle, impl_->removedFlag, 0x22D73A49);
  drawPane(*rightPane(), afterTitle, impl_->addedFlag, 0x222EA043);
}

bool DiffView::setProperty(const std::string& name, const Value& value) {
  if (name == "git_path") return loadGit(value.toString());
  if (name == "before") {
    const std::string next = value.toString();
    if (next != before) {
      before = next;
      impl_->path.clear();
      impl_->error.clear();
      updateDiff();
      invalidateSelf();
    }
    return true;
  }
  if (name == "after") {
    const std::string next = value.toString();
    if (next != after) {
      after = next;
      impl_->path.clear();
      impl_->error.clear();
      updateDiff();
      invalidateSelf();
    }
    return true;
  }
  if (name == "language") {
    const std::string next = value.toString();
    if (next != language) {
      language = next;
      impl_->syncEditors();
      invalidateSelf();
    }
    return true;
  }
  if (name == "before_title") {
    beforeTitle = value.toString();
    invalidateSelf();
    return true;
  }
  if (name == "after_title") {
    afterTitle = value.toString();
    invalidateSelf();
    return true;
  }
  if (name == "font_size") {
    fontSize = std::max(1, static_cast<int>(value.toInt()));
    impl_->syncEditors();
    invalidateSelf();
    return true;
  }
  if (name == "line_height") {
    lineHeight = std::max(0, static_cast<int>(value.toInt()));
    impl_->syncEditors();
    invalidateSelf();
    return true;
  }
  if (name == "line_numbers") {
    lineNumbers = value.toBool();
    impl_->syncEditors();
    invalidateSelf();
    return true;
  }
  if (name == "highlight") {
    highlight = value.toBool();
    impl_->syncEditors();
    invalidateSelf();
    return true;
  }
  if (name == "highlight_colors") {
    highlightColors = value;
    impl_->syncEditors();
    invalidateSelf();
    return true;
  }
  if (name == "unified") {
    const bool next = value.toBool();
    if (next != unified) {
      unified = next;
      setMode(unified ? Mode::Editor : Mode::Split);
      impl_->syncEditors();
      updateDiff();
      invalidateSelf();
    }
    return true;
  }
  return CodeView::setProperty(name, value);
}

Value DiffView::getProperty(const std::string& name) const {
  if (name == "git_path") return Value(impl_->path);
  if (name == "git_error") return Value(impl_->error);
  if (name == "before") return Value(before);
  if (name == "after") return Value(after);
  if (name == "language") return Value(language);
  if (name == "before_title") return Value(beforeTitle);
  if (name == "after_title") return Value(afterTitle);
  if (name == "font_size") {
    return Value(static_cast<long long>(fontSize));
  }
  if (name == "line_height") {
    return Value(static_cast<long long>(lineHeight));
  }
  if (name == "line_numbers") return Value(lineNumbers);
  if (name == "highlight") return Value(highlight);
  if (name == "unified") return Value(unified);
  if (name == "highlight_colors") return highlightColors;
  if (name == "removed_lines") {
    return Value(static_cast<long long>(impl_->removed));
  }
  if (name == "added_lines") {
    return Value(static_cast<long long>(impl_->added));
  }
  if (name == "line_count_before") {
    return Value(static_cast<long long>(impl_->beforeCount));
  }
  if (name == "line_count_after") {
    return Value(static_cast<long long>(impl_->afterCount));
  }
  return CodeView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
