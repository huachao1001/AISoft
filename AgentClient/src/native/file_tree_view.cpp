#include "file_tree_view.h"

#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <vector>

namespace agentclient {
namespace {

using namespace aipy::ui;
using aipy::Value;

Color kindColor(const std::string& kind) {
  if (kind == "A") return 0xFF00762E;
  if (kind == "U") return 0xFF007453;
  if (kind == "R") return 0xFF7322D0;
  if (kind == "M") return 0xFFB45309;
  if (kind == "D") return 0xFFD00023;
  if (kind == "!") return 0xFFB80071;
  if (kind == "I") return 0xFF8C8C8C;
  return 0xFF19191A;
}

std::string lowerAscii(std::string text) {
  for (char& ch : text) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return text;
}

std::string extensionOf(const std::string& label) {
  const std::size_t dot = label.find_last_of('.');
  if (dot == std::string::npos || dot + 1 >= label.size()) return std::string();
  return lowerAscii(label.substr(dot + 1));
}

class FileTreeRow final : public View {
 public:
  FileTreeRow() {
    background = kNoColor;
    borderWidth = 0;
  }

  void configure(bool dir, const std::string& label, const std::string& status,
                 Color labelColor, Color iconColor, Color statusColor,
                 const IconPtr& icon, int fontSize) {
    dir_ = dir;
    label_ = label;
    status_ = status;
    labelColor_ = labelColor;
    iconColor_ = iconColor;
    statusColor_ = statusColor;
    icon_ = icon;
    fontSize_ = fontSize;
    invalidateSelf();
  }

  void drawSelf(Canvas& canvas) override {
    const Rect box = localRect();
    if (box.isEmpty()) return;
    const int fontPx = std::max(1, scale(fontSize_));
    const int iconSide = scale(14);
    const int gap = scale(4);
    int left = 0;
    if (!dir_ && icon_) {
      const int top = box.height() / 2 - iconSide / 2;
      icon_->drawInto(canvas, Rect{0, top, iconSide, top + iconSide}, iconColor_);
      left = iconSide + gap;
    }
    const int statusFont = std::max(1, scale(11));
    const bool showStatus = !status_.empty() && status_ != "I";
    const int statusW = showStatus ? scale(20) : 0;
    const int statusGap = showStatus ? gap : 0;
    const int labelRight = std::max(left, box.width() - statusW - statusGap);
    if (!label_.empty() && labelRight > left) {
      const std::string shown =
          ellipsize(label_, labelRight - left, fontPx, false);
      if (!shown.empty()) {
        canvas.drawRun(shown, Rect{left, 0, labelRight, box.height()},
                       labelColor_, fontPx, false);
      }
    }
    if (showStatus) {
      const int textW = native::measureText(status_, statusFont, false).width;
      const int sx = box.width() - textW - scale(2);
      canvas.drawRun(status_, Rect{sx, 0, box.width(), box.height()},
                     statusColor_, statusFont, false);
    }
  }

 private:
  bool dir_ = false;
  std::string label_;
  std::string status_;
  Color labelColor_ = 0xFF19191A;
  Color iconColor_ = 0xFF4B4F58;
  Color statusColor_ = 0xFF19191A;
  IconPtr icon_;
  int fontSize_ = 12;
};

IconPtr loadIcon(const char* name) {
  std::string error;
  return Icon::fromResource(name, &error);
}

}  // namespace

FileTreeView::FileTreeView() {
  rowHeight = 26;
  indent = 6;
  treePadX = 8;
  fontSize = 12;
  minHeight = 0;
  dirSuffix = "/";
  toggleOnPress = true;
  iconFile_ = loadIcon("images/icon_file");
  iconHtml_ = loadIcon("images/icon_html");
  iconVoice_ = loadIcon("images/icon_voice");
}

void FileTreeView::setStatuses(const Value& value) {
  statuses_.clear();
  if (value.type() == Value::Type::kList) {
    for (const Value& item : value.asList()) statuses_.push_back(item.toString());
  } else if (!value.isNone()) {
    statuses_.push_back(value.toString());
  }
  notifyDataSetChanged();
  invalidate();
}

bool FileTreeView::setProperty(const std::string& name, const Value& value) {
  if (name == "statuses") {
    setStatuses(value);
    return true;
  }
  return TreeView::setProperty(name, value);
}

Value FileTreeView::getProperty(const std::string& name) const {
  if (name == "statuses") {
    Value::List out;
    for (const std::string& status : statuses_) out.push_back(Value(status));
    return Value::list(std::move(out));
  }
  return TreeView::getProperty(name);
}

IconPtr FileTreeView::iconFor(const std::string& label, bool dir) const {
  if (dir) return IconPtr();
  const std::string ext = extensionOf(label);
  if (ext == "html" || ext == "htm" || ext == "vue" || ext == "svelte") {
    return iconHtml_;
  }
  if (ext == "mp3" || ext == "wav" || ext == "ogg" || ext == "flac" ||
      ext == "m4a" || ext == "aac" || ext == "wma") {
    return iconVoice_;
  }
  return iconFile_;
}

ViewPtr FileTreeView::createRowView(int index) {
  (void)index;
  return std::make_shared<FileTreeRow>();
}

void FileTreeView::bindRowView(const ViewPtr& view, int index, const Value& item) {
  if (!view) return;
  TreeView::bindRowView(view, index, item);
  auto row = std::dynamic_pointer_cast<FileTreeRow>(view);
  if (!row) return;
  const int dataIndex = itemIndexOfRow(index);
  const std::string raw = item.isNone() ? std::string() : item.toString();
  bool dir = false;
  if (!dirSuffix.empty() && raw.size() >= dirSuffix.size() &&
      raw.compare(raw.size() - dirSuffix.size(), dirSuffix.size(), dirSuffix) == 0) {
    dir = true;
  }
  const std::string label =
      dir ? raw.substr(0, raw.size() - dirSuffix.size()) : raw;
  std::string kind;
  if (dataIndex >= 0 && dataIndex < static_cast<int>(statuses_.size())) {
    kind = statuses_[static_cast<std::size_t>(dataIndex)];
  }
  const bool isSelected = dataIndex == selected;
  const Color ink = kindColor(kind);
  const Color labelColor = kind.empty() ? 0xFF19191A : ink;
  const Color iconColor =
      isSelected ? labelColor : (kind.empty() ? 0xFF4B4F58 : ink);
  const std::string status = (kind.empty() || kind == "I") ? std::string() : kind;
  row->configure(dir, label, status, labelColor, iconColor, ink,
                 iconFor(label, dir), fontSize);
}

}  // namespace agentclient
