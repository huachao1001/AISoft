#include "file_tree_view.h"

#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <cctype>
#include <map>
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
  if (kind == "MIX") return 0xFFB45309;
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

struct TypeIcon {
  const char* icon;
  unsigned int color;
};

// 与 Python 端 _file_type_icon 保持一致：VS Code 现代文件图标与配色。
TypeIcon typeIconFor(const std::string& label) {
  const std::string base = lowerAscii(label);
  if (base == "readme" || base == "readme.md" || base == "readme.txt" ||
      base == "readme.rst") {
    return TypeIcon{"fileicon_info", 0xFF498BA7};
  }
  if (base == "license" || base == "licence" || base == "license.txt" ||
      base == "licence.txt" || base == "license.md" ||
      base == "licence.md" || base == "copying") {
    return TypeIcon{"fileicon_license", 0xFFB7B73B};
  }
  if (base == "todo" || base == "todo.txt" || base == "todo.md") {
    return TypeIcon{"fileicon_todo", 0xFF7FAE42};
  }
  if (base == "cmakelists.txt") {
    return TypeIcon{"fileicon_makefile", 0xFF498BA7};
  }
  if (base == "makefile" || base == "gnumakefile") {
    return TypeIcon{"fileicon_makefile", 0xFFCC6D2E};
  }
  if (base == "dockerfile" || base.compare(0, 11, "dockerfile.") == 0) {
    return TypeIcon{"fileicon_file", 0xFF1D63ED};
  }
  if (base == ".gitignore" || base == ".gitattributes" ||
      base == ".gitmodules" || base == ".gitkeep") {
    return TypeIcon{"fileicon_git", 0xFF3B4B52};
  }
  static const std::map<std::string, TypeIcon> kTypes = {
      {"py", {"fileicon_python", 0xFF498BA7}},
      {"pyw", {"fileicon_python", 0xFF498BA7}},
      {"cpp", {"fileicon_cpp", 0xFF498BA7}},
      {"cc", {"fileicon_cpp", 0xFF498BA7}},
      {"cxx", {"fileicon_cpp", 0xFF498BA7}},
      {"h", {"fileicon_c", 0xFF9068B0}},
      {"hh", {"fileicon_cpp", 0xFF9068B0}},
      {"hpp", {"fileicon_cpp", 0xFF9068B0}},
      {"hxx", {"fileicon_cpp", 0xFF9068B0}},
      {"c", {"fileicon_c", 0xFF498BA7}},
      {"cs", {"fileicon_c-sharp", 0xFF498BA7}},
      {"java", {"fileicon_java", 0xFFB8383D}},
      {"js", {"fileicon_file", 0xFFB7B73B}},
      {"mjs", {"fileicon_file", 0xFFB7B73B}},
      {"cjs", {"fileicon_file", 0xFFB7B73B}},
      {"jsx", {"fileicon_react", 0xFF498BA7}},
      {"tsx", {"fileicon_react", 0xFF498BA7}},
      {"ts", {"fileicon_file", 0xFF498BA7}},
      {"mts", {"fileicon_file", 0xFF498BA7}},
      {"cts", {"fileicon_file", 0xFF498BA7}},
      {"vue", {"fileicon_vue", 0xFF7FAE42}},
      {"svelte", {"fileicon_svelte", 0xFFB8383D}},
      {"go", {"fileicon_go2", 0xFF498BA7}},
      {"rs", {"fileicon_rust", 0xFF627379}},
      {"php", {"fileicon_php", 0xFF9068B0}},
      {"phtml", {"fileicon_php", 0xFF9068B0}},
      {"rb", {"fileicon_ruby", 0xFFB8383D}},
      {"rake", {"fileicon_ruby", 0xFFB8383D}},
      {"gemspec", {"fileicon_ruby", 0xFFB8383D}},
      {"swift", {"fileicon_swift", 0xFFCC6D2E}},
      {"kt", {"fileicon_kotlin", 0xFFCC6D2E}},
      {"kts", {"fileicon_kotlin", 0xFFCC6D2E}},
      {"scala", {"fileicon_scala", 0xFFB8383D}},
      {"sc", {"fileicon_scala", 0xFFB8383D}},
      {"lua", {"fileicon_lua", 0xFF498BA7}},
      {"sh", {"fileicon_shell", 0xFF7FAE42}},
      {"bash", {"fileicon_shell", 0xFF7FAE42}},
      {"zsh", {"fileicon_shell", 0xFF7FAE42}},
      {"fish", {"fileicon_shell", 0xFF7FAE42}},
      {"ps1", {"fileicon_powershell", 0xFF498BA7}},
      {"psm1", {"fileicon_powershell", 0xFF498BA7}},
      {"psd1", {"fileicon_powershell", 0xFF498BA7}},
      {"html", {"fileicon_html", 0xFF498BA7}},
      {"htm", {"fileicon_html", 0xFF498BA7}},
      {"xhtml", {"fileicon_html", 0xFF498BA7}},
      {"css", {"fileicon_file", 0xFF498BA7}},
      {"scss", {"fileicon_sass", 0xFFDD4B78}},
      {"sass", {"fileicon_sass", 0xFFDD4B78}},
      {"less", {"fileicon_less", 0xFF498BA7}},
      {"json", {"fileicon_json", 0xFFB7B73B}},
      {"jsonc", {"fileicon_json", 0xFFB7B73B}},
      {"md", {"fileicon_markdown", 0xFF498BA7}},
      {"markdown", {"fileicon_markdown", 0xFF498BA7}},
      {"rst", {"fileicon_markdown", 0xFF498BA7}},
      {"adoc", {"fileicon_markdown", 0xFF498BA7}},
      {"xml", {"fileicon_xml", 0xFFCC6D2E}},
      {"xaml", {"fileicon_xml", 0xFFCC6D2E}},
      {"xsl", {"fileicon_xml", 0xFFCC6D2E}},
      {"xslt", {"fileicon_xml", 0xFFCC6D2E}},
      {"plist", {"fileicon_xml", 0xFFCC6D2E}},
      {"csproj", {"fileicon_xml", 0xFFCC6D2E}},
      {"props", {"fileicon_xml", 0xFFCC6D2E}},
      {"targets", {"fileicon_xml", 0xFFCC6D2E}},
      {"svg", {"fileicon_svg", 0xFF9068B0}},
      {"yml", {"fileicon_file", 0xFF9068B0}},
      {"yaml", {"fileicon_file", 0xFF9068B0}},
      {"ini", {"fileicon_config", 0xFF627379}},
      {"cfg", {"fileicon_config", 0xFF627379}},
      {"conf", {"fileicon_config", 0xFF627379}},
      {"properties", {"fileicon_config", 0xFF627379}},
      {"env", {"fileicon_config", 0xFF627379}},
      {"editorconfig", {"fileicon_config", 0xFF627379}},
      {"toml", {"fileicon_config", 0xFF627379}},
      {"mk", {"fileicon_makefile", 0xFFCC6D2E}},
      {"cmake", {"fileicon_makefile", 0xFFCC6D2E}},
      {"png", {"fileicon_image", 0xFF9068B0}},
      {"jpg", {"fileicon_image", 0xFF9068B0}},
      {"jpeg", {"fileicon_image", 0xFF9068B0}},
      {"gif", {"fileicon_image", 0xFF9068B0}},
      {"bmp", {"fileicon_image", 0xFF9068B0}},
      {"webp", {"fileicon_image", 0xFF9068B0}},
      {"ico", {"fileicon_image", 0xFF9068B0}},
      {"mp3", {"fileicon_audio", 0xFF9068B0}},
      {"wav", {"fileicon_audio", 0xFF9068B0}},
      {"pcm", {"fileicon_audio", 0xFF9068B0}},
      {"ogg", {"fileicon_audio", 0xFF9068B0}},
      {"flac", {"fileicon_audio", 0xFF9068B0}},
      {"m4a", {"fileicon_audio", 0xFF9068B0}},
      {"aac", {"fileicon_audio", 0xFF9068B0}},
      {"wma", {"fileicon_audio", 0xFF9068B0}},
      {"mp4", {"fileicon_video", 0xFFDD4B78}},
      {"webm", {"fileicon_video", 0xFFDD4B78}},
      {"mov", {"fileicon_video", 0xFFDD4B78}},
      {"avi", {"fileicon_video", 0xFFDD4B78}},
      {"mkv", {"fileicon_video", 0xFFDD4B78}},
      {"m4v", {"fileicon_video", 0xFFDD4B78}},
      {"wmv", {"fileicon_video", 0xFFDD4B78}},
      {"flv", {"fileicon_video", 0xFFDD4B78}},
      {"mpeg", {"fileicon_video", 0xFFDD4B78}},
      {"mpg", {"fileicon_video", 0xFFDD4B78}},
      {"3gp", {"fileicon_video", 0xFFDD4B78}},
      {"pdf", {"fileicon_pdf", 0xFFB8383D}},
      {"zip", {"fileicon_zip", 0xFFB8383D}},
      {"jar", {"fileicon_zip", 0xFFB8383D}},
      {"7z", {"fileicon_zip", 0xFFB8383D}},
      {"rar", {"fileicon_zip", 0xFFB8383D}},
      {"tar", {"fileicon_zip", 0xFFB8383D}},
      {"gz", {"fileicon_zip", 0xFFB8383D}},
      {"ipynb", {"fileicon_notebook", 0xFF498BA7}},
      {"txt", {"fileicon_file", 0xFF6D8086}},
      {"log", {"fileicon_file", 0xFF6D8086}},
      {"lock", {"fileicon_lock", 0xFF7FAE42}},
      {"r", {"fileicon_r", 0xFF498BA7}},
      {"rmd", {"fileicon_r", 0xFF498BA7}},
      {"tex", {"fileicon_tex", 0xFF498BA7}},
      {"latex", {"fileicon_tex", 0xFF498BA7}},
  };
  const std::string ext = extensionOf(label);
  auto it = kTypes.find(ext);
  if (it != kTypes.end()) return it->second;
  return TypeIcon{"fileicon_file", 0xFF6D8086};
}

// 对齐 VS Code Windows 文件树：拉丁字符用 Segoe UI，中文回退到微软雅黑 UI。
const char* const kTreeFontFamily = "Segoe UI";
const char* const kTreeCjkFamily = "Microsoft YaHei UI";
const char* const kTreeEllipsis = "\xE2\x80\xA6";
constexpr int kTreeIconSize = 16;
constexpr int kTreeIconGap = 4;
// 右侧给浮层滚动条留出安全区：滚动条轨道/悬停滑块最宽 8px，再留 6px 呼吸
// 空间，避免状态标记或省略后的文件名被滚动条压住。
constexpr int kTreeRightPadding = 14;

struct Utf8Char {
  std::size_t at = 0;
  std::size_t len = 1;
  unsigned int cp = 0;
};

std::vector<Utf8Char> decodeUtf8(const std::string& text) {
  std::vector<Utf8Char> out;
  out.reserve(text.size());
  for (std::size_t at = 0; at < text.size();) {
    const unsigned char lead = static_cast<unsigned char>(text[at]);
    Utf8Char item;
    item.at = at;
    if (lead < 0x80) {
      item.cp = lead;
    } else if ((lead & 0xE0) == 0xC0 && at + 1 < text.size()) {
      item.len = 2;
      item.cp = ((lead & 0x1F) << 6) |
                (static_cast<unsigned char>(text[at + 1]) & 0x3F);
    } else if ((lead & 0xF0) == 0xE0 && at + 2 < text.size()) {
      item.len = 3;
      item.cp = ((lead & 0x0F) << 12) |
                ((static_cast<unsigned char>(text[at + 1]) & 0x3F) << 6) |
                (static_cast<unsigned char>(text[at + 2]) & 0x3F);
    } else if ((lead & 0xF8) == 0xF0 && at + 3 < text.size()) {
      item.len = 4;
      item.cp = ((lead & 0x07) << 18) |
                ((static_cast<unsigned char>(text[at + 1]) & 0x3F) << 12) |
                ((static_cast<unsigned char>(text[at + 2]) & 0x3F) << 6) |
                (static_cast<unsigned char>(text[at + 3]) & 0x3F);
    } else {
      item.cp = lead;
    }
    out.push_back(item);
    at += item.len;
  }
  return out;
}

bool isCjkCodepoint(unsigned int cp) {
  return (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) ||
         (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FA1F);
}

struct FontRun {
  std::string text;
  std::string family;
};

std::vector<FontRun> splitFontRuns(const std::string& text,
                                   const std::string& primary) {
  std::vector<FontRun> runs;
  const std::string latin = primary.empty() ? kTreeFontFamily : primary;
  for (const Utf8Char& ch : decodeUtf8(text)) {
    const std::string& family =
        isCjkCodepoint(ch.cp) ? std::string(kTreeCjkFamily) : latin;
    if (!runs.empty() && runs.back().family == family) {
      runs.back().text.append(text, ch.at, ch.len);
    } else {
      FontRun run;
      run.family = family;
      run.text = text.substr(ch.at, ch.len);
      runs.push_back(std::move(run));
    }
  }
  return runs;
}

int measureTreeText(const std::string& text, int fontPx,
                    const std::string& primary) {
  if (text.empty() || fontPx <= 0) return 0;
  int total = 0;
  for (const FontRun& run : splitFontRuns(text, primary)) {
    total += native::advanceTextStyled(run.text, fontPx, false, false, false,
                                       run.family);
  }
  return total;
}

std::string ellipsizeTreeText(const std::string& text, int maxWidth, int fontPx,
                              const std::string& primary) {
  if (text.empty() || maxWidth <= 0) return std::string();
  if (measureTreeText(text, fontPx, primary) <= maxWidth) return text;
  const std::string ellipsis(kTreeEllipsis);
  const int reserve = measureTreeText(ellipsis, fontPx, primary);
  std::string prefix = text;
  while (!prefix.empty()) {
    const unsigned char tail = static_cast<unsigned char>(prefix.back());
    std::size_t cut = prefix.size() - 1;
    while (cut > 0 && (tail & 0xC0) == 0x80 &&
           (static_cast<unsigned char>(prefix[cut]) & 0xC0) == 0x80) {
      --cut;
    }
    prefix.resize(cut);
    if (measureTreeText(prefix, fontPx, primary) + reserve <= maxWidth) {
      return prefix + ellipsis;
    }
  }
  return ellipsis;
}

void drawTreeText(Canvas& canvas, const std::string& text, int left, int right,
                  int top, int bottom, Color color, int fontPx,
                  const std::string& primary) {
  int cursor = left;
  for (const FontRun& run : splitFontRuns(text, primary)) {
    if (cursor >= right) break;
    const int width = native::advanceTextStyled(run.text, fontPx, false, false,
                                                false, run.family);
    canvas.drawRunStyled(run.text, Rect{cursor, top, right, bottom}, color,
                         fontPx, false, false, run.family);
    cursor += width;
  }
}

class FileTreeRow final : public View {
 public:
  FileTreeRow() {
    background = kNoColor;
    borderWidth = 0;
  }

  void configure(bool dir, const std::string& label, const std::string& status,
                 Color labelColor, Color iconColor, Color statusColor,
                 const IconPtr& icon, int fontSize, const std::string& family) {
    dir_ = dir;
    label_ = label;
    status_ = status;
    labelColor_ = labelColor;
    iconColor_ = iconColor;
    statusColor_ = statusColor;
    icon_ = icon;
    fontSize_ = fontSize;
    family_ = family;
    invalidateSelf();
  }

  void drawSelf(Canvas& canvas) override {
    const Rect box = localRect();
    if (box.isEmpty()) return;
    const int fontPx = std::max(1, scale(fontSize_));
    // 与 VS Code 文件树相同的 16px 图标格：矢量 SVG 按 viewBox 原尺寸落像素，
    // 不缩放、不发虚。目录行不画图标，但名称仍从同一位置起，层级才对齐。
    const int iconSide = scale(kTreeIconSize);
    const int gap = scale(kTreeIconGap);
    const int left = iconSide + gap;
    if (!dir_ && icon_) {
      const int top = box.height() / 2 - iconSide / 2;
      icon_->drawInto(canvas, Rect{0, top, iconSide, top + iconSide}, iconColor_);
    }
    const int statusFont = std::max(1, scale(11));
    const bool showStatus = !status_.empty() && status_ != "I";
    const int statusW = showStatus ? scale(20) : 0;
    const int statusGap = showStatus ? gap : 0;
    const int contentRight =
        std::max(left, box.width() - scale(kTreeRightPadding));
    const int labelRight = std::max(left, contentRight - statusW - statusGap);
    if (!label_.empty() && labelRight > left) {
      const std::string shown =
          ellipsizeTreeText(label_, labelRight - left, fontPx, family_);
      if (!shown.empty()) {
        drawTreeText(canvas, shown, left, labelRight, 0, box.height(),
                     labelColor_, fontPx, family_);
      }
    }
    if (showStatus) {
      if (status_ == "MIX") {
        const int radius = std::max(3, scale(4));
        const int cx = contentRight - scale(10);
        const int cy = box.height() / 2;
        canvas.fillEllipse(
            Rect{cx - radius, cy - radius, cx + radius, cy + radius},
            statusColor_);
      } else {
        const int textW = measureTreeText(status_, statusFont, family_);
        const int sx = contentRight - textW - scale(2);
        drawTreeText(canvas, status_, sx, contentRight, 0, box.height(),
                     statusColor_, statusFont, family_);
      }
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
  int fontSize_ = 13;
  std::string family_ = kTreeFontFamily;
};

IconPtr loadIcon(const char* name) {
  std::string error;
  return Icon::fromResource(name, &error);
}

}  // namespace

FileTreeView::FileTreeView() {
  // 对齐 VS Code Windows 资源管理器：22px 行高、13px 字号、8px 层级缩进、
  // 2px 左边距 + 16px 图标/箭头格 + 4px 间隙（文字起点 22 + 8×层级）。
  rowHeight = 22;
  indent = 8;
  treePadX = 2;
  fontSize = 13;
  fontFamily = kTreeFontFamily;
  chevronSize = kTreeIconSize;
  vectorChevrons = true;
  minHeight = 0;
  dirSuffix = "/";
  toggleOnPress = true;
  iconFile_ = loadIcon("images/fileicon_file");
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
  const std::string stem = typeIconFor(label).icon;
  auto it = typeIcons_.find(stem);
  if (it != typeIcons_.end()) return it->second;
  const std::string resource = "images/" + stem;
  IconPtr icon = loadIcon(resource.c_str());
  if (!icon) icon = iconFile_;
  typeIcons_[stem] = icon;
  return icon;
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
  // 行视图从「图标/箭头格」的起点开始：文件图标与目录箭头同格，名称再统一
  // 偏移 16px 图标格 + 4px 间隙，与 VS Code 的层级对齐方式一致。
  const int depth = dataIndex >= 0 ? depthOf(dataIndex) : 0;
  row->x = treePadX + depth * indent;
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
      dir ? (isSelected ? labelColor : 0xFF4B4F58) : typeIconFor(label).color;
  const std::string status = (kind.empty() || kind == "I") ? std::string() : kind;
  // 混合状态圆点沿用 M 的色相，但降低不透明度避免过于抢眼。
  const Color statusColor = kind == "MIX" ? 0x99B45309 : ink;
  row->configure(dir, label, status, labelColor, iconColor, statusColor,
                 iconFor(label, dir), fontSize, fontFamily);
}

bool FileTreeView::dispatchRightClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  if (!absoluteBounds().contains(windowX, windowY)) return false;
  const int row = rowAt(windowX, windowY);
  if (row < 0) return false;
  const int dataIndex = itemIndexOfRow(row);
  if (dataIndex < 0) return false;
  selected = dataIndex;
  invalidate();
  if (onRightClick) {
    Value::List event;
    event.push_back(Value(static_cast<long long>(dataIndex)));
    event.push_back(Value(static_cast<long long>(windowX)));
    event.push_back(Value(static_cast<long long>(windowY)));
    onRightClick(Value::list(std::move(event)));
    return true;
  }
  return false;
}

}  // namespace agentclient
