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

}  // namespace

struct DiffView::Impl {
  explicit Impl(DiffView* view) : owner(view) {}
  DiffView* owner;
  int removed = 0, added = 0;
  int beforeCount = 0, afterCount = 0;
  int scroll = 0;
  std::vector<unsigned char> removedFlag, addedFlag;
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
      editors[i]->setProperty("line_numbers", Value(owner->lineNumbers));
      editors[i]->setProperty("highlight", Value(owner->highlight));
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

  // 连续删除和新增从同一显示行开始，较短一侧留空，之后的上下文重新对齐。
  std::vector<int> rowsA(n), rowsB(m);
  impl_->removedFlag.clear();
  impl_->addedFlag.clear();
  impl_->removed = impl_->added = 0;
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
    impl_->removed += h.removed;
    impl_->added += h.added;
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

void DiffView::drawSelf(Canvas& canvas) {
  const Rect area = contentRect();
  if (area.isEmpty()) return;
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
