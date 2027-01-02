// MarkdownPreview：只读 Markdown 富文本预览控件。
//
// 排版语义与聊天区原先的 Python 渲染保持一致（标题、段落、列表、代码块、
// 引用、表格、分隔线与行内样式），但这里用系统库自己的文本度量与绘制入口，
// 从而天然复用彩色 emoji、粗体字重、选区与统一滚动条。
#include "aipy/json/codec.h"
#include "aipy/ui/ui.h"
#include "core/mini_regex.h"
#include "core/scrollbar.h"
#include "platform/native.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace aipy {
namespace ui {
namespace {

constexpr Color kBody = 0xFF1F1F24;
constexpr Color kStrong = 0xFF111114;
constexpr Color kMuted = 0xFF6E6E76;
constexpr Color kInlineCode = 0xFFB23A48;
constexpr Color kLink = 0xFF1F6FEB;
constexpr Color kCodeText = 0xFF24292F;
constexpr Color kCodeBg = 0xFFF1F2F5;
constexpr Color kCodeBorder = 0xFFE2E4E9;
constexpr Color kQuoteText = 0xFF55555D;
constexpr Color kQuoteBar = 0xFFC9CDD5;
constexpr Color kRule = 0xFFE2E3E7;
constexpr Color kTableSep = 0xFFB8BAC2;
constexpr Color kSelection = 0x662E7CF6;

// 一条自定义 Markdown 语法同时描述匹配范围、显示内容和渲染样式。
struct CustomFormat {
  std::string name;
  std::string pattern;
  bool ignoreCase = false;
  bool hasColor = false;
  Color color = kNoColor;
  bool hasBold = false;
  bool bold = false;
  bool hasItalic = false;
  bool italic = false;
  bool hasFamily = false;
  std::string family;
  bool hasBg = false;
  Color bg = kNoColor;
  bool hasBorderColor = false;
  Color borderColor = kNoColor;
  bool hasBorderWidth = false;
  int borderWidth = 0;
  bool hasBorderRadius = false;
  int borderRadius = 0;
  bool isBlock = false;
  bool lineOnly = false;
  int group = 0;  // 默认显示完整匹配，正数指定要显示的捕获组。
  bool markdown = false;
  bool blockMarkdown = false;
  bool fitWidth = false;
  bool alignRight = false;
  bool trailingLink = false;
  bool singleLine = false;
  int maxWidthPercent = 100;
  bool hasEndRegex = false;
  std::string endPattern;
  MiniRegex endRegex;
  int fontSize = 0;
  int padX = 10;
  int padY = 6;
  int marginTop = 6;
  int marginBottom = 6;
  MiniRegex regex;
};

// 渲染样式：颜色、标题字号、代码块字号与各类间距都可由脚本覆盖。
// 未给出的字段保持默认值；所有尺寸都是设计值，按控件 DPI 缩放。
struct MarkdownStyle {
  Color body = kBody;
  Color strong = kStrong;
  Color muted = kMuted;
  Color inlineCode = kInlineCode;
  Color link = kLink;
  Color linkHover = kNoColor;
  Color codeText = kCodeText;
  Color codeBg = kCodeBg;
  Color codeBorder = kCodeBorder;
  Color quoteText = kQuoteText;
  Color quoteBar = kQuoteBar;
  Color rule = kRule;
  Color tableSep = kTableSep;
  Color tableHeaderBg = 0xFFF6F8FA;
  Color tableHeaderColor = kStrong;
  Color headingColor = kStrong;
  Color tableBg = kNoColor;
  Color taskBoxBg = 0xFFFFFFFF;
  Color taskBoxBorder = 0xFF8C959F;
  Color taskCheck = kLink;
  Color taskCheckInk = 0xFFFFFFFF;
  Color selection = kSelection;

  // 字体与行内/块级自定义外观
  std::string fontFamily;
  int bodyFontSize = 0;  // 0 = 使用控件 font_size
  bool bodyBold = false;
  bool bodyItalic = false;
  Color bodyBg = kNoColor;
  Color bodyBorder = kNoColor;
  int bodyBorderWidth = 0;
  int bodyRadius = 0;

  bool strongBold = true;
  bool strongItalic = false;
  std::string strongFamily;
  Color strongBg = kNoColor;
  Color strongBorder = kNoColor;
  int strongBorderWidth = 0;
  int strongRadius = 0;

  Color emphasisColor = kNoColor;
  bool emphasisBold = false;
  bool emphasisItalic = true;
  std::string emphasisFamily;
  Color emphasisBg = kNoColor;
  Color emphasisBorder = kNoColor;
  int emphasisBorderWidth = 0;
  int emphasisRadius = 0;

  Color strikeColor = kMuted;
  bool strikeBold = false;
  bool strikeItalic = false;
  std::string strikeFamily;
  Color strikeBg = kNoColor;
  Color strikeBorder = kNoColor;
  int strikeBorderWidth = 0;
  int strikeRadius = 0;

  Color inlineCodeBg = 0xFFECEEF1;
  Color inlineCodeBorder = 0xFFD3D6DB;
  int inlineCodeBorderWidth = 1;
  int inlineCodeRadius = 4;
  bool inlineCodeBold = false;
  bool inlineCodeItalic = false;
  std::string inlineCodeFamily;

  Color linkBg = kNoColor;
  Color linkBorder = kNoColor;
  int linkBorderWidth = 0;
  int linkRadius = 0;
  bool linkBold = false;
  bool linkItalic = false;
  std::string linkFamily;

  Color headingBg = kNoColor;
  Color headingBorder = kNoColor;
  int headingBorderWidth = 0;
  int headingRadius = 0;
  std::string headingFamily;
  bool headingItalic = false;

  int codeBorderWidth = 1;
  std::string codeFamily;
  bool codeBold = false;
  bool codeItalic = false;

  Color quoteBg = kNoColor;
  int quoteRadius = 0;
  std::string quoteFamily;
  bool quoteBold = false;
  bool quoteItalic = false;

  int tableRadius = 0;
  std::string tableFamily;
  bool tableBold = false;
  bool tableItalic = false;
  std::string tableHeaderFamily;
  bool tableHeaderBold = true;
  bool tableHeaderItalic = false;

  Color listMarkerColor = kMuted;
  bool listMarkerBold = false;
  bool listMarkerItalic = false;
  std::string listMarkerFamily;

  std::vector<CustomFormat> customFormats;

  int headingSizes[6] = {20, 18, 16, 15, 14, 14};
  int codeFontSize = 13;
  int codeLineHeight = 19;
  int headingLineExtra = 8;

  int paragraphGap = 6;
  int headingTopGap = 4;
  int headingBottomGap = 2;
  int codeOuterGap = 6;
  int codeGap = 8;
  int codePadX = 10;
  int codeRadius = 6;
  int quoteTopGap = 2;
  int quoteBottomGap = 4;
  int quoteIndent = 12;
  int quoteBarWidth = 3;
  int ruleTopGap = 4;
  int ruleBottomGap = 10;
  int listGap = 2;
  int listIndent = 6;
  int listDepthIndent = 14;
  int tableTopGap = 2;
  int tableBottomGap = 8;
  int tablePadX = 2;
  int tableCellPadX = 10;
  int tableCellPadY = 5;
  int tableBorderWidth = 1;

  bool headingBold = true;
  bool codeMono = true;
  bool codeHighlight = true;
  bool linkUnderline = true;
};

bool isSpace(char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }

std::string trim(const std::string& text) {
  std::size_t a = 0;
  std::size_t b = text.size();
  while (a < b && isSpace(text[a])) ++a;
  while (b > a && isSpace(text[b - 1])) --b;
  return text.substr(a, b - a);
}

std::string ltrim(const std::string& text) {
  std::size_t a = 0;
  while (a < text.size() && isSpace(text[a])) ++a;
  return text.substr(a);
}

std::string normalizeNewlines(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\r') {
      if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
      out.push_back('\n');
    } else {
      out.push_back(text[i]);
    }
  }
  return out;
}

std::vector<std::string> splitLines(const std::string& text,
                                    std::vector<std::size_t>* starts = nullptr) {
  std::vector<std::string> lines;
  std::size_t from = 0;
  for (;;) {
    if (starts) starts->push_back(from);
    const std::size_t end = text.find('\n', from);
    lines.emplace_back(text, from, end - from);
    if (end == std::string::npos) break;
    from = end + 1;
  }
  return lines;
}

std::size_t utf8CharLen(unsigned char ch) {
  if (ch < 0x80) return 1;
  if ((ch & 0xE0) == 0xC0) return 2;
  if ((ch & 0xF0) == 0xE0) return 3;
  if ((ch & 0xF8) == 0xF0) return 4;
  return 1;
}

int utf8Decode(const std::string& text, std::size_t at, std::size_t* len) {
  if (at >= text.size()) {
    if (len != nullptr) *len = 0;
    return 0;
  }
  const unsigned char c0 = static_cast<unsigned char>(text[at]);
  std::size_t n = utf8CharLen(c0);
  if (at + n > text.size()) n = 1;
  if (len != nullptr) *len = n;
  if (n == 1) return c0;
  int cp = 0;
  if (n == 2) cp = ((c0 & 0x1F) << 6) | (static_cast<unsigned char>(text[at + 1]) & 0x3F);
  if (n == 3) {
    cp = ((c0 & 0x0F) << 12) |
         ((static_cast<unsigned char>(text[at + 1]) & 0x3F) << 6) |
         (static_cast<unsigned char>(text[at + 2]) & 0x3F);
  }
  if (n == 4) {
    cp = ((c0 & 0x07) << 18) |
         ((static_cast<unsigned char>(text[at + 1]) & 0x3F) << 12) |
         ((static_cast<unsigned char>(text[at + 2]) & 0x3F) << 6) |
         (static_cast<unsigned char>(text[at + 3]) & 0x3F);
  }
  return cp;
}

std::size_t utf8Prev(const std::string& text, std::size_t at) {
  if (at == 0) return 0;
  std::size_t pos = at - 1;
  while (pos > 0 && (static_cast<unsigned char>(text[pos]) & 0xC0) == 0x80) --pos;
  return pos;
}

bool isCjkCp(int cp) {
  return (cp >= 0x2E80 && cp <= 0x9FFF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0xFF00 && cp <= 0xFFEF);
}

bool isWordCp(int cp) {
  return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
         (cp >= 'a' && cp <= 'z') || cp == '_';
}

bool isDigitChar(char ch) { return ch >= '0' && ch <= '9'; }

std::size_t findFrom(const std::string& text, const std::string& sub,
                     std::size_t start) {
  if (start >= text.size()) return std::string::npos;
  return text.find(sub, start);
}

bool startsAt(const std::string& text, const std::string& sub,
              std::size_t at) {
  if (at > text.size() || at + sub.size() > text.size()) return false;
  return text.compare(at, sub.size(), sub) == 0;
}

bool isEscapable(char ch) {
  return (ch >= '!' && ch <= '/') || (ch >= ':' && ch <= '@') ||
         (ch >= '[' && ch <= '`') || (ch >= '{' && ch <= '~');
}

// CommonMark 的数字字符引用和常见命名实体。未识别的实体按原文保留。
std::string decodeEntity(const std::string& name) {
  static const std::map<std::string, std::string> named = {
      {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"},
      {"nbsp", "\xC2\xA0"}, {"copy", "©"}, {"reg", "®"}, {"trade", "™"},
      {"ndash", "–"}, {"mdash", "—"}, {"hellip", "…"}, {"middot", "·"}};
  if (name.size() < 2 || name[0] != '#') {
    const auto found = named.find(name);
    return found == named.end() ? std::string() : found->second;
  }
  const bool hex = name[1] == 'x' || name[1] == 'X';
  const std::size_t start = hex ? 2 : 1;
  if (name.size() <= start || name.size() > 8) return {};
  unsigned cp = 0;
  for (std::size_t k = start; k < name.size(); ++k) {
    const char c = name[k];
    cp *= hex ? 16 : 10;
    if (isDigitChar(c)) cp += c - '0';
    else if (hex && c >= 'A' && c <= 'F') cp += c - 'A' + 10;
    else if (hex && c >= 'a' && c <= 'f') cp += c - 'a' + 10;
    else return {};
  }
  if (!cp || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) return "\xEF\xBF\xBD";
  if (cp < 0x80) return std::string(1, static_cast<char>(cp));
  const int n = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
  std::string result(n, '\0');
  for (int j = n - 1; j > 0; --j) {
    result[j] = static_cast<char>(0x80 | (cp & 63));
    cp >>= 6;
  }
  result[0] = static_cast<char>((n == 2 ? 0xC0 : n == 3 ? 0xE0 : 0xF0) | cp);
  return result;
}

constexpr unsigned char kSpanStrong = 1;
constexpr unsigned char kSpanEmphasis = 2;
constexpr unsigned char kSpanStrike = 4;
constexpr unsigned char kSpanInlineCode = 8;
constexpr unsigned char kSpanLink = 16;
constexpr unsigned char kSpanImage = 32;

struct Span {
  std::size_t start = 0;
  std::size_t end = 0;
  Color color = kBody;
  bool bold = false;
  bool mono = false;
  std::string url;  // 非空表示可点击链接
  bool italic = false;
  std::string family;
  Color background = kNoColor;
  Color borderColor = kNoColor;
  int borderWidth = 0;
  int borderRadius = 0;
  unsigned char kind = 0;
  IconPtr image;
  int imageWidth = 0;  // 单独成段时按栏宽缩放，行内图片按字号占位。
  int imageHeight = 0;
  int imageMarginY = 0;
  Color imageTint = kNoColor;
};

struct StyledText {
  std::string text;
  std::vector<Span> spans;
};

// 文档不能直接访问网络或文件。应用可按名称提供已解码的图片，其余仍从 assets 查找。
struct InlineContext {
  std::map<std::string, std::string> references;
  std::map<std::string, IconPtr> images;
  // 行内解析结果只随文本、基础样式和图片映射变化；重排宽度时复用，
  // 避免长对话中每条折叠记录都重新做 Markdown 扫描。
  std::unordered_map<std::string, StyledText> parseCache;
  Value imageSources = Value::dict({}, {});

  void resolveImage(const std::string& name, Span& span) {
    const Value source = dictGetOr(imageSources, Value(name), Value());
    if (source.isNone()) {
      span.image = asset(name);
      return;
    }
    if (!source.isDict()) {
      span.image = unwrapIcon(source);
      return;
    }
    span.image = unwrapIcon(dictGetOr(source, Value("image"), Value()));
    if (!span.image) return;
    auto dimension = [&](const char* key) {
      const Value value = dictGetOr(source, Value(key), Value());
      return value.isNumber() ? static_cast<int>(std::clamp(value.toInt(), 0LL, 8192LL)) : 0;
    };
    span.imageWidth = dimension("width");
    span.imageHeight = dimension("height");
    span.imageMarginY = dimension("margin_y");
    span.borderRadius = dimension("border_radius");
    const Value tint = dictGetOr(source, Value("tint"), Value());
    if (tint.type() == Value::Type::kString) span.imageTint = colorFromValue(tint);
    const Value border = dictGetOr(source, Value("border_color"), Value());
    if (border.type() == Value::Type::kString) span.borderColor = colorFromValue(border);
  }

  IconPtr asset(std::string name) {
    if (startsAt(name, "./", 0)) name.erase(0, 2);
    if (startsAt(name, "assets/", 0)) name.erase(0, 7);
    if (name.empty() || name.find(':') != std::string::npos) return {};
    auto found = images.find(name);
    if (found != images.end()) return found->second;
    std::string error;
    IconPtr icon = Icon::fromResource(name, &error);
    images.emplace(name, icon);
    return icon;
  }
};

// 引用标签不区分英文大小写，连续空白折叠为一个空格。
std::string referenceKey(const std::string& label) {
  std::string key;
  bool space = false;
  for (char ch : label) {
    if (isSpace(ch)) {
      space = !key.empty();
      continue;
    }
    if (space) key.push_back(' ');
    space = false;
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 'a' - 'A');
    key.push_back(ch);
  }
  return key;
}

// 链接的可选标题不属于地址。尖括号包裹的地址允许空格。
bool parseDestination(const std::string& input, std::string* url) {
  const std::string value = trim(input);
  if (value.empty()) return false;
  const bool angled = value.front() == '<';
  std::size_t end = angled ? value.find('>') : value.find_first_of(" \t");
  if (end == std::string::npos) {
    if (angled) return false;
    end = value.size();
  }
  if (end <= (angled ? 1u : 0u)) return false;
  const std::string title = trim(value.substr(end + (angled ? 1 : 0)));
  if (!title.empty()) {
    const char q = title.front();
    if (title.size() < 2 || (q != '"' && q != '\'' && q != '(') ||
        title.back() != (q == '(' ? ')' : q)) return false;
  }
  *url = angled ? value.substr(1, end - 1) : value.substr(0, end);
  return true;
}

std::size_t closingDelimiter(const std::string& text, std::size_t open,
                             char left, char right) {
  int depth = 1;
  for (std::size_t j = open + 1; j < text.size(); ++j) {
    if (text[j] == '\\') {
      ++j;
    } else if (text[j] == left) {
      ++depth;
    } else if (text[j] == right && --depth == 0) {
      return j;
    }
  }
  return std::string::npos;
}

// 链接和图片共用目标解析，支持直接地址、完整引用、折叠引用及快捷引用。
bool linkTarget(const std::string& text, std::size_t open,
                const InlineContext& context, std::string* label,
                std::string* url, std::size_t* next) {
  const std::size_t close = closingDelimiter(text, open, '[', ']');
  if (close == std::string::npos) return false;
  *label = text.substr(open + 1, close - open - 1);
  *next = close + 1;
  if (*next < text.size() && text[*next] == '(') {
    const std::size_t end = closingDelimiter(text, *next, '(', ')');
    if (end == std::string::npos ||
        !parseDestination(text.substr(*next + 1, end - *next - 1), url)) {
      return false;
    }
    *next = end + 1;
    return true;
  }
  if (context.references.empty()) return false;
  std::string id = *label;
  if (*next < text.size() && text[*next] == '[') {
    const std::size_t end = text.find(']', *next + 1);
    if (end == std::string::npos) return false;
    if (end > *next + 1) id = text.substr(*next + 1, end - *next - 1);
    *next = end + 1;
  }
  const auto found = context.references.find(referenceKey(id));
  if (found == context.references.end()) return false;
  *url = found->second;
  return true;
}

// 行内解析器：按字节累积样式，最后压成连续 span。
struct InlineBuilder {
  explicit InlineBuilder(InlineContext& ctx) : context(ctx) {}
  InlineContext& context;
  std::map<std::size_t, std::string> images;
  std::string text;
  std::vector<Color> colors;
  std::vector<unsigned char> flags;  // bit0 bold, bit1 mono, bit2 italic
  std::vector<unsigned char> kinds;
  std::vector<int> linkIds;          // 0 = 无链接，否则 urls 下标 + 1
  std::vector<std::string> urls;

  int addUrl(const std::string& url) {
    if (url.empty()) return 0;
    urls.push_back(url);
    return static_cast<int>(urls.size());
  }

  void pushBytes(const std::string& part, Color color, bool bold, bool mono,
                 int linkId = 0, unsigned char kind = 0,
                 bool italic = false) {
    const unsigned char f = static_cast<unsigned char>(
        (bold ? 1 : 0) | (mono ? 2 : 0) | (italic ? 4 : 0));
    for (std::size_t i = 0; i < part.size(); ++i) {
      text.push_back(part[i]);
      colors.push_back(color);
      flags.push_back(f);
      kinds.push_back(kind);
      linkIds.push_back(linkId);
    }
  }

  StyledText finish() {
    StyledText out;
    out.text = text;
    std::size_t i = 0;
    while (i < text.size()) {
      const std::size_t start = i;
      const Color color = colors[i];
      const unsigned char f = flags[i];
      const int linkId = linkIds[i];
      const unsigned char kind = kinds[i];
      ++i;
      while (i < text.size() && colors[i] == color && flags[i] == f &&
             linkIds[i] == linkId && kinds[i] == kind &&
             (images.empty() || images.find(i) == images.end())) {
        ++i;
      }
      Span span;
      span.start = start;
      span.end = i;
      span.color = color;
      span.bold = (f & 1) != 0;
      span.mono = (f & 2) != 0;
      span.italic = (f & 4) != 0;
      span.kind = kind;
      const auto image = images.find(start);
      if (image != images.end()) context.resolveImage(image->second, span);
      if (linkId > 0 && linkId <= static_cast<int>(urls.size())) {
        span.url = urls[static_cast<std::size_t>(linkId - 1)];
      }
      out.spans.push_back(span);
    }
    return out;
  }
};

void parseInlineInto(const std::string& text, Color baseColor, bool baseBold,
                     const MarkdownStyle& style, int linkId,
                     unsigned char kind, InlineBuilder& out);

void pushEscapedRange(const std::string& text, std::size_t start,
                      std::size_t end, Color color, bool bold,
                      InlineBuilder& out) {
  if (start >= end) return;
  out.pushBytes(text.substr(start, end - start), color, bold, false);
}

void parseInlineInto(const std::string& text, Color baseColor, bool baseBold,
                     const MarkdownStyle& style, int linkId,
                     unsigned char kind, InlineBuilder& out) {
  const std::size_t n = text.size();
  std::size_t i = 0;
  while (i < n) {
    const char ch = text[i];
    if (ch == '\\' && i + 1 < n && isEscapable(text[i + 1])) {
      out.pushBytes(text.substr(i + 1, 1), baseColor, baseBold, false, linkId,
                    kind);
      i += 2;
      continue;
    }
    if (ch == '&') {
      const std::size_t end = text.find(';', i + 1);
      if (end != std::string::npos && end - i <= 32) {
        const std::string decoded = decodeEntity(text.substr(i + 1, end - i - 1));
        if (!decoded.empty()) {
          out.pushBytes(decoded, baseColor, baseBold, false, linkId, kind);
          i = end + 1;
          continue;
        }
      }
    }
    if (ch == '`') {
      std::size_t tick = 1;
      while (i + tick < n && text[i + tick] == '`') ++tick;
      const std::string fence(tick, '`');
      const std::size_t end = findFrom(text, fence, i + tick);
      if (end != std::string::npos) {
        std::string inner = text.substr(i + tick, end - (i + tick));
        if (inner.size() >= 2 && inner.front() == ' ' &&
            inner.back() == ' ' && trim(inner) != "") {
          inner = inner.substr(1, inner.size() - 2);
        }
        out.pushBytes(inner, style.inlineCode, baseBold, false, linkId,
                      static_cast<unsigned char>(kind | kSpanInlineCode));
        i = end + tick;
        continue;
      }
      out.pushBytes(fence, baseColor, baseBold, false, linkId, kind);
      i += tick;
      continue;
    }
    if (ch == '[' || (ch == '!' && i + 1 < n && text[i + 1] == '[')) {
      const bool image = ch == '!';
      std::string label;
      std::string url;
      std::size_t next = 0;
      if (linkTarget(text, i + (image ? 1 : 0), out.context, &label, &url, &next)) {
        if (image) {
          // 保留替代文字用于复制和加载失败时的回退。图片本身不是超链接。
          out.images.emplace(out.text.size(), url);
          out.pushBytes(label.empty() ? "图片" : label, baseColor, baseBold,
                        false, linkId, static_cast<unsigned char>(kind | kSpanImage));
        } else {
          parseInlineInto(label, style.link, baseBold, style, out.addUrl(url),
                          static_cast<unsigned char>(kind | kSpanLink), out);
        }
        i = next;
        continue;
      }
    }
    if (ch == '<') {
      const std::size_t end = findFrom(text, ">", i + 1);
      if (end != std::string::npos && end > i + 1) {
        const std::string inner = text.substr(i + 1, end - i - 1);
        if (startsAt(inner, "http://", 0) ||
            startsAt(inner, "https://", 0) ||
            startsAt(inner, "mailto:", 0) ||
            (inner.find('@') != std::string::npos &&
             inner.find(' ') == std::string::npos)) {
          const bool email = inner.find('@') != std::string::npos &&
                             inner.find(':') == std::string::npos;
          const int urlId = out.addUrl(email ? "mailto:" + inner : inner);
          out.pushBytes(inner, style.link, baseBold, false, urlId,
                        static_cast<unsigned char>(kind | kSpanLink));
          i = end + 1;
          continue;
        }
      }
    }
    const bool urlStart =
        (startsAt(text, "http://", i) || startsAt(text, "https://", i)) &&
        (i == 0 || text[i - 1] == ' ' || text[i - 1] == '\t' ||
         text[i - 1] == '\n' || text[i - 1] == '(' || text[i - 1] == '[' ||
         text[i - 1] == '<' || text[i - 1] == '"' || text[i - 1] == '\'');
    if (urlStart) {
      std::size_t j = i;
      while (j < n && text[j] != ' ' && text[j] != '\t' && text[j] != '\n' &&
             text[j] != '<' && text[j] != '>' && text[j] != '"' &&
             text[j] != '\'') {
        ++j;
      }
      std::string url = text.substr(i, j - i);
      while (!url.empty() &&
             (url.back() == '.' || url.back() == ',' || url.back() == ';' ||
              url.back() == ':' || url.back() == '!' || url.back() == '?')) {
        url.pop_back();
        --j;
      }
      while (!url.empty() && url.back() == ')' &&
             url.find('(') == std::string::npos) {
        url.pop_back();
        --j;
      }
      const int urlId = out.addUrl(url);
      out.pushBytes(url, style.link, baseBold, false, urlId,
                    static_cast<unsigned char>(kind | kSpanLink));
      i = j;
      continue;
    }
    if (startsAt(text, "***", i) || startsAt(text, "___", i)) {
      const std::string delim = text.substr(i, 3);
      const std::size_t end = findFrom(text, delim, i + 3);
      if (end != std::string::npos && end > i + 3) {
        parseInlineInto(text.substr(i + 3, end - (i + 3)), baseColor, true,
                        style, linkId,
                        static_cast<unsigned char>(kind | kSpanStrong |
                                                   kSpanEmphasis),
                        out);
        i = end + 3;
        continue;
      }
    }
    if (startsAt(text, "**", i) || startsAt(text, "__", i)) {
      const std::string delim = text.substr(i, 2);
      bool wordBlock = false;
      if (delim == "__" && i > 0) {
        std::size_t prevLen = 0;
        const int prevCp = utf8Decode(text, utf8Prev(text, i), &prevLen);
        wordBlock = isWordCp(prevCp);
      }
      if (!wordBlock) {
        const std::size_t end = findFrom(text, delim, i + 2);
        if (end != std::string::npos && end > i + 2) {
          parseInlineInto(text.substr(i + 2, end - (i + 2)), baseColor, true,
                          style, linkId,
                          static_cast<unsigned char>(kind | kSpanStrong),
                          out);
          i = end + 2;
          continue;
        }
      }
    }
    if (startsAt(text, "~~", i)) {
      const std::size_t end = findFrom(text, "~~", i + 2);
      if (end != std::string::npos && end > i + 2) {
        parseInlineInto(text.substr(i + 2, end - (i + 2)), style.muted,
                        baseBold, style, linkId,
                        static_cast<unsigned char>(kind | kSpanStrike), out);
        i = end + 2;
        continue;
      }
    }
    if (ch == '*' || ch == '_') {
      bool canOpen = i + 1 < n && text[i + 1] != ' ' && text[i + 1] != '\t';
      if (ch == '_' && i > 0) {
        std::size_t prevLen = 0;
        const int prevCp = utf8Decode(text, utf8Prev(text, i), &prevLen);
        if (isWordCp(prevCp)) canOpen = false;
      }
      if (canOpen) {
        const std::size_t end = findFrom(text, std::string(1, ch), i + 1);
        bool canClose = end != std::string::npos && end > i + 1 &&
                        text[end - 1] != ' ' && text[end - 1] != '\t';
        if (canClose && ch == '_' && end + 1 < n) {
          std::size_t nextLen = 0;
          const int nextCp = utf8Decode(text, end + 1, &nextLen);
          if (isWordCp(nextCp)) canClose = false;
        }
        if (canClose) {
          parseInlineInto(text.substr(i + 1, end - (i + 1)), baseColor,
                          baseBold, style, linkId,
                          static_cast<unsigned char>(kind | kSpanEmphasis),
                          out);
          i = end + 1;
          continue;
        }
      }
    }
    std::size_t len = 0;
    utf8Decode(text, i, &len);
    if (len == 0) len = 1;
    out.pushBytes(text.substr(i, len), baseColor, baseBold, false, linkId,
                  kind);
    i += len;
  }
}

void applyInlineStyles(StyledText& styled, const MarkdownStyle& style) {
  for (Span& span : styled.spans) {
    const unsigned char kind = span.kind;
    if ((kind & kSpanStrike) != 0) {
      if (style.strikeColor != kNoColor) span.color = style.strikeColor;
      if (style.strikeBold) span.bold = true;
      if (style.strikeItalic) span.italic = true;
      if (!style.strikeFamily.empty()) span.family = style.strikeFamily;
      if (style.strikeBg != kNoColor) span.background = style.strikeBg;
      if (style.strikeBorder != kNoColor) span.borderColor = style.strikeBorder;
      if (style.strikeBorderWidth > 0) span.borderWidth = style.strikeBorderWidth;
      if (style.strikeRadius > 0) span.borderRadius = style.strikeRadius;
    }
    if ((kind & kSpanStrong) != 0) {
      span.color = style.strong;
      span.bold = style.strongBold;
      if (style.strongItalic) span.italic = true;
      if (!style.strongFamily.empty()) span.family = style.strongFamily;
      if (style.strongBg != kNoColor) span.background = style.strongBg;
      if (style.strongBorder != kNoColor) span.borderColor = style.strongBorder;
      if (style.strongBorderWidth > 0) span.borderWidth = style.strongBorderWidth;
      if (style.strongRadius > 0) span.borderRadius = style.strongRadius;
    }
    if ((kind & kSpanEmphasis) != 0) {
      if (style.emphasisColor != kNoColor) span.color = style.emphasisColor;
      if (style.emphasisBold) span.bold = true;
      span.italic = style.emphasisItalic;
      if (!style.emphasisFamily.empty()) span.family = style.emphasisFamily;
      if (style.emphasisBg != kNoColor) span.background = style.emphasisBg;
      if (style.emphasisBorder != kNoColor) {
        span.borderColor = style.emphasisBorder;
      }
      if (style.emphasisBorderWidth > 0) {
        span.borderWidth = style.emphasisBorderWidth;
      }
      if (style.emphasisRadius > 0) span.borderRadius = style.emphasisRadius;
    }
    if ((kind & kSpanInlineCode) != 0) {
      span.color = style.inlineCode;
      if (style.inlineCodeBold) span.bold = true;
      if (style.inlineCodeItalic) span.italic = true;
      if (!style.inlineCodeFamily.empty()) span.family = style.inlineCodeFamily;
      span.background = style.inlineCodeBg;
      span.borderColor = style.inlineCodeBorder;
      span.borderWidth = style.inlineCodeBorderWidth;
      span.borderRadius = style.inlineCodeRadius;
    }
    if ((kind & kSpanLink) != 0) {
      span.color = style.link;
      if (style.linkBold) span.bold = true;
      if (style.linkItalic) span.italic = true;
      if (!style.linkFamily.empty()) span.family = style.linkFamily;
      if (style.linkBg != kNoColor) span.background = style.linkBg;
      if (style.linkBorder != kNoColor) span.borderColor = style.linkBorder;
      if (style.linkBorderWidth > 0) span.borderWidth = style.linkBorderWidth;
      if (style.linkRadius > 0) span.borderRadius = style.linkRadius;
    }
  }
}

void applyRuleToSpan(Span& span, const CustomFormat& rule) {
  if (rule.hasColor) span.color = rule.color;
  if (rule.hasBold) span.bold = rule.bold;
  if (rule.hasItalic) span.italic = rule.italic;
  if (rule.hasFamily) span.family = rule.family;
  if (rule.hasBg) span.background = rule.bg;
  if (rule.hasBorderColor) span.borderColor = rule.borderColor;
  if (rule.hasBorderWidth) span.borderWidth = rule.borderWidth;
  if (rule.hasBorderRadius) span.borderRadius = rule.borderRadius;
}

bool sameSpanStyle(const Span& a, const Span& b) {
  return !a.image && !b.image && a.color == b.color &&
         a.bold == b.bold && a.mono == b.mono &&
         a.italic == b.italic && a.family == b.family &&
         a.background == b.background && a.borderColor == b.borderColor &&
         a.borderWidth == b.borderWidth && a.borderRadius == b.borderRadius &&
         a.url == b.url && a.kind == b.kind;
}

void appendMergedSpan(StyledText& out, const Span& span) {
  if (span.end <= span.start) return;
  if (!out.spans.empty() && out.spans.back().end == span.start &&
      sameSpanStyle(out.spans.back(), span)) {
    out.spans.back().end = span.end;
    return;
  }
  out.spans.push_back(span);
}

// 把源文本的 [a,b) 复制到输出；rule 非空时叠加规则样式。
void appendMappedSlice(StyledText& out, const StyledText& src, std::size_t a,
                       std::size_t b, const CustomFormat* rule) {
  if (b <= a) return;
  const std::size_t base = out.text.size();
  out.text.append(src.text, a, b - a);
  for (const Span& span : src.spans) {
    const std::size_t sa = std::max(span.start, a);
    const std::size_t sb = std::min(span.end, b);
    if (sb <= sa) continue;
    Span copy = span;
    copy.start = base + (sa - a);
    copy.end = base + (sb - a);
    if (rule != nullptr) applyRuleToSpan(copy, *rule);
    appendMergedSpan(out, copy);
  }
}

// 自定义行内语法按声明顺序应用，每次只保留指定的内容并叠加样式。
void applyInlineFormats(StyledText& styled, const MarkdownStyle& style) {
  if (style.customFormats.empty() || styled.text.empty()) return;
  if (styled.spans.empty()) {
    Span span;
    span.start = 0;
    span.end = styled.text.size();
    span.color = style.body;
    styled.spans.push_back(span);
  }
  auto isBoundary = [](const std::string& text, std::size_t pos) {
    return pos == 0 || pos >= text.size() ||
           (static_cast<unsigned char>(text[pos]) & 0xC0) != 0x80;
  };
  for (const CustomFormat& rule : style.customFormats) {
    if (rule.isBlock) continue;
    StyledText out;
    std::size_t cursor = 0;
    std::size_t pos = 0;
    bool changed = false;
    auto code = styled.spans.cbegin();
    std::vector<std::pair<int, int>> groups;
    while (pos <= styled.text.size()) {
      std::size_t s = 0;
      std::size_t e = 0;
      const bool matched = rule.group > 0
          ? rule.regex.findGroups(styled.text, pos, &s, &e, &groups)
          : rule.regex.find(styled.text, pos, &s, &e);
      if (!matched) break;
      if (!isBoundary(styled.text, s)) {
        pos = s + 1;
        continue;
      }
      while (e < styled.text.size() && !isBoundary(styled.text, e)) ++e;
      if (e <= s) {
        pos = s + 1;
        continue;
      }
      // 反引号内是原样展示的代码，自定义标记也不能跨过代码区间配对。
      while (code != styled.spans.cend() &&
             (code->end <= s || (!code->image && !(code->kind & kSpanInlineCode)))) {
        ++code;
      }
      if (code != styled.spans.cend() && code->start < e) {
        pos = code->end;
        continue;
      }
      std::size_t cs = s;
      std::size_t ce = e;
      if (rule.group > 0 && rule.group < static_cast<int>(groups.size())) {
        const int ga = groups[static_cast<std::size_t>(rule.group)].first;
        const int gb = groups[static_cast<std::size_t>(rule.group)].second;
        if (ga >= 0 && gb >= ga &&
            static_cast<std::size_t>(ga) >= s &&
            static_cast<std::size_t>(gb) <= e &&
            isBoundary(styled.text, static_cast<std::size_t>(ga))) {
          cs = static_cast<std::size_t>(ga);
          ce = static_cast<std::size_t>(gb);
          while (ce < e && !isBoundary(styled.text, ce)) ++ce;
        }
      }
      if (s > cursor) {
        appendMappedSlice(out, styled, cursor, s, nullptr);
      }
      if (ce > cs) {
        appendMappedSlice(out, styled, cs, ce, &rule);
      }
      changed = true;
      cursor = e;
      pos = e;
    }
    if (!changed) continue;
    if (cursor < styled.text.size()) {
      appendMappedSlice(out, styled, cursor, styled.text.size(), nullptr);
    }
    styled = std::move(out);
  }
}

StyledText parseInline(InlineContext& context, const std::string& text,
                       Color baseColor, bool baseBold, const MarkdownStyle& style,
                       bool baseItalic = false,
                       const std::string& baseFamily = std::string()) {
  // 引用定义随所在文档变化，存在引用时不做缓存，避免命中别的文档定义。
  std::string key;
  const bool cacheable = context.references.empty();
  if (cacheable) {
    key.reserve(text.size() + baseFamily.size() + 24);
    key.append(reinterpret_cast<const char*>(&baseColor), sizeof(baseColor));
    key.push_back(baseBold ? 'b' : '-');
    key.push_back(baseItalic ? 'i' : '-');
    key.append(baseFamily);
    key.push_back('\0');
    key.append(text);
    const auto found = context.parseCache.find(key);
    if (found != context.parseCache.end()) return found->second;
  }
  InlineBuilder builder(context);
  parseInlineInto(text, baseColor, baseBold, style, 0, 0, builder);
  StyledText out = builder.finish();
  applyInlineStyles(out, style);
  applyInlineFormats(out, style);
  if ((baseItalic || !baseFamily.empty()) && !out.text.empty()) {
    if (out.spans.empty()) {
      Span span;
      span.start = 0;
      span.end = out.text.size();
      span.color = baseColor;
      span.bold = baseBold;
      out.spans.push_back(span);
    }
    for (Span& span : out.spans) {
      if (baseItalic) span.italic = true;
      if (span.family.empty()) span.family = baseFamily;
    }
  }
  if (cacheable) {
    if (context.parseCache.size() >= 4096) context.parseCache.clear();
    context.parseCache.emplace(std::move(key), out);
  }
  return out;
}

bool parseFence(const std::string& raw, char* outCh, int* outCount,
                std::string* outInfo) {
  const std::string s = ltrim(raw);
  if (s.size() < 3 || (s[0] != '`' && s[0] != '~')) return false;
  const char ch = s[0];
  int count = 0;
  while (count < static_cast<int>(s.size()) && s[count] == ch) ++count;
  if (count < 3) return false;
  if (outCh != nullptr) *outCh = ch;
  if (outCount != nullptr) *outCount = count;
  if (outInfo != nullptr) *outInfo = trim(s.substr(count));
  return true;
}

bool isFenceClose(const std::string& raw, char ch, int count) {
  const std::string s = trim(raw);
  if (static_cast<int>(s.size()) < count) return false;
  for (char c : s) {
    if (c != ch) return false;
  }
  return true;
}

// 缩进式代码只移除第一层四列缩进，其余空白交给代码行布局保留。
std::size_t codeIndent(const std::string& raw) {
  for (std::size_t i = 0; i < raw.size() && i < 4; ++i) {
    if (raw[i] == '\t') return i + 1;
    if (raw[i] != ' ') return 0;
  }
  return raw.size() >= 4 ? 4 : 0;
}

// 先收集引用定义，让前文也能使用文末的地址。代码中的方括号按原文显示。
std::vector<bool> collectReferences(const std::vector<std::string>& lines,
                                    InlineContext& context) {
  context.references.clear();
  std::vector<bool> definitions(lines.size(), false);
  char fence = 0;
  int count = 0;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string& raw = lines[i];
    if (count) {
      if (isFenceClose(raw, fence, count)) count = 0;
      continue;
    }
    if (codeIndent(raw)) continue;
    const std::string s = ltrim(raw);
    if (s.empty()) continue;
    if (s[0] == '~' || s[0] == '`') {
      parseFence(raw, &fence, &count, nullptr);
      continue;
    }
    if (s[0] != '[') continue;
    const std::size_t end = s.find("]:");
    if (end == std::string::npos || end < 2) continue;
    const std::string label = referenceKey(s.substr(1, end - 1));
    std::string url;
    if (label.empty() || label.find_first_of("[]") != std::string::npos ||
        !parseDestination(s.substr(end + 2), &url)) continue;
    context.references.emplace(label, url);
    definitions[i] = true;
  }
  return definitions;
}

bool parseHeading(const std::string& raw, int* outLevel,
                  std::string* outText) {
  const std::string s = ltrim(raw);
  int count = 0;
  while (count < static_cast<int>(s.size()) && count < 6 && s[count] == '#') {
    ++count;
  }
  if (count == 0) return false;
  if (count < static_cast<int>(s.size()) && s[count] != ' ' &&
      s[count] != '\t') {
    return false;
  }
  std::string text = trim(s.substr(count));
  std::size_t end = text.size();
  while (end > 0 && text[end - 1] == '#') --end;
  if (end < text.size() &&
      (end == 0 || text[end - 1] == ' ' || text[end - 1] == '\t')) {
    text = trim(text.substr(0, end));
  }
  if (outLevel != nullptr) *outLevel = count;
  if (outText != nullptr) *outText = text;
  return true;
}

bool isRule(const std::string& raw) {
  const std::string s = trim(raw);
  if (s.size() < 3) return false;
  const char ch = s[0];
  if (ch != '-' && ch != '*' && ch != '_') return false;
  int count = 0;
  for (char c : s) {
    if (c == ' ' || c == '\t') continue;
    if (c != ch) return false;
    ++count;
  }
  return count >= 3;
}

bool isQuote(const std::string& raw) {
  const std::string s = ltrim(raw);
  return !s.empty() && s[0] == '>';
}

std::string stripQuote(const std::string& raw, int* depth) {
  std::string s = ltrim(raw);
  *depth = 0;
  while (!s.empty() && s[0] == '>') {
    ++*depth;
    s.erase(0, 1);
    if (!s.empty() && s[0] == ' ') s.erase(0, 1);
    s = ltrim(s);
  }
  return s;
}

bool parseListItem(const std::string& raw, int* outDepth,
                   std::string* outMarker, std::string* outBody) {
  const std::string s = ltrim(raw);
  const int indent = static_cast<int>(raw.size() - s.size());
  if (s.size() < 2) return false;
  std::string marker;
  std::string rest;
  if (s[0] == '-' || s[0] == '*' || s[0] == '+') {
    if (s[1] != ' ' && s[1] != '\t') return false;
    marker = "•";
    rest = ltrim(s.substr(1));
    if (startsAt(rest, "[ ]", 0)) {
      marker = "[ ]";
      rest = ltrim(rest.substr(3));
    } else if (startsAt(rest, "[x]", 0) || startsAt(rest, "[X]", 0)) {
      marker = "[x]";
      rest = ltrim(rest.substr(3));
    }
  } else {
    std::size_t digitsEnd = 0;
    while (digitsEnd < s.size() && isDigitChar(s[digitsEnd])) ++digitsEnd;
    if (digitsEnd == 0 || digitsEnd >= s.size()) return false;
    const char ch = s[digitsEnd];
    if (ch != '.' && ch != ')') return false;
    if (digitsEnd + 1 >= s.size() ||
        (s[digitsEnd + 1] != ' ' && s[digitsEnd + 1] != '\t')) {
      return false;
    }
    marker = s.substr(0, digitsEnd + 1);
    rest = ltrim(s.substr(digitsEnd + 1));
  }
  int depth = indent / 2;
  if (depth > 4) depth = 4;
  if (outDepth != nullptr) *outDepth = depth;
  if (outMarker != nullptr) *outMarker = marker;
  if (outBody != nullptr) *outBody = rest;
  return true;
}

bool isTableSep(const std::string& raw) {
  const std::string s = trim(raw);
  if (s.empty() || s.find('|') == std::string::npos ||
      s.find('-') == std::string::npos) {
    return false;
  }
  for (char c : s) {
    if (c != '|' && c != '-' && c != ':' && c != ' ' && c != '\t') {
      return false;
    }
  }
  return true;
}

std::vector<std::string> tableCells(const std::string& raw) {
  std::string s = trim(raw);
  if (!s.empty() && s.front() == '|') s.erase(0, 1);
  if (!s.empty() && s.back() == '|') s.pop_back();
  std::vector<std::string> cells;
  std::size_t start = 0;
  while (start <= s.size()) {
    std::size_t pos = start;
    while (pos < s.size() && s[pos] != '|') {
      if (s[pos] == '\\' && pos + 1 < s.size()) ++pos;
      ++pos;
    }
    if (pos == s.size()) {
      cells.push_back(trim(s.substr(start)));
      break;
    }
    cells.push_back(trim(s.substr(start, pos - start)));
    start = pos + 1;
  }
  return cells;
}

bool assignStyleColor(const Value& value, Color* out) {
  if (out == nullptr || value.type() != Value::Type::kString) return false;
  const Color color = colorFromValue(value);
  if (color == kNoColor) return false;
  *out = color;
  return true;
}

bool assignStyleString(const Value& value, std::string* out) {
  if (out == nullptr || value.type() != Value::Type::kString) return false;
  *out = value.toString();
  return true;
}

// 可选颜色：空串表示清除（回到无背景/无边框）。
bool assignOptionalColor(const Value& value, Color* out) {
  if (out == nullptr || value.type() != Value::Type::kString) return false;
  if (value.toString().empty()) {
    *out = kNoColor;
    return true;
  }
  const Color color = colorFromValue(value);
  if (color == kNoColor) return false;
  *out = color;
  return true;
}

bool parseCustomFormat(const Value& item, CustomFormat* out, bool matchText = true) {
  if (out == nullptr || !item.isDict()) return false;
  CustomFormat rule;
  const Value::List& keys = item.dictKeys();
  const Value::List& values = item.dictValues();
  for (std::size_t i = 0; i < keys.size() && i < values.size(); ++i) {
    const std::string key = keys[i].toString();
    const Value& v = values[i];
    if (key == "regex" || key == "pattern") {
      assignStyleString(v, &rule.pattern);
    } else if (key == "name" || key == "id") {
      assignStyleString(v, &rule.name);
    } else if (key == "ignore_case") {
      rule.ignoreCase = v.toBool();
    } else if (key == "scope" || key == "type") {
      if (v.type() == Value::Type::kString) {
        const std::string scope = v.toString();
        rule.lineOnly = scope == "line";
        rule.isBlock = scope == "block" || scope == "line" ||
                       scope == "custom";
      }
    } else if (key == "group") {
      if (v.isNumber()) {
        rule.group = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "markdown") {
      // True 保留逐行解析行内标记的语义，"block" 允许完整的 Markdown 结构。
      rule.blockMarkdown = v.type() == Value::Type::kString && v.toString() == "block";
      rule.markdown = rule.blockMarkdown || v.toBool();
    } else if (key == "width") {
      rule.fitWidth = v.toString() == "fit";
    } else if (key == "trailing_link") {
      rule.trailingLink = v.toBool();
    } else if (key == "single_line") {
      rule.singleLine = v.toBool();
    } else if (key == "align") {
      rule.alignRight = v.toString() == "right";
    } else if (key == "max_width_percent" && v.isNumber()) {
      rule.maxWidthPercent = static_cast<int>(std::clamp(v.toInt(), 1LL, 100LL));
    } else if (key == "end_regex" || key == "end_pattern") {
      if (assignStyleString(v, &rule.endPattern)) {
        rule.hasEndRegex = !rule.endPattern.empty();
      }
    } else if (key == "font_size") {
      if (v.isNumber()) {
        rule.fontSize = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "pad_x") {
      if (v.isNumber()) {
        rule.padX = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "pad_y") {
      if (v.isNumber()) {
        rule.padY = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "margin_top") {
      if (v.isNumber()) {
        rule.marginTop = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "margin_bottom") {
      if (v.isNumber()) {
        rule.marginBottom = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "color") {
      if (assignStyleColor(v, &rule.color)) rule.hasColor = true;
    } else if (key == "bold") {
      rule.hasBold = true;
      rule.bold = v.toBool();
    } else if (key == "italic") {
      rule.hasItalic = true;
      rule.italic = v.toBool();
    } else if (key == "font" || key == "font_family") {
      if (assignStyleString(v, &rule.family)) rule.hasFamily = true;
    } else if (key == "bg" || key == "background") {
      if (assignOptionalColor(v, &rule.bg)) rule.hasBg = true;
    } else if (key == "border_color") {
      if (assignOptionalColor(v, &rule.borderColor)) {
        rule.hasBorderColor = true;
      }
    } else if (key == "border_width") {
      if (v.isNumber()) {
        rule.hasBorderWidth = true;
        rule.borderWidth = std::max(0, static_cast<int>(v.toInt()));
      }
    } else if (key == "border_radius") {
      if (v.isNumber()) {
        rule.hasBorderRadius = true;
        rule.borderRadius = std::max(0, static_cast<int>(v.toInt()));
      }
    }
  }
  if (matchText && (rule.pattern.empty() ||
                    !rule.regex.compile(rule.pattern, rule.ignoreCase))) return false;
  if (rule.hasEndRegex &&
      !rule.endRegex.compile(rule.endPattern, rule.ignoreCase)) {
    return false;
  }
  *out = std::move(rule);
  return true;
}

// 把脚本字典 / JSON 对象写到样式上；未知键忽略，类型不符的键也忽略。
bool applyStyleDict(const Value& rules, MarkdownStyle* style) {
  if (style == nullptr || !rules.isDict()) return false;
  const Value::List& keys = rules.dictKeys();
  const Value::List& values = rules.dictValues();
  for (std::size_t i = 0; i < keys.size() && i < values.size(); ++i) {
    const std::string key = keys[i].toString();
    const Value& v = values[i];
    if (key == "body") {
      assignStyleColor(v, &style->body);
    } else if (key == "strong") {
      assignStyleColor(v, &style->strong);
    } else if (key == "muted") {
      assignStyleColor(v, &style->muted);
    } else if (key == "inline_code") {
      assignStyleColor(v, &style->inlineCode);
    } else if (key == "link") {
      assignStyleColor(v, &style->link);
    } else if (key == "link_hover") {
      assignOptionalColor(v, &style->linkHover);
    } else if (key == "code_text") {
      assignStyleColor(v, &style->codeText);
    } else if (key == "code_bg") {
      assignStyleColor(v, &style->codeBg);
    } else if (key == "code_border") {
      assignStyleColor(v, &style->codeBorder);
    } else if (key == "quote_text") {
      assignStyleColor(v, &style->quoteText);
    } else if (key == "quote_bar") {
      assignStyleColor(v, &style->quoteBar);
    } else if (key == "rule") {
      assignStyleColor(v, &style->rule);
    } else if (key == "table_sep") {
      assignStyleColor(v, &style->tableSep);
    } else if (key == "table_header_bg") {
      assignStyleColor(v, &style->tableHeaderBg);
    } else if (key == "table_header_color") {
      assignStyleColor(v, &style->tableHeaderColor);
    } else if (key == "table_bg") {
      assignOptionalColor(v, &style->tableBg);
    } else if (key == "heading_color") {
      assignStyleColor(v, &style->headingColor);
    } else if (key == "task_box_bg") {
      assignStyleColor(v, &style->taskBoxBg);
    } else if (key == "task_box_border") {
      assignStyleColor(v, &style->taskBoxBorder);
    } else if (key == "task_check") {
      assignStyleColor(v, &style->taskCheck);
    } else if (key == "task_check_ink") {
      assignStyleColor(v, &style->taskCheckInk);
    } else if (key == "selection") {
      assignStyleColor(v, &style->selection);
    } else if (key == "body_bg") {
      assignOptionalColor(v, &style->bodyBg);
    } else if (key == "body_border") {
      assignOptionalColor(v, &style->bodyBorder);
    } else if (key == "strong_bg") {
      assignOptionalColor(v, &style->strongBg);
    } else if (key == "strong_border") {
      assignOptionalColor(v, &style->strongBorder);
    } else if (key == "emphasis_color") {
      assignOptionalColor(v, &style->emphasisColor);
    } else if (key == "emphasis_bg") {
      assignOptionalColor(v, &style->emphasisBg);
    } else if (key == "emphasis_border") {
      assignOptionalColor(v, &style->emphasisBorder);
    } else if (key == "strike_color") {
      assignOptionalColor(v, &style->strikeColor);
    } else if (key == "strike_bg") {
      assignOptionalColor(v, &style->strikeBg);
    } else if (key == "strike_border") {
      assignOptionalColor(v, &style->strikeBorder);
    } else if (key == "inline_code_bg") {
      assignOptionalColor(v, &style->inlineCodeBg);
    } else if (key == "inline_code_border") {
      assignOptionalColor(v, &style->inlineCodeBorder);
    } else if (key == "link_bg") {
      assignOptionalColor(v, &style->linkBg);
    } else if (key == "link_border") {
      assignOptionalColor(v, &style->linkBorder);
    } else if (key == "heading_bg") {
      assignOptionalColor(v, &style->headingBg);
    } else if (key == "heading_border") {
      assignOptionalColor(v, &style->headingBorder);
    } else if (key == "quote_bg") {
      assignOptionalColor(v, &style->quoteBg);
    } else if (key == "list_marker") {
      assignOptionalColor(v, &style->listMarkerColor);
    } else if (key == "font_family") {
      assignStyleString(v, &style->fontFamily);
    } else if (key == "strong_font") {
      assignStyleString(v, &style->strongFamily);
    } else if (key == "emphasis_font") {
      assignStyleString(v, &style->emphasisFamily);
    } else if (key == "strike_font") {
      assignStyleString(v, &style->strikeFamily);
    } else if (key == "inline_code_font") {
      assignStyleString(v, &style->inlineCodeFamily);
    } else if (key == "link_font") {
      assignStyleString(v, &style->linkFamily);
    } else if (key == "heading_font") {
      assignStyleString(v, &style->headingFamily);
    } else if (key == "code_font") {
      assignStyleString(v, &style->codeFamily);
    } else if (key == "quote_font") {
      assignStyleString(v, &style->quoteFamily);
    } else if (key == "table_font") {
      assignStyleString(v, &style->tableFamily);
    } else if (key == "table_header_font") {
      assignStyleString(v, &style->tableHeaderFamily);
    } else if (key == "list_marker_font") {
      assignStyleString(v, &style->listMarkerFamily);
    } else if (key == "custom_formats") {
      if (!v.isSequence()) return false;
      std::vector<CustomFormat> parsed;
      for (const Value& item : v.asList()) {
        CustomFormat rule;
        if (!parseCustomFormat(item, &rule)) return false;
        parsed.push_back(std::move(rule));
      }
      style->customFormats = std::move(parsed);
    } else if (key == "heading_sizes" && v.isSequence()) {
      const Value::List& items = v.asList();
      for (std::size_t k = 0; k < items.size() && k < 6; ++k) {
        if (items[k].isNumber()) {
          const int size = static_cast<int>(items[k].toInt());
          if (size > 0) style->headingSizes[k] = size;
        }
      }
    } else if (key == "h1_size" || key == "h2_size" || key == "h3_size" ||
               key == "h4_size" || key == "h5_size" || key == "h6_size") {
      if (v.isNumber()) {
        const int level = key[1] - '1';
        const int size = static_cast<int>(v.toInt());
        if (level >= 0 && level < 6 && size > 0) {
          style->headingSizes[level] = size;
        }
      }
    } else if (v.isNumber()) {
      const int number = std::max(0, static_cast<int>(v.toInt()));
      if (key == "code_font_size") style->codeFontSize = std::max(1, number);
      else if (key == "code_line_height") {
        style->codeLineHeight = std::max(1, number);
      } else if (key == "heading_line_extra") {
        style->headingLineExtra = number;
      } else if (key == "paragraph_gap") style->paragraphGap = number;
      else if (key == "heading_top_gap") style->headingTopGap = number;
      else if (key == "heading_bottom_gap") style->headingBottomGap = number;
      else if (key == "code_outer_gap") style->codeOuterGap = number;
      else if (key == "code_gap") style->codeGap = number;
      else if (key == "code_pad_x") style->codePadX = number;
      else if (key == "code_radius") style->codeRadius = number;
      else if (key == "code_border_width") {
        style->codeBorderWidth = std::max(1, number);
      } else if (key == "quote_top_gap") style->quoteTopGap = number;
      else if (key == "quote_bottom_gap") style->quoteBottomGap = number;
      else if (key == "quote_indent") style->quoteIndent = number;
      else if (key == "quote_bar_width") style->quoteBarWidth = number;
      else if (key == "quote_radius") style->quoteRadius = number;
      else if (key == "rule_top_gap") style->ruleTopGap = number;
      else if (key == "rule_bottom_gap") style->ruleBottomGap = number;
      else if (key == "list_gap") style->listGap = number;
      else if (key == "list_indent") style->listIndent = number;
      else if (key == "list_depth_indent") style->listDepthIndent = number;
      else if (key == "table_top_gap") style->tableTopGap = number;
      else if (key == "table_bottom_gap") style->tableBottomGap = number;
      else if (key == "table_pad_x") style->tablePadX = number;
      else if (key == "table_cell_pad_x") style->tableCellPadX = number;
      else if (key == "table_cell_pad_y") style->tableCellPadY = number;
      else if (key == "table_border_width") {
        style->tableBorderWidth = std::max(1, number);
      } else if (key == "table_radius") style->tableRadius = number;
      else if (key == "body_font_size") style->bodyFontSize = number;
      else if (key == "body_border_width") style->bodyBorderWidth = number;
      else if (key == "body_radius") style->bodyRadius = number;
      else if (key == "strong_border_width") {
        style->strongBorderWidth = number;
      } else if (key == "strong_radius") style->strongRadius = number;
      else if (key == "emphasis_border_width") {
        style->emphasisBorderWidth = number;
      } else if (key == "emphasis_radius") style->emphasisRadius = number;
      else if (key == "strike_border_width") {
        style->strikeBorderWidth = number;
      } else if (key == "strike_radius") style->strikeRadius = number;
      else if (key == "inline_code_border_width") {
        style->inlineCodeBorderWidth = number;
      } else if (key == "inline_code_radius") {
        style->inlineCodeRadius = number;
      } else if (key == "link_border_width") {
        style->linkBorderWidth = number;
      } else if (key == "link_radius") style->linkRadius = number;
      else if (key == "heading_border_width") {
        style->headingBorderWidth = number;
      } else if (key == "heading_radius") style->headingRadius = number;
    } else if (key == "heading_bold") {
      style->headingBold = v.toBool();
    } else if (key == "code_mono") {
      style->codeMono = v.toBool();
    } else if (key == "code_highlight") {
      style->codeHighlight = v.toBool();
    } else if (key == "link_underline") {
      style->linkUnderline = v.toBool();
    } else if (key == "body_bold") {
      style->bodyBold = v.toBool();
    } else if (key == "body_italic") {
      style->bodyItalic = v.toBool();
    } else if (key == "strong_bold") {
      style->strongBold = v.toBool();
    } else if (key == "strong_italic") {
      style->strongItalic = v.toBool();
    } else if (key == "emphasis_bold") {
      style->emphasisBold = v.toBool();
    } else if (key == "emphasis_italic") {
      style->emphasisItalic = v.toBool();
    } else if (key == "strike_bold") {
      style->strikeBold = v.toBool();
    } else if (key == "strike_italic") {
      style->strikeItalic = v.toBool();
    } else if (key == "inline_code_bold") {
      style->inlineCodeBold = v.toBool();
    } else if (key == "inline_code_italic") {
      style->inlineCodeItalic = v.toBool();
    } else if (key == "link_bold") {
      style->linkBold = v.toBool();
    } else if (key == "link_italic") {
      style->linkItalic = v.toBool();
    } else if (key == "heading_italic") {
      style->headingItalic = v.toBool();
    } else if (key == "code_bold") {
      style->codeBold = v.toBool();
    } else if (key == "code_italic") {
      style->codeItalic = v.toBool();
    } else if (key == "quote_bold") {
      style->quoteBold = v.toBool();
    } else if (key == "quote_italic") {
      style->quoteItalic = v.toBool();
    } else if (key == "table_bold") {
      style->tableBold = v.toBool();
    } else if (key == "table_italic") {
      style->tableItalic = v.toBool();
    } else if (key == "table_header_bold") {
      style->tableHeaderBold = v.toBool();
    } else if (key == "table_header_italic") {
      style->tableHeaderItalic = v.toBool();
    } else if (key == "list_marker_bold") {
      style->listMarkerBold = v.toBool();
    } else if (key == "list_marker_italic") {
      style->listMarkerItalic = v.toBool();
    }
  }
  return true;
}

Value customFormatsToValue(const std::vector<CustomFormat>& rules) {
  Value::List ruleItems;
  for (const CustomFormat& rule : rules) {
    Value::List rk;
    Value::List rv;
    auto rput = [&](const char* key, const Value& value) {
      rk.push_back(Value(key));
      rv.push_back(value);
    };
    if (!rule.name.empty()) rput("name", Value(rule.name));
    rput("regex", Value(rule.pattern));
    rput("ignore_case", Value(rule.ignoreCase));
    const char* scope =
        rule.lineOnly ? "line" : rule.isBlock ? "block" : "inline";
    rput("scope", Value(scope));
    rput("group", Value(static_cast<long long>(rule.group)));
    rput("markdown", rule.blockMarkdown ? Value("block") : Value(rule.markdown));
    if (rule.fitWidth) rput("width", Value("fit"));
    if (rule.alignRight) rput("align", Value("right"));
    if (rule.trailingLink) rput("trailing_link", Value(true));
    if (rule.singleLine) rput("single_line", Value(true));
    if (rule.maxWidthPercent != 100) {
      rput("max_width_percent", Value(rule.maxWidthPercent));
    }
    if (rule.hasEndRegex) rput("end_regex", Value(rule.endPattern));
    rput("font_size", Value(static_cast<long long>(rule.fontSize)));
    rput("pad_x", Value(static_cast<long long>(rule.padX)));
    rput("pad_y", Value(static_cast<long long>(rule.padY)));
    rput("margin_top", Value(static_cast<long long>(rule.marginTop)));
    rput("margin_bottom",
         Value(static_cast<long long>(rule.marginBottom)));
    if (rule.hasColor) rput("color", Value(formatColor(rule.color)));
    if (rule.hasBold) rput("bold", Value(rule.bold));
    if (rule.hasItalic) rput("italic", Value(rule.italic));
    if (rule.hasFamily) rput("font", Value(rule.family));
    if (rule.hasBg) rput("bg", Value(formatColor(rule.bg)));
    if (rule.hasBorderColor) {
      rput("border_color", Value(formatColor(rule.borderColor)));
    }
    if (rule.hasBorderWidth) rput("border_width", Value(rule.borderWidth));
    if (rule.hasBorderRadius) {
      rput("border_radius", Value(rule.borderRadius));
    }
    ruleItems.push_back(Value::dict(rk, rv));
  }
  return Value::list(std::move(ruleItems));
}

Value styleToValue(const MarkdownStyle& style) {
  Value::List keys;
  Value::List values;
  auto put = [&](const char* key, const Value& value) {
    keys.push_back(Value(key));
    values.push_back(value);
  };
  auto colorText = [](Color color) {
    return color == kNoColor ? std::string() : formatColor(color);
  };
  auto putColor = [&](const char* key, Color color) {
    put(key, Value(formatColor(color)));
  };
  auto putOptionalColor = [&](const char* key, Color color) {
    put(key, Value(colorText(color)));
  };
  auto putText = [&](const char* key, const std::string& text) {
    put(key, Value(text));
  };
  auto putInt = [&](const char* key, int value) {
    put(key, Value(static_cast<long long>(value)));
  };
  auto putBool = [&](const char* key, bool value) {
    put(key, Value(value));
  };
  putColor("body", style.body);
  putColor("strong", style.strong);
  putColor("muted", style.muted);
  putColor("inline_code", style.inlineCode);
  putColor("link", style.link);
  putOptionalColor("link_hover", style.linkHover);
  putColor("code_text", style.codeText);
  putColor("code_bg", style.codeBg);
  putColor("code_border", style.codeBorder);
  putColor("quote_text", style.quoteText);
  putColor("quote_bar", style.quoteBar);
  putColor("rule", style.rule);
  putColor("table_sep", style.tableSep);
  putColor("table_header_bg", style.tableHeaderBg);
  putColor("table_header_color", style.tableHeaderColor);
  putOptionalColor("table_bg", style.tableBg);
  putColor("heading_color", style.headingColor);
  putColor("task_box_bg", style.taskBoxBg);
  putColor("task_box_border", style.taskBoxBorder);
  putColor("task_check", style.taskCheck);
  putColor("task_check_ink", style.taskCheckInk);
  putColor("selection", style.selection);
  putOptionalColor("body_bg", style.bodyBg);
  putOptionalColor("body_border", style.bodyBorder);
  putOptionalColor("strong_bg", style.strongBg);
  putOptionalColor("strong_border", style.strongBorder);
  putOptionalColor("emphasis_color", style.emphasisColor);
  putOptionalColor("emphasis_bg", style.emphasisBg);
  putOptionalColor("emphasis_border", style.emphasisBorder);
  putOptionalColor("strike_color", style.strikeColor);
  putOptionalColor("strike_bg", style.strikeBg);
  putOptionalColor("strike_border", style.strikeBorder);
  putOptionalColor("inline_code_bg", style.inlineCodeBg);
  putOptionalColor("inline_code_border", style.inlineCodeBorder);
  putOptionalColor("link_bg", style.linkBg);
  putOptionalColor("link_border", style.linkBorder);
  putOptionalColor("heading_bg", style.headingBg);
  putOptionalColor("heading_border", style.headingBorder);
  putOptionalColor("quote_bg", style.quoteBg);
  putOptionalColor("list_marker", style.listMarkerColor);
  putText("font_family", style.fontFamily);
  putText("strong_font", style.strongFamily);
  putText("emphasis_font", style.emphasisFamily);
  putText("strike_font", style.strikeFamily);
  putText("inline_code_font", style.inlineCodeFamily);
  putText("link_font", style.linkFamily);
  putText("heading_font", style.headingFamily);
  putText("code_font", style.codeFamily);
  putText("quote_font", style.quoteFamily);
  putText("table_font", style.tableFamily);
  putText("table_header_font", style.tableHeaderFamily);
  putText("list_marker_font", style.listMarkerFamily);
  putInt("body_font_size", style.bodyFontSize);
  putInt("body_border_width", style.bodyBorderWidth);
  putInt("body_radius", style.bodyRadius);
  putInt("strong_border_width", style.strongBorderWidth);
  putInt("strong_radius", style.strongRadius);
  putInt("emphasis_border_width", style.emphasisBorderWidth);
  putInt("emphasis_radius", style.emphasisRadius);
  putInt("strike_border_width", style.strikeBorderWidth);
  putInt("strike_radius", style.strikeRadius);
  putInt("inline_code_border_width", style.inlineCodeBorderWidth);
  putInt("inline_code_radius", style.inlineCodeRadius);
  putInt("link_border_width", style.linkBorderWidth);
  putInt("link_radius", style.linkRadius);
  putInt("heading_border_width", style.headingBorderWidth);
  putInt("heading_radius", style.headingRadius);
  putInt("code_border_width", style.codeBorderWidth);
  putInt("quote_radius", style.quoteRadius);
  putInt("table_radius", style.tableRadius);
  Value::List sizes;
  for (int i = 0; i < 6; ++i) {
    sizes.push_back(Value(static_cast<long long>(style.headingSizes[i])));
  }
  put("heading_sizes", Value::list(std::move(sizes)));
  putInt("code_font_size", style.codeFontSize);
  putInt("code_line_height", style.codeLineHeight);
  putInt("heading_line_extra", style.headingLineExtra);
  putInt("paragraph_gap", style.paragraphGap);
  putInt("heading_top_gap", style.headingTopGap);
  putInt("heading_bottom_gap", style.headingBottomGap);
  putInt("code_outer_gap", style.codeOuterGap);
  putInt("code_gap", style.codeGap);
  putInt("code_pad_x", style.codePadX);
  putInt("code_radius", style.codeRadius);
  putInt("quote_top_gap", style.quoteTopGap);
  putInt("quote_bottom_gap", style.quoteBottomGap);
  putInt("quote_indent", style.quoteIndent);
  putInt("quote_bar_width", style.quoteBarWidth);
  putInt("rule_top_gap", style.ruleTopGap);
  putInt("rule_bottom_gap", style.ruleBottomGap);
  putInt("list_gap", style.listGap);
  putInt("list_indent", style.listIndent);
  putInt("list_depth_indent", style.listDepthIndent);
  putInt("table_top_gap", style.tableTopGap);
  putInt("table_bottom_gap", style.tableBottomGap);
  putInt("table_pad_x", style.tablePadX);
  putInt("table_cell_pad_x", style.tableCellPadX);
  putInt("table_cell_pad_y", style.tableCellPadY);
  putInt("table_border_width", style.tableBorderWidth);
  putBool("heading_bold", style.headingBold);
  putBool("heading_italic", style.headingItalic);
  putBool("code_mono", style.codeMono);
  putBool("code_highlight", style.codeHighlight);
  putBool("link_underline", style.linkUnderline);
  putBool("body_bold", style.bodyBold);
  putBool("body_italic", style.bodyItalic);
  putBool("strong_bold", style.strongBold);
  putBool("strong_italic", style.strongItalic);
  putBool("emphasis_bold", style.emphasisBold);
  putBool("emphasis_italic", style.emphasisItalic);
  putBool("strike_bold", style.strikeBold);
  putBool("strike_italic", style.strikeItalic);
  putBool("inline_code_bold", style.inlineCodeBold);
  putBool("inline_code_italic", style.inlineCodeItalic);
  putBool("link_bold", style.linkBold);
  putBool("link_italic", style.linkItalic);
  putBool("code_bold", style.codeBold);
  putBool("code_italic", style.codeItalic);
  putBool("quote_bold", style.quoteBold);
  putBool("quote_italic", style.quoteItalic);
  putBool("table_bold", style.tableBold);
  putBool("table_italic", style.tableItalic);
  putBool("table_header_bold", style.tableHeaderBold);
  putBool("table_header_italic", style.tableHeaderItalic);
  putBool("list_marker_bold", style.listMarkerBold);
  putBool("list_marker_italic", style.listMarkerItalic);

  put("custom_formats", customFormatsToValue(style.customFormats));
  return Value::dict(keys, values);
}
}  // namespace

struct MarkdownPreview::Impl {
  struct Line {
    std::string text;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int fontPx = 14;
    Color color = kBody;
    bool bold = false;
    bool mono = false;
    bool italic = false;
    std::string family;
    std::vector<Span> spans;
    std::size_t docStart = 0;
    // 行首列表标记（如 "• "、"1. "）不可选中，选择与命中测试从这里开始。
    std::size_t selectableStart = 0;
    int linkPadX = 0;
    // 两端对齐行：按块定位绘制，xMap 给选区/命中测试提供字节到行内 x 的映射。
    bool justified = false;
    std::vector<int> chunkStarts;
    std::vector<int> chunkX;
    std::vector<int> xMap;
  };

  struct Block {
    Rect rect;
    int radius = 0;
    int strokeWidth = 1;
    Color fill = kNoColor;
    Color stroke = kNoColor;
  };

  enum class Drag { none, select, action, vThumb };

  // 当前鼠标下的链接。聊天预览用它把操作行从灰色提升为黑色，
  // 同时显示同一链接上的折叠箭头。普通 Markdown 未设置 link_hover 时
  // 不改变原有渲染。
  std::string hoveredLink;

  struct TableBox {
    Rect rect;
    int rows = 0;
    int cols = 0;
  };

  struct HeadingAnchor {
    int sourceLine;
    int top;
  };

  struct TaskMarker {
    Rect box;
    bool checked = false;
  };

  MarkdownPreview* owner = nullptr;
  mutable bool layoutDirty = true;
  mutable int layoutWidthPx = -1;
  mutable int layoutOffsetPx = 0;
  mutable int layoutFontPx = -1;
  mutable int layoutLinePx = -1;
  mutable int layoutPadX = -1;
  mutable int layoutPadY = -1;
  mutable std::vector<Line> lines;
  mutable std::vector<Block> blocks;
  mutable std::vector<TableBox> tables;
  mutable std::vector<TaskMarker> taskMarkers;
  mutable std::vector<HeadingAnchor> headings;
  mutable std::string plainText;
  mutable int contentHeightPx = 0;

  std::size_t selAnchor = 0;
  std::size_t selCaret = 0;
  bool selecting = false;
  bool hasSelection = false;
  Drag drag = Drag::none;
  int dragGrab = 0;
  int scrollPx = 0;
  std::string pressLink;
  ScrollBarStyle scrollStyle;
  ScrollBarState scrollBar;
  MarkdownStyle style;
  std::vector<std::pair<CustomFormat, std::string>> formatted;
  struct CodeSpan {
    std::size_t start = 0;
    std::size_t end = 0;
    Color color = kCodeText;
  };
  // 代码高亮结果只取决于代码文本、语言和规则，窗口宽度变化时直接复用。
  mutable std::unordered_map<std::string, std::vector<CodeSpan>> codeSpanCache;
  mutable InlineContext inlineContext;
  bool customStyle = false;
  // 代码块高亮直接复用 CodeEditor 的语言配置与分词引擎；实例不挂到视图树。
  std::shared_ptr<CodeEditor> highlighter;

  explicit Impl(MarkdownPreview* view) : owner(view) {
    highlighter = std::make_shared<CodeEditor>();
    highlighter->setProperty("highlight", Value(true));
    highlighter->setProperty("read_only", Value(true));
  }

  int px(int design) const {
    return static_cast<int>(static_cast<long long>(design) * owner->dpi() / 96);
  }
  int toDesign(int pixels) const {
    const int dpi = owner->dpi();
    if (dpi <= 96) return pixels;
    return static_cast<int>((static_cast<long long>(pixels) * 96 + dpi / 2) / dpi);
  }

  void markDirty() {
    layoutDirty = true;
    if (owner->window() != nullptr) owner->requestLayout();
  }

  int horizontalPadding() const {
    if (owner->autoHeight) return owner->padX;
    // 左右对称，右侧留白容纳滚动条并与正文保持至少 4 个设计像素的间隔。
    const int bar = std::max({scrollStyle.width, scrollStyle.thumbWidth,
                              scrollStyle.hotThumbWidth});
    return std::max(owner->padX, scrollStyle.margin + bar + 4);
  }

  int baseFontPx() const { return std::max(1, px(owner->fontSize)); }

  int bodyLinePx() const {
    if (owner->lineHeight > 0) return std::max(1, px(owner->lineHeight));
    const int f = baseFontPx();
    return std::max(1, static_cast<int>(f * 1.5f + 0.5f));
  }

  int advanceCached(const std::string& part, int fontPx, bool bold, bool mono,
                    bool italic = false,
                    const std::string& family = std::string()) const {
    if (part.empty()) return 0;
    static std::unordered_map<std::string, int> cache;
    std::string key;
    key.reserve(part.size() + family.size() + 16);
    key += std::to_string(fontPx);
    key.push_back(bold ? 'b' : '-');
    key.push_back(mono ? 'm' : '-');
    key.push_back(italic ? 'i' : '-');
    key.push_back('|');
    key += family;
    key.push_back('|');
    key += part;
    const auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    const int width =
        native::advanceTextStyled(part, fontPx, bold, mono, italic, family);
    if (cache.size() >= 65536) cache.clear();
    cache.emplace(std::move(key), width);
    return width;
  }

  int widthOfRange(const std::string& text, std::size_t start,
                   std::size_t end, int fontPx, Color color, bool bold,
                   bool mono) const {
    (void)color;
    return advanceCached(text.substr(start, end - start), fontPx, bold, mono);
  }

  // 保留原始区间和语法类型，裁行及表格换行时仍能识别行内代码。
  Span styleAt(const StyledText& styled, Color baseColor, bool baseBold,
               std::size_t byte) const {
    Span out;
    out.start = byte;
    out.end = styled.text.size();
    out.color = baseColor;
    out.bold = baseBold;
    for (const Span& span : styled.spans) {
      if (span.start > byte) {
        out.end = span.start;
        break;
      }
      if (byte < span.end) return span;
    }
    return out;
  }

  // 只为带底色或边框的行内代码预留宽度，选区和复制仍使用原文字节。
  int inlinePadX(const Span& span) const {
    if (!(span.kind & kSpanInlineCode) ||
        (span.background == kNoColor && span.borderColor == kNoColor)) {
      return 0;
    }
    return px(3);
  }

  int spanWidth(const std::string& value, const Span& span, int fontPx) const {
    if (span.image) return span.imageWidth > 0 ? span.imageWidth : fontPx;
    return advanceCached(value.substr(span.start, span.end - span.start), fontPx,
                         span.bold, span.mono, span.italic, span.family) +
           2 * inlinePadX(span);
  }

  struct TextUnit {
    std::size_t start = 0;
    std::size_t end = 0;
    bool space = false;
    int width = 0;
  };

  int measureRangeStyled(const StyledText& styled, std::size_t a,
                         std::size_t b, int fontPx, Color baseColor,
                         bool baseBold) const {
    if (a >= b) return 0;
    int total = 0;
    std::size_t i = a;
    while (i < b) {
      Span span = styleAt(styled, baseColor, baseBold, i);
      span.start = i;
      span.end = std::min(span.end, b);
      total += spanWidth(styled.text, span, fontPx);
      i = span.end;
    }
    return total;
  }

  // 切分换行单元：英文单词作为整体，中文单字可断行，空白单独成单元。
  std::vector<TextUnit> splitUnits(const StyledText& styled, int fontPx,
                                   Color baseColor, bool baseBold) const {
    std::vector<TextUnit> units;
    const std::string& text = styled.text;
    auto code = styled.spans.begin();
    auto isSpaceCp = [](int cp) { return cp == ' ' || cp == '\t'; };
    std::size_t i = 0;
    while (i < text.size()) {
      // 短代码整体换行，避免两端对齐把框内的空格拉长。超宽时再按码点拆开。
      while (code != styled.spans.end() &&
             (code->end <= i || (!code->image && !inlinePadX(*code)))) ++code;
      if (code != styled.spans.end() && i == code->start) {
        units.push_back({i, code->end, false, spanWidth(text, *code, fontPx)});
        i = code->end;
        continue;
      }
      const std::size_t n =
          code == styled.spans.end() ? text.size() : code->start;
      std::size_t len = 0;
      const int cp = utf8Decode(text, i, &len);
      if (len == 0) len = 1;
      const std::size_t start = i;
      bool space = false;
      if (isSpaceCp(cp)) {
        space = true;
        i += len;
        while (i < n) {
          std::size_t l2 = 0;
          const int c2 = utf8Decode(text, i, &l2);
          if (!isSpaceCp(c2)) break;
          i += l2 == 0 ? 1 : l2;
        }
      } else if (isCjkCp(cp)) {
        i += len;
      } else if (cp >= 0x2E80) {
        // 表情/符号序列：把变体选择符、肤色修饰与 ZWJ 连接保持在同一个单元。
        int prev = cp;
        i += len;
        while (i < n) {
          std::size_t l2 = 0;
          const int c2 = utf8Decode(text, i, &l2);
          if (l2 == 0) l2 = 1;
          const bool modifier =
              c2 == 0xFE0F || c2 == 0xFE0E || c2 == 0x20E3 ||
              (c2 >= 0x1F3FB && c2 <= 0x1F3FF) ||
              (c2 >= 0xE0020 && c2 <= 0xE007F);
          if (modifier || c2 == 0x200D || prev == 0x200D) {
            prev = c2;
            i += l2;
          } else {
            break;
          }
        }
      } else {
        // 英文/数字/普通符号：连续非空白非中文片段视为一个完整单词。
        i += len;
        while (i < n) {
          std::size_t l2 = 0;
          const int c2 = utf8Decode(text, i, &l2);
          if (l2 == 0) l2 = 1;
          if (isSpaceCp(c2) || isCjkCp(c2) || c2 >= 0x2E80) break;
          i += l2;
        }
      }
      TextUnit unit;
      unit.start = start;
      unit.end = i;
      unit.space = space;
      unit.width = measureRangeStyled(styled, start, i, fontPx, baseColor,
                                      baseBold);
      units.push_back(unit);
    }
    return units;
  }

  Line buildLine(const StyledText& styled, std::size_t start, std::size_t end,
                 int x, int y, int fontPx, int height, Color baseColor,
                 bool baseBold, bool baseItalic = false,
                 const std::string& baseFamily = std::string()) const {
    Line line;
    line.text = styled.text.substr(start, end - start);
    line.x = x;
    line.y = y;
    line.height = height;
    line.fontPx = fontPx;
    line.color = baseColor;
    line.bold = baseBold;
    line.mono = false;
    line.italic = baseItalic;
    line.family = baseFamily;
    line.width = 0;
    // 按原区间裁剪，保留行内样式。
    std::size_t i = start;
    while (i < end) {
      Span span = styleAt(styled, baseColor, baseBold, i);
      span.start = i - start;
      i = std::min(span.end, end);
      span.end = i - start;
      line.height = std::max(line.height, span.imageHeight + 2 * span.imageMarginY);
      line.spans.push_back(std::move(span));
    }
    bool uniform = line.spans.size() == 1 &&
                   !line.spans[0].image && !(line.spans[0].kind & kSpanStrike) &&
                   line.spans[0].color == baseColor &&
                   line.spans[0].bold == baseBold && !line.spans[0].mono &&
                   line.spans[0].italic == baseItalic &&
                   line.spans[0].family == baseFamily &&
                   line.spans[0].url.empty() &&
                   line.spans[0].background == kNoColor &&
                   line.spans[0].borderColor == kNoColor &&
                   line.spans[0].borderWidth == 0 &&
                   line.spans[0].borderRadius == 0;
    if (uniform) line.spans.clear();
    line.width = measureLineWidth(line);
    return line;
  }

  void emitLine(const StyledText& styled, std::size_t start, std::size_t end,
                int x, int y, int fontPx, int height, int limit,
                Color baseColor, bool baseBold, bool baseItalic = false,
                const std::string& baseFamily = std::string()) const {
    (void)limit;
    Line line = buildLine(styled, start, end, x, y, fontPx, height, baseColor,
                          baseBold, baseItalic, baseFamily);
    lines.push_back(std::move(line));
  }

  // 按单元输出一行；justify 为 true 时把剩余宽度均分到块与块之间（两端对齐）。
  void emitUnitsLine(const StyledText& styled,
                     const std::vector<TextUnit>& units, int x, int y,
                     int fontPx, int height, int limit, Color baseColor,
                     bool baseBold, bool justify, bool baseItalic = false,
                     const std::string& baseFamily = std::string()) const {
    if (units.empty()) {
      emitLine(styled, 0, 0, x, y, fontPx, height, limit, baseColor,
               baseBold, baseItalic, baseFamily);
      return;
    }
    const std::size_t start = units.front().start;
    const std::size_t end = units.back().end;
    Line line = buildLine(styled, start, end, x, y, fontPx, height,
                          baseColor, baseBold, baseItalic, baseFamily);
    // 复用断行时测过的单元宽度，避免把英文单词与尾随空格合测后产生舍入偏差。
    int naturalWidth = 0;
    int count = 0;
    for (const TextUnit& unit : units) {
      naturalWidth += unit.width;
      if (!unit.space) ++count;
    }
    if (justify && count > 1 && naturalWidth <= limit) {
      const int gaps = count - 1;
      const int extra = limit - naturalWidth;
      line.justified = true;
      line.width = limit;
      line.xMap.assign(line.text.size() + 1, 0);
      line.chunkStarts.reserve(count);
      line.chunkX.reserve(count);
      int cursor = 0;
      int offset = 0;
      int index = 0;
      for (const TextUnit& unit : units) {
        if (!unit.space) {
          // 按累计比例取整，让余下的像素均匀落在整行，而非挤在行首。
          offset = static_cast<int>(
              (static_cast<long long>(extra) * index + gaps / 2) / gaps);
          line.chunkStarts.push_back(static_cast<int>(unit.start - start));
          line.chunkX.push_back(cursor + offset);
          ++index;
        }
        int curX = cursor + offset;
        cursor += unit.width;
        const int right = cursor + offset;
        std::size_t p = unit.start;
        while (p < unit.end) {
          std::size_t len = 0;
          utf8Decode(styled.text, p, &len);
          len = std::min(len ? len : 1, unit.end - p);
          for (std::size_t b = p; b < p + len; ++b) {
            line.xMap[b - start] = curX;
          }
          // 单元末端直接使用排版宽度，只有单元内的选区需要逐字计算。
          if (p + len < unit.end) {
            const Span st = styleAt(styled, baseColor, baseBold, p);
            if (st.image) {
              p += len;
              continue;
            }
            if (p == unit.start) curX += inlinePadX(st);
            curX += advanceCached(styled.text.substr(p, len), fontPx, st.bold,
                                  st.mono, st.italic, st.family);
            curX = std::min(curX, right);
          }
          p += len;
        }
        line.xMap[unit.end - start] = right;
      }
    }
    lines.push_back(std::move(line));
  }

  int measureLineWidth(const Line& line) const {
    if (line.spans.empty()) {
      return advanceCached(line.text, line.fontPx, line.bold, line.mono,
                           line.italic, line.family);
    }
    int total = 0;
    for (const Span& span : line.spans) {
      total += spanWidth(line.text, span, line.fontPx);
    }
    return total;
  }

  // 超宽单元按码点截断，折行后的每个代码片段都要给左右边框留出空间。
  TextUnit fitUnit(const StyledText& styled, std::size_t start,
                   std::size_t end, int limit, int fontPx,
                   Color baseColor, bool baseBold) const {
    TextUnit part{start, start, false, 0};
    while (part.end < end) {
      std::size_t len = 0;
      utf8Decode(styled.text, part.end, &len);
      len = std::min(len ? len : 1, end - part.end);
      const Span st = styleAt(styled, baseColor, baseBold, part.end);
      if (part.end == start) part.width = 2 * inlinePadX(st);
      const int adv = advanceCached(styled.text.substr(part.end, len), fontPx,
                                    st.bold, st.mono, st.italic, st.family);
      if (part.end > start && part.width + adv > limit) break;
      part.width += adv;
      part.end += len;
    }
    return part;
  }

  int addRuns(StyledText& styled, int x, int top, int firstW, int contX,
              int contW, int fontPx, int lineH, Color baseColor,
              bool baseBold, bool justify = true, bool baseItalic = false,
              const std::string& baseFamily = std::string()) const {
    if (firstW < 20) firstW = 20;
    if (contW < 20) contW = 20;
    // 显式尺寸以逻辑像素指定。过宽图片整体缩放，避免按替代文字拆成多行。
    for (Span& span : styled.spans) {
      if (!span.image || (!span.imageWidth && !span.imageHeight)) continue;
      const Size size = span.image->intrinsicSize();
      const int sw = std::max(1, size.width);
      const int sh = std::max(1, size.height);
      long long w = px(span.imageWidth);
      long long h = px(span.imageHeight);
      if (!w) w = std::max(1LL, (h * sw + sh / 2) / sh);
      if (!h) h = std::max(1LL, (w * sh + sw / 2) / sw);
      span.imageWidth = static_cast<int>(std::min<long long>(w, std::min(firstW, contW)));
      span.imageHeight = static_cast<int>(std::clamp(
          (h * span.imageWidth + w / 2) / w, 1LL, static_cast<long long>(px(8192))));
      span.imageMarginY = px(span.imageMarginY);
    }
    const std::size_t total = styled.text.size();
    if (total == 0) {
      emitLine(styled, 0, 0, x, top, fontPx, lineH, firstW, baseColor,
               baseBold, baseItalic, baseFamily);
      return top + lineH;
    }
    const std::vector<TextUnit> units =
        splitUnits(styled, fontPx, baseColor, baseBold);
    std::vector<TextUnit> lineUnits;
    int y = top;
    int lineX = x;
    int limit = firstW;
    int width = 0;
    auto dropTrailingSpaces = [&]() {
      while (!lineUnits.empty() && lineUnits.back().space) {
        width -= lineUnits.back().width;
        lineUnits.pop_back();
      }
    };
    auto flush = [&](bool doJustify) {
      dropTrailingSpaces();
      if (lineUnits.empty()) {
        emitLine(styled, 0, 0, lineX, y, fontPx, lineH, limit, baseColor,
                 baseBold, baseItalic, baseFamily);
      } else {
        emitUnitsLine(styled, lineUnits, lineX, y, fontPx, lineH, limit,
                      baseColor, baseBold, doJustify && justify, baseItalic,
                      baseFamily);
      }
      y += lines.back().height;
      lineUnits.clear();
      width = 0;
      lineX = contX;
      limit = contW;
    };
    for (std::size_t u = 0; u < units.size(); ++u) {
      const TextUnit& unit = units[u];
      if (unit.space) {
        if (lineUnits.empty()) continue;
        lineUnits.push_back(unit);
        width += unit.width;
        continue;
      }
      if (!lineUnits.empty() && width + unit.width > limit) {
        flush(true);
      }
      if (lineUnits.empty() && unit.width > limit) {
        // 超长单词/长 URL：只能按码点硬拆，避免整行溢出。
        std::size_t p = unit.start;
        while (p < unit.end) {
          const TextUnit sub = fitUnit(styled, p, unit.end, limit, fontPx,
                                       baseColor, baseBold);
          lineUnits.push_back(sub);
          width = sub.width;
          p = sub.end;
          if (p < unit.end) flush(false);
        }
        continue;
      }
      lineUnits.push_back(unit);
      width += unit.width;
    }
    if (!lineUnits.empty()) {
      dropTrailingSpaces();
      if (!lineUnits.empty()) {
        emitUnitsLine(styled, lineUnits, lineX, y, fontPx, lineH, limit,
                      baseColor, baseBold, false, baseItalic, baseFamily);
      }
    } else if (y == top) {
      emitLine(styled, 0, 0, lineX, y, fontPx, lineH, limit, baseColor,
               baseBold, baseItalic, baseFamily);
    }
    return y + lines.back().height;
  }

  // 与 buildLine / 绘制同一套 span 宽度，避免逐字符取整累积后超出代码框。
  int measureCodeRange(const StyledText& styled, std::size_t start,
                       std::size_t end, int fontPx, Color baseColor,
                       bool baseBold, bool baseItalic,
                       const std::string& baseFamily) const {
    if (end <= start) return 0;
    if (styled.spans.empty()) {
      return advanceCached(styled.text.substr(start, end - start), fontPx,
                           baseBold, style.codeMono, baseItalic, baseFamily);
    }
    int total = 0;
    std::size_t i = start;
    while (i < end) {
      Span span = styleAt(styled, baseColor, baseBold, i);
      const std::size_t stop = std::min(span.end, end);
      if (stop <= i) break;
      total += advanceCached(styled.text.substr(i, stop - i), fontPx, span.bold,
                             span.mono, span.italic, span.family);
      i = stop;
    }
    return total;
  }

  // 代码按原文换行。段落排版会清掉行首尾空格，还会在换行时拉宽词间距。
  int addCodeLine(const StyledText& styled, int x, int top, int maxW,
                  int fontPx, int lineH) const {
    if (maxW < 20) maxW = 20;
    // 代码字体的 GDI 测量和最终绘制在部分 DPI 下会有少量舍入差异。
    // 预留一个很小的安全边距，避免最后几个字符越过代码卡片右边界。
    const int safeW = std::max(20, maxW - px(8));
    const std::size_t total = styled.text.size();
    if (total == 0) {
      emitLine(styled, 0, 0, x, top, fontPx, lineH, maxW, style.codeText,
               style.codeBold, style.codeItalic, style.codeFamily);
      return top + lineH;
    }
    std::vector<std::size_t> cuts;
    cuts.reserve(total + 1);
    cuts.push_back(0);
    std::size_t p = 0;
    while (p < total) {
      std::size_t len = 0;
      utf8Decode(styled.text, p, &len);
      if (len == 0) len = 1;
      p = std::min(total, p + len);
      cuts.push_back(p);
    }
    int y = top;
    std::size_t index = 0;
    while (index + 1 < cuts.size()) {
      const std::size_t start = cuts[index];
      const int remaining = measureCodeRange(
          styled, start, total, fontPx, style.codeText, style.codeBold,
          style.codeItalic, style.codeFamily);
      if (remaining <= safeW) {
        emitLine(styled, start, total, x, y, fontPx, lineH, maxW,
                 style.codeText, style.codeBold, style.codeItalic,
                 style.codeFamily);
        y += lineH;
        break;
      }
      std::size_t lo = index + 1;
      std::size_t hi = cuts.size() - 1;
      if (measureCodeRange(styled, start, cuts[lo], fontPx, style.codeText,
                           style.codeBold, style.codeItalic,
                           style.codeFamily) <= safeW) {
        while (lo < hi) {
          const std::size_t mid = (lo + hi + 1) / 2;
          if (measureCodeRange(styled, start, cuts[mid], fontPx,
                               style.codeText, style.codeBold,
                               style.codeItalic, style.codeFamily) <= safeW) {
            lo = mid;
          } else {
            hi = mid - 1;
          }
        }
      }
      emitLine(styled, start, cuts[lo], x, y, fontPx, lineH, maxW,
               style.codeText, style.codeBold, style.codeItalic,
               style.codeFamily);
      y += lineH;
      index = lo;
    }
    return y;
  }

  int addInline(const std::string& text, int x, int top, int maxW,
                int fontPx, int lineH, Color color, bool bold,
                bool italic = false,
                const std::string& family = std::string()) const {
    StyledText styled =
        parseInline(inlineContext, text, color, bold, style, italic, family);
    return addRuns(styled, x, top, maxW, x, maxW, fontPx, lineH, color, bold,
                   true, italic, family);
  }

  int headingSizePx(int level, int baseFontPx) const {
    if (level < 1) level = 1;
    if (level > 6) level = 6;
    const int design = style.headingSizes[level - 1];
    return std::max(1, static_cast<int>(
                           static_cast<long long>(design) * baseFontPx / 14));
  }

  int measureStyled(const StyledText& styled, int fontPx, bool baseBold) const {
    if (styled.text.empty()) return 0;
    if (styled.spans.empty()) {
      return advanceCached(styled.text, fontPx, baseBold, false);
    }
    int total = 0;
    for (const Span& span : styled.spans) {
      total += spanWidth(styled.text, span, fontPx);
    }
    return total;
  }

  // 单行块按可用宽度裁出省略号，保持文本、span、链接和选区偏移一致。
  // 尾部箭头图标单独保留，长标题不会把展开控件一起裁掉。
  StyledText clipSingleLine(const StyledText& styled, int limit, int fontPx,
                            Color baseColor, bool baseBold, bool baseItalic,
                            const std::string& baseFamily) const {
    const std::string ellipsis = "…";
    if (styled.text.empty() ||
        measureStyled(styled, fontPx, baseBold) <= limit) {
      return styled;
    }
    const bool hasTail = styled.spans.size() >= 2 &&
                         styled.spans.back().image &&
                         styled.spans.back().start > 0;
    std::size_t contentEnd = hasTail ? styled.spans.back().start
                                     : styled.text.size();
    if (hasTail) {
      while (contentEnd > 0 && styled.text[contentEnd - 1] == ' ') {
        --contentEnd;
      }
    }
    auto addBaseSpan = [&](StyledText& out, std::size_t start,
                           std::size_t end) {
      Span span;
      span.start = start;
      span.end = end;
      span.color = baseColor;
      span.bold = baseBold;
      span.italic = baseItalic;
      span.family = baseFamily;
      out.spans.push_back(std::move(span));
    };
    auto makeClip = [&](std::size_t end, bool keepTail) {
      StyledText out;
      if (end > contentEnd) end = contentEnd;
      out.text = styled.text.substr(0, end);
      out.text += ellipsis;
      for (const Span& span : styled.spans) {
        if (span.start >= end) break;
        Span clipped = span;
        clipped.end = std::min(span.end, end);
        if (clipped.end <= clipped.start) continue;
        out.spans.push_back(std::move(clipped));
      }
      const std::size_t ellipsisStart = end;
      const std::size_t ellipsisEnd = end + ellipsis.size();
      if (!out.spans.empty() && !out.spans.back().image &&
          out.spans.back().end == ellipsisStart) {
        // 省略号并入前一个文本 span，颜色、链接和行内代码边框都保持一致。
        out.spans.back().end = ellipsisEnd;
      } else {
        addBaseSpan(out, ellipsisStart, ellipsisEnd);
      }
      if (keepTail && hasTail) {
        const std::size_t gapStart = out.text.size();
        out.text.push_back(' ');
        if (!out.spans.empty() && !out.spans.back().image &&
            out.spans.back().end == gapStart) {
          out.spans.back().end = gapStart + 1;
        } else {
          addBaseSpan(out, gapStart, gapStart + 1);
        }
        const Span& tail = styled.spans.back();
        const std::string tailText =
            styled.text.substr(tail.start, tail.end - tail.start);
        Span tailSpan = tail;
        tailSpan.start = out.text.size();
        out.text += tailText;
        tailSpan.end = out.text.size();
        out.spans.push_back(std::move(tailSpan));
      }
      return out;
    };
    bool keepTail = hasTail;
    if (keepTail && measureStyled(makeClip(0, true), fontPx, baseBold) > limit) {
      keepTail = false;
    }
    if (limit <= 0) return makeClip(0, false);
    // 候选切点只落在 UTF-8 码点边界，且不截断图标 span 内部字节。
    auto validCut = [&](std::size_t at) {
      if (at == 0 || at >= contentEnd) return true;
      for (const Span& span : styled.spans) {
        if (!span.image) continue;
        if (span.start < at && at < span.end) return false;
      }
      return true;
    };
    // 先用逐码点缓存宽度快速找到大致切点，再用整段宽度校准。逐码点查询命中
    // 字符缓存，窗口连续缩放时不再为每个二分候选串重建 GDI 测量。
    int budget = limit;
    budget -= advanceCached(ellipsis, fontPx, baseBold, false, baseItalic,
                            baseFamily);
    if (keepTail) {
      budget -= spanWidth(styled.text,
                          styled.spans[styled.spans.size() - 1], fontPx);
      budget -= advanceCached(" ", fontPx, baseBold, false, baseItalic,
                              baseFamily);
    }
    std::size_t cut = 0;
    if (budget > 0) {
      int estimated = 0;
      std::size_t pos = 0;
      std::size_t cursorSpan = 0;
      while (pos < contentEnd) {
        std::size_t len = 0;
        utf8Decode(styled.text, pos, &len);
        if (len == 0) len = 1;
        std::size_t next = pos + len;
        if (next > contentEnd) next = contentEnd;
        while (cursorSpan < styled.spans.size() &&
               styled.spans[cursorSpan].end <= pos) {
          ++cursorSpan;
        }
        const Span st =
            cursorSpan < styled.spans.size() && styled.spans[cursorSpan].start <= pos
                ? styled.spans[cursorSpan]
                : styleAt(styled, baseColor, baseBold, pos);
        if (pos == st.start) estimated += 2 * inlinePadX(st);
        if (!st.image) {
          const std::string ch =
              styled.text.substr(pos, len);
          estimated += advanceCached(ch, fontPx, st.bold, st.mono, st.italic,
                                     st.family);
        } else {
          estimated += spanWidth(styled.text, st, fontPx);
        }
        pos = next;
        if (estimated > budget) break;
        if (validCut(pos)) cut = pos;
      }
    }
    StyledText best = makeClip(cut, keepTail);
    int bestWidth = measureStyled(best, fontPx, baseBold);
    // 估算偏差通常只有几个像素，按实际整段宽度微调切点即可。
    while (bestWidth > limit && cut > 0) {
      std::size_t prev = utf8Prev(styled.text, cut);
      while (prev > 0 && !validCut(prev)) {
        prev = utf8Prev(styled.text, prev);
      }
      if (prev >= cut) break;
      cut = prev;
      best = makeClip(cut, keepTail);
      bestWidth = measureStyled(best, fontPx, baseBold);
    }
    while (bestWidth <= limit && cut < contentEnd) {
      std::size_t pos = cut;
      std::size_t next = cut;
      while (pos < contentEnd) {
        std::size_t len = 0;
        utf8Decode(styled.text, pos, &len);
        if (len == 0) len = 1;
        next = pos + len;
        if (next > contentEnd) next = contentEnd;
        if (validCut(next)) break;
        pos = next;
      }
      if (next <= cut) break;
      StyledText candidate = makeClip(next, keepTail);
      const int candidateWidth = measureStyled(candidate, fontPx, baseBold);
      if (candidateWidth > limit) break;
      cut = next;
      best = std::move(candidate);
      bestWidth = candidateWidth;
    }
    return best;
  }

  std::vector<StyledText> wrapStyled(const StyledText& styled, int maxW,
                                     int fontPx, Color baseColor,
                                     bool baseBold) const {
    std::vector<StyledText> out;
    if (maxW < 8) maxW = 8;
    auto emitSlice = [&](std::size_t a, std::size_t b) {
      StyledText line;
      appendMappedSlice(line, styled, a, b, nullptr);
      if (line.spans.size() == 1 && !line.spans[0].image &&
          !(line.spans[0].kind & kSpanStrike) && line.spans[0].color == baseColor &&
          line.spans[0].bold == baseBold && !line.spans[0].mono &&
          !line.spans[0].italic && line.spans[0].family.empty() &&
          line.spans[0].url.empty() &&
          line.spans[0].background == kNoColor &&
          line.spans[0].borderColor == kNoColor &&
          line.spans[0].borderWidth == 0 && line.spans[0].borderRadius == 0) {
        line.spans.clear();
      }
      out.push_back(std::move(line));
    };
    const std::size_t total = styled.text.size();
    if (total == 0) {
      emitSlice(0, 0);
      return out;
    }
    const std::vector<TextUnit> units =
        splitUnits(styled, fontPx, baseColor, baseBold);
    std::vector<TextUnit> lineUnits;
    int width = 0;
    auto flushUnits = [&]() {
      while (!lineUnits.empty() && lineUnits.back().space) {
        width -= lineUnits.back().width;
        lineUnits.pop_back();
      }
      if (lineUnits.empty()) {
        emitSlice(0, 0);
      } else {
        emitSlice(lineUnits.front().start, lineUnits.back().end);
      }
      lineUnits.clear();
      width = 0;
    };
    for (std::size_t u = 0; u < units.size(); ++u) {
      const TextUnit& unit = units[u];
      if (unit.space) {
        if (lineUnits.empty()) continue;
        lineUnits.push_back(unit);
        width += unit.width;
        continue;
      }
      if (!lineUnits.empty() && width + unit.width > maxW) {
        flushUnits();
      }
      if (lineUnits.empty() && unit.width > maxW) {
        std::size_t p = unit.start;
        while (p < unit.end) {
          const TextUnit sub = fitUnit(styled, p, unit.end, maxW, fontPx,
                                       baseColor, baseBold);
          lineUnits.push_back(sub);
          width = sub.width;
          p = sub.end;
          if (p < unit.end) flushUnits();
        }
        continue;
      }
      lineUnits.push_back(unit);
      width += unit.width;
    }
    if (!lineUnits.empty()) {
      flushUnits();
    } else if (out.empty()) {
      emitSlice(0, 0);
    }
    return out;
  }

  Rect linkBox(const Line& line, const Span& span) const {
    const int left = line.x + xAtByte(line, span.start) - line.linkPadX;
    const int right = line.x + xAtByte(line, span.end) + line.linkPadX;
    return Rect{left, line.y, std::max(left + 1, right), line.y + line.height};
  }

  // 链接的命中区域与脚本取得的 links 使用同一个矩形。
  std::string linkAt(int lx, int ly) const {
    ensureLayout();
    const int contentY = ly + scrollPx;
    for (const Line& line : lines) {
      if (contentY < line.y || contentY > line.y + line.height) continue;
      if (line.spans.empty()) continue;
      for (const Span& span : line.spans) {
        if (span.url.empty()) continue;
        const Rect box = linkBox(line, span);
        if (lx >= box.left && lx <= box.right) return span.url;
      }
    }
    return std::string();
  }

  Value linksValue() const {
    ensureLayout();
    Value::List out;
    for (const Line& line : lines) {
      if (line.spans.empty()) continue;
      const int top = line.y - scrollPx;
      for (const Span& span : line.spans) {
        if (span.url.empty()) continue;
        const Rect box = linkBox(line, span);
        const int x1 = box.left + layoutOffsetPx;
        const int w = box.width();
        Value::List item;
        item.push_back(Value(static_cast<long long>(toDesign(x1))));
        item.push_back(Value(static_cast<long long>(toDesign(top))));
        item.push_back(Value(static_cast<long long>(toDesign(w))));
        item.push_back(
            Value(static_cast<long long>(toDesign(line.height))));
        item.push_back(Value(span.url));
        out.push_back(Value::list(std::move(item)));
      }
    }
    return Value::list(std::move(out));
  }

  Value tablesValue() const {
    ensureLayout();
    Value::List out;
    for (const TableBox& table : tables) {
      const int top = table.rect.top - scrollPx;
      Value::List item;
      item.push_back(Value(static_cast<long long>(toDesign(table.rect.left))));
      item.push_back(Value(static_cast<long long>(toDesign(top))));
      item.push_back(
          Value(static_cast<long long>(toDesign(table.rect.width()))));
      item.push_back(
          Value(static_cast<long long>(toDesign(table.rect.height()))));
      item.push_back(Value(static_cast<long long>(table.rows)));
      item.push_back(Value(static_cast<long long>(table.cols)));
      out.push_back(Value::list(std::move(item)));
    }
    return Value::list(std::move(out));
  }

  Value tasksValue() const {
    ensureLayout();
    Value::List out;
    for (const TaskMarker& marker : taskMarkers) {
      const int top = marker.box.top - scrollPx;
      Value::List item;
      item.push_back(Value(static_cast<long long>(toDesign(marker.box.left))));
      item.push_back(Value(static_cast<long long>(toDesign(top))));
      item.push_back(
          Value(static_cast<long long>(toDesign(marker.box.width()))));
      item.push_back(
          Value(static_cast<long long>(toDesign(marker.box.height()))));
      item.push_back(Value(marker.checked ? 1LL : 0LL));
      out.push_back(Value::list(std::move(item)));
    }
    return Value::list(std::move(out));
  }

  Value layoutLinesValue() const {
    ensureLayout();
    Value::List out;
    for (const Line& line : lines) {
      Value::List item;
      item.push_back(Value(line.text));
      item.push_back(Value(static_cast<long long>(toDesign(line.x))));
      item.push_back(Value(static_cast<long long>(toDesign(line.width))));
      item.push_back(Value(static_cast<long long>(toDesign(line.y - scrollPx))));
      item.push_back(Value(static_cast<long long>(toDesign(line.height))));
      item.push_back(Value(line.justified));
      out.push_back(Value::list(std::move(item)));
    }
    return Value::list(std::move(out));
  }

  // 块内沿用文档的行、选区和命中坐标。只排版一次，再按实际行宽收紧外框。
  int layoutCustomBlock(const CustomFormat& rule,
                        const std::vector<std::string>& content,
                        int sourceLine, int x, int top, int maxW,
                        int bodyFont, int bodyH,
                        const std::string* document = nullptr) const {
    const int padX = px(rule.padX);
    const int padY = px(rule.padY);
    const int limit = std::max(1, maxW * rule.maxWidthPercent / 100);
    const int innerX = x + padX;
    const int innerW = std::max(px(20), limit - 2 * padX);
    const auto firstLine = lines.size();
    const auto firstTable = tables.size();
    const auto firstMarker = taskMarkers.size();
    const auto background = blocks.size();
    // 外框要先于内部的代码块、引用和表格绘制。
    const bool framed = rule.bg != kNoColor || rule.borderColor != kNoColor;
    if (framed) blocks.emplace_back();
    const auto firstBlock = blocks.size();
    int y = top + padY;
    if (rule.blockMarkdown) {
      std::string fragment;
      for (std::size_t k = 0; k < content.size(); ++k) {
        if (k) fragment.push_back('\n');
        fragment += content[k];
      }
      // 引用定义只在所在的子文档生效，图片缓存仍由整个预览复用。
      auto references = std::move(inlineContext.references);
      y = layoutDocument(document ? *document : fragment, innerX, y, innerW, sourceLine, false);
      inlineContext.references = std::move(references);
    } else {
      const int bFont = rule.fontSize > 0
                            ? std::max(1, px(rule.fontSize))
                            : bodyFont;
      int bLine = bodyH;
      if (rule.fontSize > 0 && owner->lineHeight <= 0) {
        bLine = std::max(1, static_cast<int>(bFont * 1.5f + 0.5f));
      }
      const Color bColor = rule.hasColor ? rule.color : style.body;
      const bool bBold = rule.hasBold ? rule.bold : false;
      const bool bItalic = rule.hasItalic ? rule.italic : false;
      const std::string bFamily =
          rule.hasFamily ? rule.family : style.fontFamily;
      // 最后一行若只有一个链接，可独立排在右侧。正文按剩余宽度正常换行，
      // 按钮沿用链接的选择、命中和回调，不占用额外子窗口。
      std::size_t count = content.size();
      Line action;
      int textWidth = innerW;
      if (rule.trailingLink && count >= 2) {
        auto link = parseInline(inlineContext, content.back(), bColor, false,
                                style, false, bFamily);
        if (link.spans.size() == 1 && !link.spans[0].url.empty()) {
          link.spans[0].color = bColor;
          action = buildLine(link, 0, link.text.size(), 0, 0, bFont,
                             std::max(bLine, bFont + px(14)), bColor, false,
                             false, bFamily);
          action.linkPadX = px(12);
          textWidth -= action.width + 2 * action.linkPadX + px(12);
          --count;
        }
      }
      const bool stacked = textWidth < px(48);
      if (stacked) textWidth = innerW;
      for (std::size_t i = 0; i < count; ++i) {
        const auto& cl = content[i];
        StyledText styled;
        if (rule.markdown) {
          styled = parseInline(inlineContext, cl, bColor, bBold, style,
                               bItalic, bFamily);
        } else {
          styled.text = cl;
          Span sp;
          sp.start = 0;
          sp.end = cl.size();
          sp.color = bColor;
          sp.bold = bBold;
          sp.italic = bItalic;
          sp.family = bFamily;
          styled.spans.push_back(sp);
          applyInlineFormats(styled, style);
        }
        if (rule.singleLine) {
          // 单行块按原生宽度裁剪并补省略号，避免窗口变化时重建整篇文档。
          const StyledText fitted = clipSingleLine(
              styled, innerW, bFont, bColor, bBold, bItalic, bFamily);
          emitLine(fitted, 0, fitted.text.size(), innerX, y, bFont, bLine,
                   innerW, bColor, bBold, bItalic, bFamily);
          y += lines.back().height;
        } else {
          y = addRuns(styled, innerX, y, textWidth, innerX, textWidth, bFont, bLine,
                      bColor, bBold, rule.markdown, bItalic, bFamily);
        }
      }
      if (action.linkPadX) {
        const int startY = stacked ? y + px(6) : top + padY;
        const int rowHeight = std::max(y - startY, action.height);
        if (!stacked && y - startY < rowHeight) {
          const int shift = (rowHeight - (y - startY)) / 2;
          for (auto k = firstLine; k < lines.size(); ++k) lines[k].y += shift;
        }
        action.x = innerX + std::max(action.linkPadX,
                                    innerW - action.width - action.linkPadX);
        action.y = startY + (rowHeight - action.height) / 2;
        Block frame;
        frame.rect = linkBox(action, action.spans.front());
        frame.radius = px(10);
        // trailing_link 的默认形态是右侧操作文本，不应凭空套一圈边框。
        // 只有调用方明确提供 border_color 时才绘制按钮边框，避免聊天区
        // 的折叠尖括号变成一列圆形胶囊。
        frame.stroke = rule.hasBorderColor ? rule.borderColor : kNoColor;
        blocks.push_back(frame);
        lines.push_back(std::move(action));
        y = startY + rowHeight;
      }
    }
    y += padY;
    int width = limit;
    // 表格已按可用宽度分配列宽，保留网格和单元格的相对位置。
    if (rule.fitWidth && firstTable == tables.size() && firstLine < lines.size()) {
      int needed = px(20);
      for (auto k = firstLine; k < lines.size(); ++k) {
        const Line& line = lines[k];
        // 代码等有内缩的行，右侧也要留同样的空间。
        needed = std::max(needed, 2 * (line.x - innerX) + line.width + px(2));
      }
      width = std::min(limit, needed + 2 * padX);
    }
    const int dx = rule.alignRight ? maxW - width : 0;
    if (dx || width < limit) {
      auto shift = [dx](Rect& rect) {
        rect.left += dx;
        rect.right += dx;
      };
      for (auto k = firstLine; k < lines.size(); ++k) lines[k].x += dx;
      for (auto k = firstMarker; k < taskMarkers.size(); ++k) shift(taskMarkers[k].box);
      for (auto k = firstTable; k < tables.size(); ++k) shift(tables[k].rect);
      for (auto k = firstBlock; k < blocks.size(); ++k) {
        Rect& rect = blocks[k].rect;
        if (rect.left == innerX && rect.width() == innerW) {
          rect.right -= limit - width;
        }
        shift(rect);
      }
    }
    if (framed) {
      Block& block = blocks[background];
      block.rect = Rect{x + dx, top, x + dx + width, y};
      block.radius = px(rule.borderRadius);
      block.strokeWidth = rule.borderWidth;
      block.fill = rule.bg;
      block.stroke = rule.borderColor;
    }
    return y + px(rule.marginBottom);
  }

  void layoutAt(int widthPx) const {
    layoutWidthPx = widthPx;
    layoutFontPx = baseFontPx();
    layoutLinePx = bodyLinePx();
    layoutPadX = px(horizontalPadding());
    layoutPadY = px(owner->padY);
    lines.clear();
    blocks.clear();
    tables.clear();
    taskMarkers.clear();
    headings.clear();
    plainText.clear();
    contentHeightPx = 0;

    const int maxW = std::max(40, widthPx - 2 * layoutPadX);
    int y = layoutPadY;
    if (formatted.empty()) {
      y = layoutDocument(normalizeNewlines(owner->text), layoutPadX, y, maxW, 0, true);
    } else {
      int sourceLine = 0;
      const int font = style.bodyFontSize > 0 ? std::max(1, px(style.bodyFontSize))
                                              : layoutFontPx;
      const int height = font != layoutFontPx && owner->lineHeight <= 0
          ? std::max(1, static_cast<int>(font * 1.5f + 0.5f)) : layoutLinePx;
      for (const auto& item : formatted) {
        const auto& rule = item.first;
        if (y > layoutPadY) y += px(rule.marginTop);
        // Markdown 子文档直接交给原解析器，避免先拆行再拼回去。
        if (rule.blockMarkdown) {
          y = layoutCustomBlock(rule, {}, sourceLine, layoutPadX, y, maxW,
                                font, height, &item.second);
        } else {
          y = layoutCustomBlock(rule, splitLines(item.second), sourceLine,
                                layoutPadX, y, maxW, font, height);
        }
        sourceLine += 1 + static_cast<int>(std::count(item.second.begin(), item.second.end(), '\n'));
      }
    }
    contentHeightPx = y + layoutPadY;
    std::size_t pos = 0;
    for (std::size_t k = 0; k < lines.size(); ++k) {
      lines[k].docStart = pos;
      plainText += lines[k].text;
      pos += lines[k].text.size();
      if (k + 1 < lines.size()) {
        plainText.push_back('\n');
        ++pos;
      }
    }
    layoutDirty = false;
  }

  int layoutDocument(const std::string& document, int x, int y, int maxW,
                     int sourceOffset, bool allowCustomBlocks) const {
    const int baseFont = layoutFontPx;
    const int bodyFont =
        style.bodyFontSize > 0 ? std::max(1, px(style.bodyFontSize))
                               : baseFont;
    int bodyH = layoutLinePx;
    if (bodyFont != baseFont && owner->lineHeight <= 0) {
      bodyH = std::max(1, static_cast<int>(bodyFont * 1.5f + 0.5f));
    }
    const int codeFont = std::max(1, px(style.codeFontSize));
    const int codeH = std::max(1, px(style.codeLineHeight));
    const int startY = y;
    bool prevBlank = true;
    // 连续正文先合成段落，遇到空行、显式换行或其他块时再统一排版。
    std::string paragraph;
    int paragraphStart = 0;
    auto flushParagraph = [&]() {
      if (paragraph.empty()) return;
      const int pTop = y;
      StyledText styled = parseInline(inlineContext, paragraph, style.body,
                                      style.bodyBold, style, style.bodyItalic,
                                      style.fontFamily);
      int lineHeight = bodyH;
      if (styled.spans.size() == 1 && styled.spans.front().image) {
        // 单独成段的图片保留原始比例，只在超出内容区时缩小。
        Span& image = styled.spans.front();
        if (!image.imageWidth && !image.imageHeight) {
          const Size size = image.image->intrinsicSize();
          image.imageWidth = std::max(1, size.width);
          image.imageHeight = std::max(1, size.height);
        }
        lineHeight = 1;
      }
      y = addRuns(styled, x, y, maxW, x, maxW, bodyFont, lineHeight,
                  style.body, style.bodyBold, true, style.bodyItalic,
                  style.fontFamily);
      if (style.bodyBg != kNoColor || style.bodyBorder != kNoColor) {
        Block block;
        block.rect = Rect{x, pTop, x + maxW, y};
        block.radius = px(style.bodyRadius);
        block.strokeWidth = style.bodyBorderWidth;
        block.fill = style.bodyBg;
        block.stroke = style.bodyBorder;
        blocks.push_back(block);
      }
      prevBlank = false;
      paragraph.clear();
    };

    // 直接在同一份正文上按行起点匹配，避免每行都复制后面的整段文本。
    std::vector<std::size_t> starts;
    const auto src = splitLines(document, &starts);
    const auto definitions = collectReferences(src, inlineContext);
    const int n = static_cast<int>(src.size());
    int i = 0;
    while (i < n) {
      if (definitions[i]) {
        flushParagraph();
        ++i;
        continue;
      }
      const std::string& raw = src[static_cast<std::size_t>(i)];
      const std::string stripped = trim(raw);
      if (stripped.empty()) {
        flushParagraph();
        if (!prevBlank && y > startY) y += px(style.paragraphGap);
        prevBlank = true;
        ++i;
        continue;
      }

      // 自定义块级格式：正则定义的全新语法，优先于标准 Markdown 结构。
      bool customBlockHandled = false;
      for (const CustomFormat& rule : style.customFormats) {
        if (!allowCustomBlocks) break;
        if (!rule.isBlock) continue;
        std::size_t ms = 0;
        std::size_t me = 0;
        std::vector<std::pair<int, int>> groups;
        const bool multiline = !rule.lineOnly && !rule.hasEndRegex;
        const auto& input = multiline ? document : raw;
        const auto scope = multiline ? MiniRegex::Scope::Block
                                     : MiniRegex::Scope::Text;
        if (!rule.regex.findGroups(input, multiline ? starts[i] : 0, &ms, &me,
                                   &groups, scope)) {
          continue;
        }
        int contentLine = i;
        std::vector<std::string> contentLines;
        int nextI = i + 1;
        while (multiline && nextI < n && starts[nextI] < me) ++nextI;
        if (rule.hasEndRegex) {
          int endLine = -1;
          for (int k = i + 1; k < n; ++k) {
            std::size_t es = 0;
            std::size_t ee = 0;
            if (rule.endRegex.find(src[static_cast<std::size_t>(k)], 0, &es,
                                   &ee)) {
              endLine = k;
              break;
            }
          }
          if (endLine < 0) continue;  // 未闭合时交回标准解析
          if (rule.group > 0 && rule.group < static_cast<int>(groups.size())) {
            const int ga = groups[static_cast<std::size_t>(rule.group)].first;
            const int gb = groups[static_cast<std::size_t>(rule.group)].second;
            if (ga >= 0 && gb > ga) {
              contentLines.push_back(raw.substr(
                  static_cast<std::size_t>(ga),
                  static_cast<std::size_t>(gb - ga)));
            }
          }
          if (contentLines.empty()) ++contentLine;
          for (int k = i + 1; k < endLine; ++k) {
            contentLines.push_back(src[static_cast<std::size_t>(k)]);
          }
          nextI = endLine + 1;
        } else if (rule.group > 0 &&
                   rule.group < static_cast<int>(groups.size())) {
          const int ga = groups[static_cast<std::size_t>(rule.group)].first;
          const int gb = groups[static_cast<std::size_t>(rule.group)].second;
          if (ga >= 0 && gb >= ga) {
            while (multiline && contentLine + 1 < nextI &&
                   starts[contentLine + 1] <= static_cast<std::size_t>(ga)) {
              ++contentLine;
            }
            contentLines = splitLines(input.substr(
                static_cast<std::size_t>(ga),
                static_cast<std::size_t>(gb - ga)));
          }
        } else {
          contentLines.assign(src.begin() + i, src.begin() + nextI);
        }
        if (contentLines.empty()) contentLines.push_back(std::string());

        flushParagraph();
        if (y > startY) y += px(rule.marginTop);
        y = layoutCustomBlock(rule, contentLines, sourceOffset + contentLine,
                              x, y, maxW, bodyFont, bodyH);
        prevBlank = true;
        i = nextI;
        customBlockHandled = true;
        break;
      }
      if (customBlockHandled) continue;

      char fch = '`';
      int fcount = 0;
      std::string finfo;
      const bool indented = prevBlank && paragraph.empty() && codeIndent(raw);
      if (indented || parseFence(raw, &fch, &fcount, &finfo)) {
        flushParagraph();
        std::vector<std::string> codeLines;
        int j = indented ? i : i + 1;
        while (j < n) {
          const std::string& line = src[static_cast<std::size_t>(j)];
          const std::size_t skip = indented ? codeIndent(line) : 0;
          if (indented && !skip && !trim(line).empty()) break;
          if (!indented && isFenceClose(line, fch, fcount)) {
            ++j;
            break;
          }
          std::string replaced;
          replaced.reserve(line.size());
          // 与 CodeEditor 一致，Tab 补到下个制表位，UTF-8 码点只算一列。
          std::size_t column = 0;
          for (std::size_t p = skip; p < line.size(); ++p) {
            const unsigned char c = static_cast<unsigned char>(line[p]);
            if (c == '\t') {
              const std::size_t spaces = 4 - column % 4;
              replaced.append(spaces, ' ');
              column += spaces;
            } else {
              replaced.push_back(static_cast<char>(c));
              if ((c & 0xC0) != 0x80) ++column;
            }
          }
          codeLines.push_back(std::move(replaced));
          ++j;
        }
        while (indented && !codeLines.empty() && trim(codeLines.back()).empty()) {
          codeLines.pop_back();
        }
        if (y > startY) y += px(style.codeOuterGap);
        const int cardTop = y;
        const int innerX = x + px(style.codePadX);
        const int innerW = maxW - px(style.codePadX * 2);
        y += px(style.codeGap);

        // 复用 CodeEditor 的语法高亮：把整段代码交给它分词，再把带颜色的
        // 片段按行切回 MarkdownPreview 的等宽文本行。结果按文本和语言缓存，
        // 尺寸变化重排时不再重复构造高亮器状态与颜色值。
        const std::vector<CodeSpan>* codeSpans = nullptr;
        if (style.codeHighlight && !codeLines.empty() && highlighter) {
          std::string joined;
          for (std::size_t k = 0; k < codeLines.size(); ++k) {
            if (k > 0) joined.push_back('\n');
            joined += codeLines[k];
          }
          std::string lang = finfo;
          const std::size_t space = lang.find_first_of(" \t");
          if (space != std::string::npos) lang = lang.substr(0, space);
          if (lang.empty()) lang = "plaintext";
          std::string key = lang;
          key.push_back('\0');
          key += joined;
          auto found = codeSpanCache.find(key);
          if (found == codeSpanCache.end()) {
            highlighter->setProperty("language", Value(lang));
            highlighter->setProperty("highlight_colors", owner->highlightColors);
            highlighter->setProperty("text", Value(joined));
            const Value colored = highlighter->highlightColoredSpans();
            std::vector<CodeSpan> parsed;
            if (colored.isSequence()) {
              for (const Value& item : colored.asList()) {
                if (!item.isSequence()) continue;
                const Value::List& parts = item.asList();
                if (parts.size() < 4) continue;
                const long long a = parts[0].toInt();
                const long long b = parts[1].toInt();
                if (a < 0 || b <= a) continue;
                Color ink = colorFromValue(parts[3]);
                if (ink == kNoColor) continue;
                CodeSpan span;
                span.start = static_cast<std::size_t>(a);
                span.end = static_cast<std::size_t>(b);
                span.color = ink;
                parsed.push_back(span);
              }
            }
            if (codeSpanCache.size() >= 1024) codeSpanCache.clear();
            found = codeSpanCache.emplace(std::move(key), std::move(parsed)).first;
          }
          codeSpans = &found->second;
        }

        if (codeLines.empty()) codeLines.emplace_back();
        std::size_t lineStart = 0;
        std::size_t tokenCursor = 0;
        for (std::string& codeLine : codeLines) {
          StyledText styled;
          styled.text = std::move(codeLine);
          const std::size_t lineEnd = lineStart + styled.text.size();
          std::size_t at = lineStart;
          auto appendTo = [&](std::size_t end, Color ink) {
            if (end <= at) return;
            Span span;
            span.start = at - lineStart;
            span.end = end - lineStart;
            span.color = ink;
            span.mono = style.codeMono;
            span.bold = style.codeBold;
            span.italic = style.codeItalic;
            span.family = style.codeFamily;
            styled.spans.push_back(std::move(span));
            at = end;
          };
          while (codeSpans != nullptr && tokenCursor < codeSpans->size() &&
                 (*codeSpans)[tokenCursor].start < lineEnd) {
            const CodeSpan& token = (*codeSpans)[tokenCursor];
            appendTo(token.start, style.codeText);
            appendTo(std::min(token.end, lineEnd), token.color);
            if (token.end > lineEnd) break;
            ++tokenCursor;
          }
          appendTo(lineEnd, style.codeText);
          y = addCodeLine(styled, innerX, y, innerW, codeFont, codeH);
          lineStart = lineEnd + 1;
        }
        y += px(style.codeGap);
        Block block;
        block.rect = Rect{x, cardTop, x + maxW, y};
        block.radius = px(style.codeRadius);
        block.strokeWidth = style.codeBorderWidth;
        block.fill = style.codeBg;
        block.stroke = style.codeBorder;
        blocks.push_back(block);
        y += px(style.codeGap);
        prevBlank = true;
        i = j;
        continue;
      }

      int level = 0;
      int headingLine = sourceOffset + i;
      std::string htext;
      // 上一段紧接一整行 = 或 - 时是 Setext 标题，独立的 --- 仍是分隔线。
      if (!paragraph.empty() && !codeIndent(raw) &&
          (stripped.front() == '=' || stripped.front() == '-') &&
          stripped.find_first_not_of(stripped.front()) == std::string::npos) {
        level = stripped.front() == '=' ? 1 : 2;
        headingLine = sourceOffset + paragraphStart;
        htext.swap(paragraph);
      }
      if (level > 0 || parseHeading(raw, &level, &htext)) {
        flushParagraph();
        if (y > startY) y += px(style.headingTopGap);
        if (!htext.empty()) {
          const int hFont = headingSizePx(level, baseFont);
          const int hLine = hFont + px(style.headingLineExtra);
          const std::string hFamily = !style.headingFamily.empty()
                                          ? style.headingFamily
                                          : style.fontFamily;
          const int hTop = y;
          // 只记录实际渲染的标题。文首已由 (0, 0) 表示，首行标题保留顶部留白。
          if (headingLine > 0 && hTop > 0 &&
              (headings.empty() || hTop > headings.back().top)) {
            headings.push_back({headingLine, hTop});
          }
          StyledText styled = parseInline(
              inlineContext, htext, style.headingColor, style.headingBold, style,
              style.headingItalic, hFamily);
          y = addRuns(styled, x, y, maxW, x, maxW, hFont, hLine,
                      style.headingColor, style.headingBold, false,
                      style.headingItalic, hFamily);
          if (style.headingBg != kNoColor ||
              style.headingBorder != kNoColor) {
            Block block;
            block.rect = Rect{x, hTop, x + maxW, y};
            block.radius = px(style.headingRadius);
            block.strokeWidth = style.headingBorderWidth;
            block.fill = style.headingBg;
            block.stroke = style.headingBorder;
            blocks.push_back(block);
          }
          y += px(style.headingBottomGap);
        }
        prevBlank = false;
        ++i;
        continue;
      }

      if (i + 1 < n && stripped.find('|') != std::string::npos &&
          isTableSep(src[static_cast<std::size_t>(i + 1)])) {
        flushParagraph();
        if (y > startY) y += px(style.tableTopGap);

        // 收集表格：第一行表头、第二行分隔符（决定列对齐）、其余为数据行。
        std::vector<std::vector<std::string>> rawRows;
        rawRows.push_back(tableCells(src[static_cast<std::size_t>(i)]));
        const std::vector<std::string> sepCells =
            tableCells(src[static_cast<std::size_t>(i + 1)]);
        int colCount = static_cast<int>(rawRows[0].size());
        if (static_cast<int>(sepCells.size()) > colCount) {
          colCount = static_cast<int>(sepCells.size());
        }
        int j = i + 2;
        while (j < n) {
          const std::string row = trim(src[static_cast<std::size_t>(j)]);
          if (row.empty() || row.find('|') == std::string::npos) break;
          if (isTableSep(src[static_cast<std::size_t>(j)])) {
            ++j;
            continue;
          }
          const std::vector<std::string> cells =
              tableCells(src[static_cast<std::size_t>(j)]);
          if (static_cast<int>(cells.size()) > colCount) {
            colCount = static_cast<int>(cells.size());
          }
          rawRows.push_back(cells);
          ++j;
        }
        if (colCount < 1) colCount = 1;

        std::vector<int> aligns(static_cast<std::size_t>(colCount), 0);
        for (int c = 0; c < colCount && c < static_cast<int>(sepCells.size());
             ++c) {
          const std::string cell = trim(sepCells[static_cast<std::size_t>(c)]);
          if (cell.empty()) continue;
          const bool leftColon = cell.front() == ':';
          const bool rightColon = cell.back() == ':';
          if (leftColon && rightColon) aligns[static_cast<std::size_t>(c)] = 1;
          else if (rightColon) aligns[static_cast<std::size_t>(c)] = 2;
        }

        // 解析每格行内样式（表头与表体各自支持自定义颜色/粗斜体/字体）。
        const std::string tableFamily = !style.tableFamily.empty()
                                            ? style.tableFamily
                                            : style.fontFamily;
        const std::string headerFamily = !style.tableHeaderFamily.empty()
                                             ? style.tableHeaderFamily
                                             : tableFamily;
        std::vector<std::vector<StyledText>> cells(
            rawRows.size(),
            std::vector<StyledText>(static_cast<std::size_t>(colCount)));
        for (std::size_t r = 0; r < rawRows.size(); ++r) {
          const bool header = r == 0;
          const Color baseColor =
              header ? style.tableHeaderColor : style.body;
          const bool baseBold =
              header ? style.tableHeaderBold : style.tableBold;
          const bool baseItalic =
              header ? style.tableHeaderItalic : style.tableItalic;
          const std::string& baseFamily = header ? headerFamily : tableFamily;
          for (int c = 0; c < colCount; ++c) {
            const std::string rawCell =
                c < static_cast<int>(rawRows[r].size())
                    ? rawRows[r][static_cast<std::size_t>(c)]
                    : std::string();
            StyledText& cell = cells[r][static_cast<std::size_t>(c)];
            cell = parseInline(inlineContext, rawCell, baseColor, baseBold,
                               style, baseItalic, baseFamily);
            // 表格单元格使用固定行高，图片沿用行内图标尺寸以免覆盖相邻单元格。
            for (Span& span : cell.spans) {
              if (span.image) span.imageWidth = span.imageHeight = span.imageMarginY = 0;
            }
          }
        }

        const int cellPadX = px(style.tableCellPadX);
        const int cellPadY = px(style.tableCellPadY);
        const int tableX = x + px(style.tablePadX);
        const int tableW = std::max(px(80), maxW - px(style.tablePadX * 2));
        const int minColW = std::min(px(40), tableW / colCount);

        std::vector<int> colW(static_cast<std::size_t>(colCount), 0);
        for (std::size_t r = 0; r < cells.size(); ++r) {
          const bool header = r == 0;
          const bool baseBold =
              header ? style.tableHeaderBold : style.tableBold;
          for (int c = 0; c < colCount; ++c) {
            const StyledText& cell = cells[r][static_cast<std::size_t>(c)];
            int w = measureStyled(cell, bodyFont, baseBold) + cellPadX * 2;
            if (w < minColW) w = minColW;
            if (w > colW[static_cast<std::size_t>(c)]) {
              colW[static_cast<std::size_t>(c)] = w;
            }
          }
        }
        int totalW = 0;
        for (int w : colW) totalW += w;
        if (totalW > tableW && totalW > 0) {
          const double factor = static_cast<double>(tableW) / totalW;
          totalW = 0;
          for (int c = 0; c < colCount; ++c) {
            int w = static_cast<int>(colW[static_cast<std::size_t>(c)] * factor);
            if (w < minColW) w = minColW;
            colW[static_cast<std::size_t>(c)] = w;
            totalW += w;
          }
          // 取整/最小宽度可能让总和略超，从最宽的列逐步收回到刚好放下。
          while (totalW > tableW) {
            int widest = -1;
            int widestW = minColW;
            for (int c = 0; c < colCount; ++c) {
              if (colW[static_cast<std::size_t>(c)] > widestW) {
                widestW = colW[static_cast<std::size_t>(c)];
                widest = c;
              }
            }
            if (widest < 0) break;
            --colW[static_cast<std::size_t>(widest)];
            --totalW;
          }
        } else if (totalW < tableW) {
          const int extra = tableW - totalW;
          const int share = extra / colCount;
          for (int c = 0; c < colCount; ++c) {
            colW[static_cast<std::size_t>(c)] += share;
          }
        }
        totalW = 0;
        for (int w : colW) totalW += w;
        if (totalW < tableW && colCount > 0) {
          colW[static_cast<std::size_t>(colCount - 1)] += tableW - totalW;
        }
        std::vector<int> colX(static_cast<std::size_t>(colCount), 0);
        int accX = 0;
        for (int c = 0; c < colCount; ++c) {
          colX[static_cast<std::size_t>(c)] = accX;
          accX += colW[static_cast<std::size_t>(c)];
        }

        const int tableTop = y;
        struct RowGeom {
          int top = 0;
          int height = 0;
        };
        std::vector<RowGeom> rowGeom;
        int rowY = tableTop;
        for (std::size_t r = 0; r < cells.size(); ++r) {
          const bool header = r == 0;
          const Color baseColor =
              header ? style.tableHeaderColor : style.body;
          const bool baseBold =
              header ? style.tableHeaderBold : style.tableBold;
          const bool baseItalic =
              header ? style.tableHeaderItalic : style.tableItalic;
          const std::string& baseFamily = header ? headerFamily : tableFamily;
          std::vector<std::vector<StyledText>> wrapped(
              static_cast<std::size_t>(colCount));
          int maxLines = 1;
          for (int c = 0; c < colCount; ++c) {
            int innerW = colW[static_cast<std::size_t>(c)] - cellPadX * 2;
            if (innerW < px(12)) innerW = px(12);
            wrapped[static_cast<std::size_t>(c)] = wrapStyled(
                cells[r][static_cast<std::size_t>(c)], innerW, bodyFont,
                baseColor, baseBold);
            if (static_cast<int>(wrapped[static_cast<std::size_t>(c)].size()) >
                maxLines) {
              maxLines =
                  static_cast<int>(wrapped[static_cast<std::size_t>(c)].size());
            }
          }
          const int rowH = maxLines * bodyH + cellPadY * 2;
          for (int c = 0; c < colCount; ++c) {
            const int innerW = colW[static_cast<std::size_t>(c)] - cellPadX * 2;
            const int cellLeft = tableX + colX[static_cast<std::size_t>(c)] +
                                 cellPadX;
            const std::vector<StyledText>& cellLines =
                wrapped[static_cast<std::size_t>(c)];
            for (std::size_t li = 0; li < cellLines.size(); ++li) {
              const StyledText& lineText = cellLines[li];
              const int lineW = measureStyled(lineText, bodyFont, baseBold);
              int offsetX = 0;
              if (aligns[static_cast<std::size_t>(c)] == 1) {
                offsetX = (innerW - lineW) / 2;
              } else if (aligns[static_cast<std::size_t>(c)] == 2) {
                offsetX = innerW - lineW;
              }
              if (offsetX < 0) offsetX = 0;
              emitLine(lineText, 0, lineText.text.size(), cellLeft + offsetX,
                       rowY + cellPadY + static_cast<int>(li) * bodyH,
                       bodyFont, bodyH, innerW, baseColor, baseBold,
                       baseItalic, baseFamily);
            }
          }
          RowGeom geom;
          geom.top = rowY;
          geom.height = rowH;
          rowGeom.push_back(geom);
          rowY += rowH;
        }
        const int tableBottom = rowY;
        const int border = std::max(1, px(style.tableBorderWidth));

        // 完整表格底色与网格：表头底色、外框、行分隔线、列分隔线。
        if (style.tableBg != kNoColor) {
          Block tableBg;
          tableBg.rect = Rect{tableX, tableTop, tableX + tableW, tableBottom};
          tableBg.radius = px(style.tableRadius);
          tableBg.fill = style.tableBg;
          blocks.push_back(tableBg);
        }
        Block headerBg;
        headerBg.rect = Rect{tableX, tableTop, tableX + tableW,
                             rowGeom[0].top + rowGeom[0].height};
        headerBg.radius = px(style.tableRadius);
        headerBg.fill = style.tableHeaderBg;
        blocks.push_back(headerBg);
        auto addRect = [&](int left, int top, int right, int bottom,
                           Color fill) {
          Block b;
          b.rect = Rect{left, top, right, bottom};
          b.fill = fill;
          blocks.push_back(b);
        };
        addRect(tableX, tableTop, tableX + tableW, tableTop + border,
                style.tableSep);
        addRect(tableX, tableBottom - border, tableX + tableW, tableBottom,
                style.tableSep);
        addRect(tableX, tableTop, tableX + border, tableBottom, style.tableSep);
        addRect(tableX + tableW - border, tableTop, tableX + tableW,
                tableBottom, style.tableSep);
        for (std::size_t r = 1; r < rowGeom.size(); ++r) {
          addRect(tableX, rowGeom[r].top, tableX + tableW,
                  rowGeom[r].top + border, style.tableSep);
        }
        for (int c = 1; c < colCount; ++c) {
          const int lineX = tableX + colX[static_cast<std::size_t>(c)];
          addRect(lineX, tableTop, lineX + border, tableBottom,
                  style.tableSep);
        }

        TableBox box;
        box.rect = Rect{tableX, tableTop, tableX + tableW, tableBottom};
        box.rows = static_cast<int>(cells.size());
        box.cols = colCount;
        tables.push_back(box);

        y = tableBottom + px(style.tableBottomGap);
        prevBlank = true;
        i = j;
        continue;
      }

      if (isQuote(raw)) {
        flushParagraph();
        if (y > startY && !prevBlank) y += px(style.quoteTopGap);
        const int qTop = y;
        const std::size_t firstBar = blocks.size();
        const int quoteIndent = px(style.quoteIndent);
        const std::string quoteFamily = !style.quoteFamily.empty()
                                            ? style.quoteFamily
                                            : style.fontFamily;
        int j = i;
        while (j < n && isQuote(src[static_cast<std::size_t>(j)])) {
          int depth = 0;
          const std::string inner = stripQuote(src[j], &depth);
          const int indent = std::min(maxW - px(20), quoteIndent * depth);
          const int lineTop = y;
          y = addInline(inner, x + indent, y, maxW - indent,
                        bodyFont, bodyH, style.quoteText, style.quoteBold,
                        style.quoteItalic, quoteFamily);
          for (int dx = quoteIndent; dx > 0 && dx < indent; dx += quoteIndent) {
            Block bar;
            bar.rect = Rect{x + dx, lineTop,
                            x + dx + std::max(1, px(style.quoteBarWidth)), y};
            bar.fill = style.quoteBar;
            blocks.push_back(bar);
          }
          ++j;
        }
        if (style.quoteBg != kNoColor) {
          Block bg;
          bg.rect = Rect{x, qTop, x + maxW, y};
          bg.radius = px(style.quoteRadius);
          bg.fill = style.quoteBg;
          blocks.insert(blocks.begin() + firstBar, bg);
        }
        Block block;
        block.rect =
            Rect{x, qTop, x + std::max(1, px(style.quoteBarWidth)), y};
        block.radius = px(1);
        block.fill = style.quoteBar;
        blocks.push_back(block);
        y += px(style.quoteBottomGap);
        prevBlank = true;
        i = j;
        continue;
      }

      if (isRule(raw)) {
        flushParagraph();
        if (y > startY) y += px(style.ruleTopGap);
        Block block;
        block.rect = Rect{x, y, x + maxW, y + std::max(1, px(1))};
        block.fill = style.rule;
        blocks.push_back(block);
        y += px(style.ruleBottomGap);
        prevBlank = true;
        ++i;
        continue;
      }

      int depth = 0;
      std::string marker;
      std::string body;
      if (parseListItem(raw, &depth, &marker, &body)) {
        flushParagraph();
        // 合并缩进的列表续行，避免续行被当成普通段落对齐到列表符号上。
        int nextLine = i + 1;
        std::string itemBody = body;
        while (nextLine < n) {
          const std::string& follow = src[static_cast<std::size_t>(nextLine)];
          const std::string followTrim = trim(follow);
          if (followTrim.empty()) break;
          if (follow[0] != ' ' && follow[0] != '\t') break;
          int followDepth = 0;
          std::string followMarker;
          std::string followBody;
          if (parseListItem(follow, &followDepth, &followMarker, &followBody)) break;
          if (isRule(follow) || isQuote(follow) || isTableSep(follow) ||
              startsAt(followTrim, "```", 0) || followTrim[0] == '#') {
            break;
          }
          if (!itemBody.empty()) {
            const int left = utf8Decode(
                itemBody, utf8Prev(itemBody, itemBody.size()), nullptr);
            const int right = utf8Decode(followTrim, 0, nullptr);
            if (!isCjkCp(left) || !isCjkCp(right)) itemBody.push_back(' ');
          }
          itemBody += followTrim;
          ++nextLine;
        }
        const int listX =
            x + px(style.listIndent) + depth * px(style.listDepthIndent);
        const bool taskUnchecked = marker == "[ ]";
        const bool taskChecked = marker == "[x]";
        const bool isTask = taskUnchecked || taskChecked;
        int textX = listX;
        StyledText styled;
        int firstW = maxW - (listX - x);
        int contW = firstW;
        if (isTask) {
          const int boxSize = std::max(
              px(10), static_cast<int>(bodyFont * 0.92f + 0.5f));
          const int boxGap = px(6);
          textX = listX + boxSize + boxGap;
          if (textX > x + maxW - px(40)) textX = x + maxW - px(40);
          TaskMarker tm;
          const int boxTop = y + (bodyH - boxSize) / 2;
          tm.box = Rect{listX, boxTop, listX + boxSize, boxTop + boxSize};
          tm.checked = taskChecked;
          taskMarkers.push_back(tm);
          styled = parseInline(inlineContext, itemBody, style.body, style.bodyBold, style, style.bodyItalic, style.fontFamily);
          firstW = maxW - (textX - x);
          contW = firstW;
        } else {
          const std::string prefix = marker + " ";
          const int prefixW =
              advanceCached(prefix, bodyFont, style.listMarkerBold, false,
                            style.listMarkerItalic, style.listMarkerFamily);
          textX = listX + prefixW;
          if (textX > x + maxW - px(40)) textX = x + maxW - px(40);
          const StyledText parsed = parseInline(
              inlineContext, itemBody, style.body, style.bodyBold, style, style.bodyItalic,
              style.fontFamily);
          styled.text = prefix + parsed.text;
          Span prefixSpan;
          prefixSpan.start = 0;
          prefixSpan.end = prefix.size();
          prefixSpan.color = style.listMarkerColor;
          prefixSpan.bold = style.listMarkerBold;
          prefixSpan.italic = style.listMarkerItalic;
          prefixSpan.family = style.listMarkerFamily;
          styled.spans.push_back(prefixSpan);
          for (const Span& span : parsed.spans) {
            Span copy = span;
            copy.start += prefix.size();
            copy.end += prefix.size();
            styled.spans.push_back(copy);
          }
          contW = maxW - (textX - x);
        }
        const std::size_t firstLine = lines.size();
        y = addRuns(styled, isTask ? textX : listX, y, firstW, textX, contW,
                    bodyFont, bodyH, style.body, style.bodyBold, true,
                    style.bodyItalic, style.fontFamily);
        if (!isTask && lines.size() > firstLine) {
          lines[firstLine].selectableStart = (marker + " ").size();
        }
        y += px(style.listGap);
        prevBlank = false;
        i = nextLine;
        continue;
      }

      if (!paragraph.empty()) {
        const std::string& previous = src[static_cast<std::size_t>(i - 1)];
        std::size_t slash = previous.size();
        while (slash && previous[slash - 1] == '\\') --slash;
        const bool hardSlash = (previous.size() - slash) % 2 != 0;
        if (hardSlash ||
            (previous.size() >= 2 &&
             previous.compare(previous.size() - 2, 2, "  ") == 0)) {
          if (hardSlash) paragraph.pop_back();
          flushParagraph();
        } else {
          // 中文之间的软换行不引入空格，英文单词之间保留分隔。
          const int left = utf8Decode(
              paragraph, utf8Prev(paragraph, paragraph.size()), nullptr);
          const int right = utf8Decode(stripped, 0, nullptr);
          if (!isCjkCp(left) || !isCjkCp(right)) paragraph.push_back(' ');
        }
      }
      if (paragraph.empty()) paragraphStart = i;
      paragraph += stripped;
      ++i;
    }
    flushParagraph();
    return y;
  }

  int layoutWidthFor(const View& view) const {
    if (view.bounds().width() > 0) return view.bounds().width();
    if (view.width >= 0) return px(view.width);
    return px(480);
  }

  int contentWidthFor(int viewWidth) const {
    if (owner->maxWidth > 0) {
      return std::min(viewWidth, px(owner->maxWidth));
    }
    return viewWidth;
  }

  int contentOffsetFor(int viewWidth) const {
    const int contentWidth = contentWidthFor(viewWidth);
    return std::max(0, (viewWidth - contentWidth) / 2);
  }

  void ensureLayout() const {
    const int viewWidth = layoutWidthFor(*owner);
    const int width = contentWidthFor(viewWidth);
    const int offset = contentOffsetFor(viewWidth);
    if (!layoutDirty && layoutWidthPx == width && layoutOffsetPx == offset &&
        layoutFontPx == baseFontPx() && layoutLinePx == bodyLinePx() &&
        layoutPadX == px(horizontalPadding()) && layoutPadY == px(owner->padY)) {
      return;
    }
    layoutAt(width);
    layoutOffsetPx = offset;
  }

  void ensureLayoutForWidth(int viewWidthPx) const {
    const int width = contentWidthFor(viewWidthPx);
    const int offset = contentOffsetFor(viewWidthPx);
    if (!layoutDirty && layoutWidthPx == width && layoutOffsetPx == offset &&
        layoutFontPx == baseFontPx() && layoutLinePx == bodyLinePx() &&
        layoutPadX == px(horizontalPadding()) && layoutPadY == px(owner->padY)) {
      return;
    }
    layoutAt(width);
    layoutOffsetPx = offset;
  }

  // 把视图横向坐标换算成内容列坐标。
  int contentX(int lx) const {
    ensureLayout();
    return lx - layoutOffsetPx;
  }

  // x 为源码像素，y 为预览像素。仅两侧都能滚到顶部的标题参与分段，
  // 首尾补上两端滚动范围，保证无标题和末屏也能连续双向映射。
  double mapScroll(double offset, bool fromPreview, int lineHeight,
                   int editorMax, int previewMax) const {
    auto position = [&](const HeadingAnchor& heading) {
      return Point{heading.sourceLine * lineHeight, heading.top};
    };
    auto reachable = [&](Point p) { return p.x < editorMax && p.y < previewMax; };
    auto from = [&](Point p) { return fromPreview ? p.y : p.x; };
    auto to = [&](Point p) { return fromPreview ? p.x : p.y; };
    const auto next = std::partition_point(headings.begin(), headings.end(),
        [&](const HeadingAnchor& heading) {
          const Point p = position(heading);
          return reachable(p) && from(p) < offset;
        });
    const Point a = next == headings.begin() ? Point{0, 0} : position(*(next - 1));
    const Point b = next != headings.end() && reachable(position(*next))
                        ? position(*next) : Point{editorMax, previewMax};
    const double ratio = (offset - from(a)) / (from(b) - from(a));
    return to(a) + ratio * (to(b) - to(a));
  }

  int maxScrollPx() const {
    if (owner->autoHeight) return 0;
    ensureLayout();
    const int viewH = owner->bounds().height();
    return std::max(0, contentHeightPx - viewH);
  }

  bool vScrollable() const {
    if (owner->autoHeight) return false;
    ensureLayout();
    return contentHeightPx > owner->bounds().height();
  }

  void clampScroll() {
    const int maxS = maxScrollPx();
    if (scrollPx < 0) scrollPx = 0;
    if (scrollPx > maxS) scrollPx = maxS;
  }

  void scrollToValue(int value) {
    ensureLayout();
    const int maxS = maxScrollPx();
    if (value < 0) value = 0;
    if (value > maxS) value = maxS;
    if (value == scrollPx) return;
    scrollPx = value;
    owner->notifyScrollChanged();
    owner->invalidateSelf();
  }

  Rect vTrackRect() const {
    ensureLayout();
    const Rect area{0, 0, owner->bounds().width(), owner->bounds().height()};
    return scrollBarVTrack(area, owner->dpi(), scrollStyle, false);
  }

  Rect vThumbRect() const {
    ensureLayout();
    return scrollBarVThumb(vTrackRect(), owner->dpi(), scrollStyle,
                           scrollBar.vHot, vScrollable(),
                           owner->bounds().height(), contentHeightPx,
                           maxScrollPx(), scrollPx);
  }

  // 行内 byte 偏移处的 x（相对行文本起点）。
  int xAtByte(const Line& line, std::size_t byte) const {
    if (line.justified && !line.xMap.empty()) {
      const std::size_t local = std::min(byte, line.text.size());
      return line.xMap[local];
    }
    if (byte == 0) return 0;
    if (line.spans.empty()) {
      const std::size_t local = std::min(byte, line.text.size());
      return advanceCached(line.text.substr(0, local), line.fontPx, line.bold,
                           line.mono, line.italic, line.family);
    }
    int x = 0;
    for (const Span& span : line.spans) {
      const std::size_t spanLen = span.end - span.start;
      if (byte <= span.start) break;
      const std::size_t take =
          std::min(spanLen, byte - span.start);
      if (span.image) {
        if (take == spanLen) x += spanWidth(line.text, span, line.fontPx);
      } else if (take > 0) {
        const int pad = inlinePadX(span);
        x += pad;
        x += advanceCached(line.text.substr(span.start, take), line.fontPx,
                           span.bold, span.mono, span.italic, span.family);
        if (take == spanLen) x += pad;
      }
      if (byte <= span.end) break;
    }
    return x;
  }

  std::size_t byteAtX(const Line& line, int localX) const {
    if (localX <= 0) return 0;
    if (line.justified && !line.xMap.empty()) {
      const std::size_t total = line.text.size();
      std::size_t best = 0;
      int bestDist = std::abs(localX - line.xMap[0]);
      std::size_t pos = 0;
      while (pos < total) {
        std::size_t len = 0;
        utf8Decode(line.text, pos, &len);
        if (len == 0) len = 1;
        if (pos + len > total) len = total - pos;
        pos += len;
        const int boundaryX = line.xMap[std::min(pos, total)];
        const int dist = std::abs(localX - boundaryX);
        if (dist < bestDist) {
          bestDist = dist;
          best = pos;
        }
        if (boundaryX > localX) break;
      }
      return best;
    }
    int acc = 0;
    if (line.spans.empty()) {
      std::size_t i = 0;
      while (i < line.text.size()) {
        std::size_t len = 0;
        utf8Decode(line.text, i, &len);
        if (len == 0) len = 1;
        const int cw = advanceCached(line.text.substr(i, len), line.fontPx,
                                     line.bold, line.mono, line.italic,
                                     line.family);
        if (localX < acc + cw / 2) return i;
        acc += cw;
        i += len;
      }
      return line.text.size();
    }
    for (const Span& span : line.spans) {
      if (span.image) {
        const int w = spanWidth(line.text, span, line.fontPx);
        if (localX < acc + w / 2) return span.start;
        acc += w;
        continue;
      }
      const int pad = inlinePadX(span);
      acc += pad;
      std::size_t i = span.start;
      while (i < span.end) {
        std::size_t len = 0;
        utf8Decode(line.text, i, &len);
        if (len == 0) len = 1;
        if (i + len > span.end) len = span.end - i;
        const int cw = advanceCached(line.text.substr(i, len), line.fontPx,
                                     span.bold, span.mono, span.italic,
                                     span.family);
        if (localX < acc + cw / 2) return i;
        acc += cw;
        i += len;
      }
      acc += pad;
    }
    return line.text.size();
  }

  // 命中测试：返回 plainText 的字节偏移。
  std::size_t hitTestOffset(int lx, int ly) const {
    ensureLayout();
    if (lines.empty()) return 0;
    const int contentY = ly + scrollPx;
    // 找纵向最近的行。
    std::size_t best = 0;
    int bestDist = 1 << 30;
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const Line& line = lines[i];
      int dist = 0;
      if (contentY < line.y) dist = line.y - contentY;
      else if (contentY > line.y + line.height) dist = contentY - (line.y + line.height);
      if (dist < bestDist) {
        bestDist = dist;
        best = i;
      }
    }
    const Line& line = lines[best];
    std::size_t local = byteAtX(line, lx - line.x);
    if (local < line.selectableStart) local = line.selectableStart;
    return line.docStart + local;
  }

  bool selectionRange(std::size_t* begin, std::size_t* end) const {
    if (!hasSelection) return false;
    if (selAnchor == selCaret) return false;
    *begin = std::min(selAnchor, selCaret);
    *end = std::max(selAnchor, selCaret);
    return *end > *begin;
  }

  void draw(Canvas& canvas) {
    ensureLayout();
    clampScroll();
    const int width = owner->bounds().width();
    const int height = owner->bounds().height();
    if (width <= 0 || height <= 0) return;

    // 窄栏中的宽表格和代码块也不能画进滚动条区域。
    const int offsetX = layoutOffsetPx;
    const int columnWidth = layoutWidthPx;
    const int inset = std::min(layoutPadX, columnWidth / 2);
    canvas.pushClip(Rect{offsetX + inset, 0, offsetX + columnWidth - inset,
                         height});
    if (offsetX != 0) canvas.translate(offsetX, 0);
    // 块背景（代码块、引用竖线、分隔线）
    for (const Block& block : blocks) {
      const int top = block.rect.top - scrollPx;
      const int bottom = block.rect.bottom - scrollPx;
      if (bottom < 0 || top > height) continue;
      const Rect area{block.rect.left, top, block.rect.right, bottom};
      if (block.fill != kNoColor) {
        if (block.radius > 0) {
          canvas.fillRoundRect(area, block.radius, block.fill);
        } else {
          canvas.fillRect(area, block.fill);
        }
      }
      if (block.stroke != kNoColor) {
        const int thickness =
            std::max(1, px(std::max(1, block.strokeWidth)));
        canvas.strokeRoundRect(area, block.radius, thickness, block.stroke);
      }
    }

    // 任务列表复选框：未勾选空心框，已勾选蓝底白勾。
    for (const TaskMarker& marker : taskMarkers) {
      const int top = marker.box.top - scrollPx;
      const int bottom = marker.box.bottom - scrollPx;
      if (bottom < 0 || top > height) continue;
      const Rect box{marker.box.left, top, marker.box.right, bottom};
      const int radius = std::max(px(2), box.height() / 4);
      const Color fill = marker.checked ? style.taskCheck : style.taskBoxBg;
      const Color edge = marker.checked ? style.taskCheck : style.taskBoxBorder;
      canvas.fillRoundRect(box, radius, fill);
      canvas.strokeRoundRect(box, radius, std::max(1, px(1)), edge);
      if (marker.checked) {
        const int bx = box.left;
        const int by = box.top;
        const int bw = box.width();
        const int bh = box.height();
        const int thick = std::max(2, px(2));
        const int x1 = bx + static_cast<int>(bw * 0.22f);
        const int y1 = by + static_cast<int>(bh * 0.52f);
        const int x2 = bx + static_cast<int>(bw * 0.43f);
        const int y2 = by + static_cast<int>(bh * 0.74f);
        const int x3 = bx + static_cast<int>(bw * 0.80f);
        const int y3 = by + static_cast<int>(bh * 0.26f);
        canvas.drawLine(x1, y1, x2, y2, thick, style.taskCheckInk);
        canvas.drawLine(x2, y2, x3, y3, thick, style.taskCheckInk);
      }
    }

    std::size_t selBegin = 0;
    std::size_t selEnd = 0;
    const bool hasSel = owner->selectable && selectionRange(&selBegin, &selEnd);
    const Color selColor = owner->selectionColor != kNoColor
                               ? owner->selectionColor
                               : style.selection;

    for (const Line& line : lines) {
      const int top = line.y - scrollPx;
      if (top + line.height < 0 || top > height) continue;
      if (line.text.empty()) continue;
      auto drawSpan = [&](std::size_t start, std::size_t end, Color color,
                          bool bold, bool mono, bool italic,
                          const std::string& family, int originX) {
        if (end <= start) return;
        const std::string part = line.text.substr(start, end - start);
        const int w = advanceCached(part, line.fontPx, bold, mono, italic,
                                    family);
        const Rect box{originX, top, originX + std::max(w + 4, 4),
                       top + line.height};
        if (mono) {
          canvas.drawRunMonoStyled(part, box, color, line.fontPx, bold,
                                   italic, family);
        } else {
          canvas.drawRunStyled(part, box, color, line.fontPx, bold, italic,
                               family);
        }
      };
      // 图片先于选区绘制，文字选择仍以图片的替代文字为单位。
      if (!line.spans.empty()) {
        for (const Span& span : line.spans) {
          if (span.image) {
            const int left = line.x + xAtByte(line, span.start);
            const int w = spanWidth(line.text, span, line.fontPx);
            const int h = span.imageHeight > 0 ? span.imageHeight : line.height;
            const int y = top + (line.height - h) / 2;
            const Rect area{left, y, left + w, y + h};
            const int radius = std::min(px(span.borderRadius), std::min(w, h) / 2);
            if (radius > 0) canvas.pushClipRound(area, radius);
            Color imageTint = span.imageTint == kNoColor ? span.color : span.imageTint;
            // 链接内的图标默认跟随链接色；调用方显式指定不同 tint 时保留原色。
            if (!span.url.empty() && span.url == hoveredLink &&
                style.linkHover != kNoColor &&
                (span.imageTint == kNoColor || span.imageTint == span.color)) {
              imageTint = style.linkHover;
            }
            span.image->drawInto(canvas, area, imageTint);
            if (radius > 0) canvas.popClip();
            if (span.borderColor != kNoColor) {
              canvas.strokeRoundRect(area, radius, std::max(1, px(1)), span.borderColor);
            }
            continue;
          }
          if (span.background == kNoColor &&
              span.borderColor == kNoColor) {
            continue;
          }
          const int x1 = line.x + xAtByte(line, span.start);
          const bool framedCode = inlinePadX(span) > 0;
          // 两端对齐留出的字间距在框外。
          const int x2 = framedCode ? x1 + spanWidth(line.text, span, line.fontPx)
                                    : line.x + xAtByte(line, span.end);
          if (x2 <= x1) continue;
          const int margin = (line.height - line.fontPx) / 2;
          const int inset = framedCode ? std::clamp(margin - 1, 0, px(2)) : px(1);
          const int boxTop = top + margin - inset;
          const Rect area{x1, boxTop, x2, boxTop + line.fontPx + inset * 2};
          const int radius = px(span.borderRadius);
          if (span.background != kNoColor) {
            if (radius > 0) {
              canvas.fillRoundRect(area, radius, span.background);
            } else {
              canvas.fillRect(area, span.background);
            }
          }
          if (span.borderColor != kNoColor) {
            const int thickness =
                std::max(1, px(std::max(1, span.borderWidth)));
            canvas.strokeRoundRect(area, radius, thickness, span.borderColor);
          }
        }
      }
      // 选区覆盖行内底色，文字仍在选区上方。
      if (hasSel && selEnd > line.docStart &&
          selBegin < line.docStart + line.text.size()) {
        std::size_t a = std::max(selBegin, line.docStart) - line.docStart;
        const std::size_t b = std::min(selEnd - line.docStart, line.text.size());
        if (a < line.selectableStart) a = line.selectableStart;
        if (b > a) {
          const int x1 = line.x + xAtByte(line, a);
          const int x2 = line.x + xAtByte(line, b);
          if (x2 > x1) {
            canvas.fillRect(Rect{x1, top, x2, top + line.height}, selColor);
          }
        }
      }
      auto drawPiece = [&](const Span& span, std::size_t a, std::size_t b,
                           int left) {
        if (span.image) return spanWidth(line.text, span, line.fontPx);
        const Color paintColor =
            !span.url.empty() && span.url == hoveredLink &&
                    style.linkHover != kNoColor
                ? style.linkHover
                : span.color;
        const int pad = inlinePadX(span);
        left += pad;
        drawSpan(a, b, paintColor, span.bold, span.mono, span.italic,
                 span.family, left);
        const int w = advanceCached(line.text.substr(a, b - a), line.fontPx,
                                    span.bold, span.mono, span.italic, span.family);
        const int thickness = std::max(1, px(1));
        const int bias = native::textOpticalBias(line.fontPx);
        if (style.linkUnderline && !span.url.empty() && w > 0) {
          const int y = top - bias + (line.height + line.fontPx) / 2 + px(1);
          canvas.drawLine(left, y, left + w, y, thickness, paintColor);
        }
        if ((span.kind & kSpanStrike) && w > 0) {
          const int y = top - bias + line.height / 2;
          canvas.drawLine(left, y, left + w, y, thickness, span.color);
        }
        return w + 2 * pad;
      };
      if (line.justified && !line.chunkStarts.empty()) {
        for (std::size_t ci = 0; ci < line.chunkStarts.size(); ++ci) {
          const std::size_t cs =
              static_cast<std::size_t>(line.chunkStarts[ci]);
          const std::size_t ce =
              ci + 1 < line.chunkStarts.size()
                  ? static_cast<std::size_t>(line.chunkStarts[ci + 1])
                  : line.text.size();
          const int baseX = line.x + line.chunkX[ci];
          if (line.spans.empty()) {
            drawSpan(cs, ce, line.color, line.bold, line.mono, line.italic,
                     line.family, baseX);
            continue;
          }
          int pieceOffset = 0;
          for (const Span& span : line.spans) {
            const std::size_t a = std::max(span.start, cs);
            const std::size_t b = std::min(span.end, ce);
            if (b <= a) continue;
            pieceOffset += drawPiece(span, a, b, baseX + pieceOffset);
          }
        }
      } else if (line.spans.empty()) {
        drawSpan(0, line.text.size(), line.color, line.bold, line.mono,
                 line.italic, line.family, line.x);
      } else {
        int left = line.x;
        for (const Span& span : line.spans) {
          left += drawPiece(span, span.start, span.end, left);
        }
      }
    }
    if (offsetX != 0) canvas.translate(-offsetX, 0);
    canvas.popClip();

    if (owner->scrollBarVisibility_.shown(*owner) && vScrollable()) {
      const Theme& th = owner->theme();
      const Color thumb =
          scrollStyle.thumb != kNoColor ? scrollStyle.thumb : th.scrollThumb;
      const Color hot = scrollStyle.thumbHover != kNoColor
                            ? scrollStyle.thumbHover : th.scrollThumbHover;
      ScrollBarState state = scrollBar;
      if (drag == Drag::vThumb) state.drag = 1;
      scrollBarDraw(canvas, Rect{0, 0, width, height}, owner->dpi(), scrollStyle,
                    state, vThumbRect(), Rect{}, thumb, hot);
    }
  }
};

MarkdownPreview::MarkdownPreview() : impl_(new Impl(this)) {
  cursor = "text";
  background = kNoColor;
  borderWidth = 0;
}

MarkdownPreview::~MarkdownPreview() = default;

Size MarkdownPreview::measureSelf(const Size& available) {
  const int measuredWidth = width >= 0
                                ? impl_->px(width)
                                : (available.width > 0 ? available.width
                                                       : impl_->px(480));
  impl_->ensureLayoutForWidth(measuredWidth);
  return Size{measuredWidth, impl_->contentHeightPx};
}

void MarkdownPreview::drawSelf(Canvas& canvas) { impl_->draw(canvas); }

void MarkdownPreview::activateLink(const std::string& url) {
  if (onLink) onLink(Value(url));
  else native::openExternalUrl(url);
}

void MarkdownPreview::setFormattedBlocks(std::vector<FormattedBlock> blocks) {
  impl_->formatted.clear();
  impl_->formatted.reserve(blocks.size());
  for (auto& item : blocks) {
    CustomFormat format;
    if (parseCustomFormat(item.format, &format, false)) {
      if (item.body.find('\r') != std::string::npos) item.body = normalizeNewlines(item.body);
      impl_->formatted.emplace_back(std::move(format), std::move(item.body));
    }
  }
  text.clear();
  resetDocument();
}

void MarkdownPreview::resetDocument() {
  // 行内解析、图片资源与代码高亮缓存只依赖文本、样式和映射；换文案时保留，
  // 展开/收起活动只重排变化的部分，样式或图片映射变化时由各自入口单独清空。
  impl_->hoveredLink.clear();
  impl_->selAnchor = impl_->selCaret = 0;
  impl_->hasSelection = impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  impl_->scrollPx = 0;
  impl_->markDirty();
  invalidateSelf();
}

bool MarkdownPreview::setProperty(const std::string& name, const Value& value) {
  if (name == "image_sources") {
    if (!value.isDict() && !value.isNone()) return false;
    impl_->inlineContext.imageSources = value.isNone() ? Value::dict({}, {}) : value;
    impl_->inlineContext.parseCache.clear();
    impl_->markDirty();
    invalidateSelf();
    return true;
  }
  if (name == "text") {
    const std::string next = normalizeNewlines(value.toString());
    if (next == text && impl_->formatted.empty()) return true;
    text = next;
    impl_->formatted.clear();
    resetDocument();
    return true;
  }
  if (name == "line_height") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != lineHeight) {
      lineHeight = next;
      impl_->markDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "pad_x") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != padX) {
      padX = next;
      impl_->markDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "pad_y") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != padY) {
      padY = next;
      impl_->markDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "max_width") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != maxWidth) {
      maxWidth = next;
      impl_->markDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "selectable") {
    selectable = value.toBool();
    if (!selectable) {
      impl_->hasSelection = false;
      impl_->selecting = false;
      impl_->drag = Impl::Drag::none;
    }
    invalidateSelf();
    return true;
  }
  if (name == "selection_color") {
    selectionColor = value.isNone() ? kNoColor : colorFromValue(value);
    invalidateSelf();
    return true;
  }
  if (name == "auto_height") {
    const bool next = value.toBool();
    if (next != autoHeight) {
      autoHeight = next;
      if (autoHeight) {
        impl_->scrollPx = 0;
        View::setProperty("height", Value("wrap"));
      } else {
        View::setProperty("height", Value("wrap"));
      }
      impl_->markDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "height") {
    // 数值高度 = 固定高度模式；"wrap" = 自适应高度（父视图滚动）。
    if (value.isNumber()) {
      autoHeight = false;
    } else if (value.type() == Value::Type::kString) {
      const std::string raw = value.toString();
      if (raw == "wrap") autoHeight = true;
      else if (raw == "match") autoHeight = false;
    }
    const bool handled = View::setProperty(name, value);
    if (handled) {
      impl_->markDirty();
      invalidateSelf();
    }
    return handled;
  }
  if (name == "render_style") {
    if (value.isNone()) {
      resetStyle();
      return true;
    }
    return setStyle(value);
  }
  if (name == "highlight_colors") {
    if (value.isNone()) {
      highlightColors = Value();
    } else if (value.isDict()) {
      highlightColors = value;
    } else {
      return false;
    }
    impl_->codeSpanCache.clear();
    impl_->markDirty();
    invalidateSelf();
    return true;
  }
  if (name == "scroll") {
    scrollTo(static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "selection") {
    if (value.isNone()) {
      impl_->hasSelection = false;
      impl_->selAnchor = impl_->selCaret = 0;
      invalidateSelf();
      return true;
    }
    if (!value.isSequence()) return false;
    const Value::List& items = value.asList();
    if (items.size() < 2) return false;
    const long long a = items[0].toInt();
    const long long b = items[1].toInt();
    selectRange(a < 0 ? 0 : static_cast<std::size_t>(a),
                b < 0 ? 0 : static_cast<std::size_t>(b));
    return true;
  }
  if (name == "font_size") {
    const int next = std::max(1, static_cast<int>(value.toInt()));
    if (next == fontSize) return true;
  }
  const bool handled = View::setProperty(name, value);
  if (handled && (name == "font_size" || name == "width")) {
    impl_->markDirty();
    invalidateSelf();
  }
  return handled;
}

Value MarkdownPreview::getProperty(const std::string& name) const {
  if (name == "image_sources") return impl_->inlineContext.imageSources;
  impl_->ensureLayout();
  if (name == "line_height") {
    return Value(static_cast<long long>(lineHeight));
  }
  if (name == "pad_x") return Value(static_cast<long long>(impl_->horizontalPadding()));
  if (name == "pad_y") return Value(static_cast<long long>(padY));
  if (name == "max_width") return Value(static_cast<long long>(maxWidth));
  if (name == "selectable") return Value(selectable);
  if (name == "auto_height") return Value(autoHeight);
  if (name == "selection_color") return Value(formatColor(selectionColor));
  if (name == "render_style") return getStyle();
  if (name == "highlight_colors") return highlightColors;
  if (name == "scroll") return Value(static_cast<long long>(impl_->toDesign(impl_->scrollPx)));
  if (name == "content_height") {
    return Value(static_cast<long long>(impl_->toDesign(impl_->contentHeightPx)));
  }
  if (name == "content_width") {
    return Value(static_cast<long long>(impl_->toDesign(impl_->layoutWidthPx)));
  }
  if (name == "max_scroll") {
    return Value(static_cast<long long>(impl_->toDesign(impl_->maxScrollPx())));
  }
  if (name == "scrollable") return Value(impl_->vScrollable());
  if (name == "scrollable_x") return Value(false);
  if (name == "scrollbar_visible") {
    return Value(scrollBarVisibility_.shown(*this) && impl_->vScrollable());
  }
  if (name == "hscrollbar_visible") return Value(false);
  if (name == "scrollbar") return scrollBarThumbValue(impl_->vThumbRect(), dpi());
  if (name == "selected") return Value(selectedText());
  if (name == "selection") return selectionIndices();
  if (name == "line_count") {
    return Value(static_cast<long long>(impl_->lines.size()));
  }
  if (name == "languages") return impl_->highlighter->languageNames();
  if (name == "plain_text") return Value(impl_->plainText);
  if (name == "links") return impl_->linksValue();
  if (name == "tables") return impl_->tablesValue();
  if (name == "tasks") return impl_->tasksValue();
  if (name == "layout_lines") return impl_->layoutLinesValue();
  return View::getProperty(name);
}

bool MarkdownPreview::dispatchKey(const std::string& key) {
  if (!visible || !enabled || !focused) return false;
  std::string base = key;
  bool ctrl = false;
  for (int i = 0; i < 3; ++i) {
    if (base.compare(0, 5, "Ctrl+") == 0) {
      ctrl = true;
      base.erase(0, 5);
      continue;
    }
    break;
  }
  if (ctrl) {
    if (base == "A") {
      selectAll();
      return true;
    }
    if (base == "C") return copySelection();
  }
  if (base == "PageUp" || base == "PageDown" || base == "Home" || base == "End") {
    if (!impl_->vScrollable()) return false;
    const int page = std::max(1, bounds().height() - linePixels());
    if (base == "Home") scrollToPixels(0);
    if (base == "End") scrollToPixels(maxScrollPixels());
    if (base == "PageUp") scrollToPixels(scrollPixels() - page);
    if (base == "PageDown") scrollToPixels(scrollPixels() + page);
    return true;
  }
  if (base == "Escape") {
    if (impl_->hasSelection) {
      impl_->hasSelection = false;
      impl_->selAnchor = impl_->selCaret = 0;
      invalidateSelf();
    }
    return true;
  }
  return View::dispatchKey(key);
}

bool MarkdownPreview::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  const Point local{lx, ly};

  if (impl_->vScrollable()) {
    const Rect track = impl_->vTrackRect();
    const Rect thumb = impl_->vThumbRect();
    if (scrollBarHitThumb(thumb, dpi(), local, true)) {
      impl_->selecting = false;
      pressed = true;
      impl_->drag = Impl::Drag::vThumb;
      impl_->dragGrab = ly - thumb.top;
      cursor = "arrow";
      invalidateSelf();
      return true;
    }
    if (!track.isEmpty() && track.contains(lx, ly)) {
      const int page = std::max(1, bounds().height() - impl_->px(8));
      impl_->scrollToValue(impl_->scrollPx + (ly < thumb.top ? -page : page));
      cursor = "arrow";
      invalidateSelf();
      return true;
    }
  }
  if (!selectable) return false;
  impl_->ensureLayout();
  const int contentX = impl_->contentX(lx);
  impl_->pressLink = impl_->linkAt(contentX, ly);
  // 点击型链接在按下时就跳过选区跟踪，微小移动仍可在同一链接上松开触发。
  impl_->selecting = impl_->pressLink.empty() || canSelectLinkText(impl_->pressLink);
  impl_->drag = impl_->selecting ? Impl::Drag::select : Impl::Drag::action;
  const std::size_t offset = impl_->selecting ? impl_->hitTestOffset(contentX, ly) : 0;
  pressed = true;
  impl_->selAnchor = offset;
  impl_->selCaret = offset;
  impl_->hasSelection = false;
  invalidateSelf();
  return true;
}

bool MarkdownPreview::dispatchMouseUp(int windowX, int windowY) {
  const bool active = impl_->selecting || pressed ||
                      impl_->drag != Impl::Drag::none;
  if (!active) return false;
  const bool wasLinkClick = !impl_->pressLink.empty() &&
      (impl_->drag == Impl::Drag::action ||
       (impl_->drag == Impl::Drag::select && impl_->selAnchor == impl_->selCaret));
  const std::string pressedLink = impl_->pressLink;
  impl_->pressLink.clear();
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  if (impl_->selAnchor == impl_->selCaret) impl_->hasSelection = false;
  if (wasLinkClick) {
    const Rect abs = absoluteBounds();
    const int lx = windowX - abs.left;
    const int ly = windowY - abs.top;
    const std::string upLink = impl_->linkAt(impl_->contentX(lx), ly);
    if (!upLink.empty() && upLink == pressedLink) {
      activateLink(upLink);
    }
  }
  invalidateSelf();
  return true;
}

void MarkdownPreview::dispatchMouseMove(int windowX, int windowY) {
  CodePane::dispatchMouseMove(windowX, windowY);
  const Rect abs = absoluteBounds();
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  const bool inside = hovered;
  const bool barDrag = impl_->drag == Impl::Drag::vThumb;
  if (inside || barDrag) {
    const bool onBar =
        impl_->vScrollable() &&
        scrollBarPointerHit(
            Rect{0, 0, bounds().width(), bounds().height()}, dpi(),
            impl_->scrollStyle, true, false, Point{lx, ly});
    std::string nextCursor = "text";
    if (barDrag || (inside && onBar)) {
      nextCursor = "arrow";
      if (!impl_->hoveredLink.empty()) {
        impl_->hoveredLink.clear();
        invalidateSelf();
      }
    } else if (inside) {
      const std::string link = impl_->linkAt(impl_->contentX(lx), ly);
      if (!link.empty()) nextCursor = "hand";
      if (link != impl_->hoveredLink) {
        impl_->hoveredLink = link;
        invalidateSelf();
      }
    }
    if (cursor != nextCursor) cursor = nextCursor;
  }
  const bool vHot = hovered && scrollBarHitThumb(
      impl_->vThumbRect(), dpi(), Point{lx, ly}, true);
  if (impl_->scrollBar.updateHot(vHot)) invalidateSelf();
  if (barDrag) {
    impl_->scrollToValue(scrollBarScrollFromV(
        impl_->vTrackRect(), impl_->vThumbRect(), impl_->maxScrollPx(), ly - impl_->dragGrab));
    return;
  }
  if (!impl_->selecting || !pressed) return;
  const std::size_t offset = impl_->hitTestOffset(impl_->contentX(lx), ly);
  if (offset != impl_->selCaret) {
    impl_->selCaret = offset;
    impl_->hasSelection = impl_->selAnchor != impl_->selCaret;
    invalidateSelf();
  }
}

void MarkdownPreview::dispatchMouseLeave() {
  View::dispatchMouseLeave();
  cursor = "text";
  if (!impl_->hoveredLink.empty()) {
    impl_->hoveredLink.clear();
    invalidateSelf();
  }
  impl_->scrollBar.updateHot(false);
}

bool MarkdownPreview::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled || !selectable) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  const int contentX = impl_->contentX(lx);
  const auto link = impl_->linkAt(contentX, ly);
  if (!link.empty() && !canSelectLinkText(link)) return true;
  const std::size_t offset = impl_->hitTestOffset(contentX, ly);
  std::size_t start = offset;
  std::size_t end = offset;
  const std::string& text = impl_->plainText;
  if (offset < text.size()) {
    std::size_t len = 0;
    const int cp = utf8Decode(text, offset, &len);
    if (len > 0) {
      if (isWordCp(cp)) {
        start = offset;
        while (start > 0) {
          const std::size_t prev = utf8Prev(text, start);
          std::size_t prevLen = 0;
          const int prevCp = utf8Decode(text, prev, &prevLen);
          if (!isWordCp(prevCp)) break;
          start = prev;
        }
        end = offset;
        while (end < text.size()) {
          std::size_t endLen = 0;
          const int endCp = utf8Decode(text, end, &endLen);
          if (endLen == 0 || !isWordCp(endCp)) break;
          end += endLen;
        }
      } else if (cp >= 0x2E80) {
        start = offset;
        end = offset + len;
      } else {
        end = offset + len;
      }
    }
  }
  impl_->selAnchor = start;
  impl_->selCaret = end;
  impl_->hasSelection = start != end;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  invalidateSelf();
  return true;
}

int MarkdownPreview::linePixels() const { return impl_->bodyLinePx(); }

int MarkdownPreview::scrollPixels() const { return impl_->scrollPx; }

int MarkdownPreview::maxScrollPixels() const { return impl_->maxScrollPx(); }

void MarkdownPreview::scrollToPixels(int offset) { impl_->scrollToValue(offset); }

bool MarkdownPreview::continuesGestureOutsideWindow() const {
  return impl_->selecting || impl_->drag != Impl::Drag::none ||
         View::continuesGestureOutsideWindow();
}

void MarkdownPreview::cancelGesture() {
  const bool active = impl_->selecting || pressed ||
                      impl_->drag != Impl::Drag::none;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  if (active) invalidateSelf();
}

void MarkdownPreview::clearFocus() {
  const bool had = impl_->hasSelection || impl_->selecting;
  impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  impl_->hasSelection = false;
  impl_->selAnchor = impl_->selCaret = 0;
  pressed = false;
  View::clearFocus();
  if (had) invalidateSelf();
}

void MarkdownPreview::selectAll() {
  impl_->ensureLayout();
  impl_->selAnchor = 0;
  impl_->selCaret = impl_->plainText.size();
  impl_->hasSelection = impl_->selCaret > 0;
  impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  invalidateSelf();
}

void MarkdownPreview::selectRange(std::size_t begin, std::size_t end) {
  impl_->ensureLayout();
  const std::size_t total = impl_->plainText.size();
  if (begin > total) begin = total;
  if (end > total) end = total;
  impl_->selAnchor = begin;
  impl_->selCaret = end;
  impl_->hasSelection = begin != end;
  impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  invalidateSelf();
}

std::string MarkdownPreview::selectedText() const {
  impl_->ensureLayout();
  std::size_t a = 0;
  std::size_t b = 0;
  if (!impl_->selectionRange(&a, &b)) return std::string();
  if (b > impl_->plainText.size()) b = impl_->plainText.size();
  if (a > b) a = b;
  // 从列表正文起点开始选择时，复制内容带上列表符号（与 Word 行为一致）。
  for (const auto& line : impl_->lines) {
    if (line.selectableStart > 0 && b > a &&
        a == line.docStart + line.selectableStart) {
      a = line.docStart;
      break;
    }
  }
  return impl_->plainText.substr(a, b - a);
}

Value MarkdownPreview::selectionIndices() const {
  impl_->ensureLayout();
  std::size_t a = 0;
  std::size_t b = 0;
  if (!impl_->selectionRange(&a, &b)) {
    a = impl_->selCaret;
    b = impl_->selCaret;
  }
  Value::List out;
  out.push_back(Value(static_cast<long long>(a)));
  out.push_back(Value(static_cast<long long>(b)));
  return Value::list(std::move(out));
}

bool MarkdownPreview::copySelection() {
  const std::string part = selectedText();
  if (part.empty()) return false;
  return native::setClipboardText(part);
}

void MarkdownPreview::scrollTo(int offset) {
  if (autoHeight) {
    impl_->scrollPx = 0;
    return;
  }
  // 高 DPI 下设计单位有取整误差，写入 max_scroll 仍要能到达最后一个像素。
  const int limit = impl_->maxScrollPx();
  impl_->scrollToValue(offset > 0 && offset >= impl_->toDesign(limit)
                           ? limit : impl_->px(offset));
}

int MarkdownPreview::scrollY() const { return impl_->toDesign(impl_->scrollPx); }

int MarkdownPreview::contentHeight() const {
  impl_->ensureLayout();
  return impl_->toDesign(impl_->contentHeightPx);
}

int MarkdownPreview::maxScroll() const {
  return impl_->toDesign(impl_->maxScrollPx());
}

bool MarkdownPreview::setStyle(const Value& rules) {
  // 先应用到副本，正则编译失败等错误不会留下半套样式。
  MarkdownStyle next = impl_->style;
  if (!applyStyleDict(rules, &next)) return false;
  impl_->style = next;
  impl_->customStyle = true;
  impl_->inlineContext.parseCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return true;
}

Value MarkdownPreview::getStyle() const { return styleToValue(impl_->style); }

bool MarkdownPreview::resetStyle() {
  const bool hadCustom = impl_->customStyle;
  impl_->style = MarkdownStyle();
  impl_->customStyle = false;
  impl_->inlineContext.parseCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return hadCustom;
}

bool MarkdownPreview::loadStyleFile(const std::string& path) {
  std::string text;
  if (!native::readTextFile(path, &text)) return false;
  Value parsed;
  std::string error;
  if (!aipy::json::parse(text, &parsed, &error)) return false;
  if (!parsed.isDict()) return false;
  MarkdownStyle next;
  if (!applyStyleDict(parsed, &next)) return false;
  impl_->style = next;
  impl_->customStyle = true;
  impl_->inlineContext.parseCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return true;
}

bool MarkdownPreview::setHighlight(const std::string& lang,
                                   const Value& rules) {
  if (!impl_->highlighter || !impl_->highlighter->setHighlight(lang, rules)) {
    return false;
  }
  impl_->codeSpanCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return true;
}

Value MarkdownPreview::getHighlight(const std::string& lang) const {
  return impl_->highlighter ? impl_->highlighter->getHighlight(lang) : Value();
}

bool MarkdownPreview::resetHighlight(const std::string& lang) {
  if (!impl_->highlighter || !impl_->highlighter->resetHighlight(lang)) {
    return false;
  }
  impl_->codeSpanCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return true;
}

bool MarkdownPreview::loadLanguageFile(const std::string& path) {
  if (!impl_->highlighter || !impl_->highlighter->loadLanguageFile(path)) {
    return false;
  }
  impl_->codeSpanCache.clear();
  impl_->markDirty();
  invalidateSelf();
  return true;
}

Value MarkdownPreview::languageNames() const {
  return impl_->highlighter ? impl_->highlighter->languageNames() : Value();
}

namespace {

// 预览更新独立于脚本 on_change，绑定回调不会中断两栏内容同步。
class MarkdownSource : public CodeEditor {
 protected:
  void onTextChanged() override {
    auto* view = dynamic_cast<MarkdownCodeView*>(parent());
    if (view) view->rightPane()->setProperty("text", Value(text));
  }
};

}  // namespace

MarkdownCodeView::MarkdownCodeView()
    : CodeView(std::make_shared<MarkdownSource>(), std::make_shared<MarkdownPreview>()) {
  leftPane()->setProperty("language", Value("markdown"));
  setMode(Mode::Editor);
}

void MarkdownCodeView::onSyncScroll(CodePane* source) {
  CodePane& editor = *leftPane();
  auto& preview = static_cast<MarkdownPreview&>(*rightPane());
  const int lineHeight = editor.linePixels();
  // 单独显示预览时，隐藏的编辑器高度为零，按同一视口高度计算源码滚动范围。
  const int editorMax = editor.visible ? editor.maxScrollPixels()
      : std::max(0, editor.maxScrollPixels() - preview.bounds().height());
  const int previewMax = preview.visible ? preview.maxScrollPixels() : 0;
  const bool anchored = editorMax > 0 && previewMax > 0 && !preview.impl_->headings.empty();
  if (source && source->maxScrollPixels() > 0) {
    double offset = source->scrollPixels();
    if (anchored && source == &preview) {
      offset = preview.impl_->mapScroll(offset, true, lineHeight, editorMax, previewMax);
    }
    progress_ = offset / (anchored ? editorMax : source->maxScrollPixels());
    sourceLine_ = (anchored || !preview.visible) && progress_ < 1
                      ? offset / lineHeight : -1;
  }

  // 预览重新换行时，用新排版的标题位置恢复同一源码行和行内比例。
  const double editorY = (anchored || !preview.visible) && sourceLine_ >= 0
      ? std::min(sourceLine_ * lineHeight, static_cast<double>(editorMax))
      : progress_ * editorMax;
  if (editor.visible && source != &editor) {
    editor.scrollToPixels(static_cast<int>(editorY + 0.5));
  }
  if (preview.visible && source != &preview) {
    const double previewY = anchored
        ? preview.impl_->mapScroll(editorY, false, lineHeight, editorMax, previewMax)
        : progress_ * previewMax;
    preview.scrollToPixels(static_cast<int>(previewY + 0.5));
  }
}

bool MarkdownCodeView::dispatchWheel(int x, int y, int delta) {
  if (View::dispatchWheel(x, y, delta)) return true;
  if (!visible || !enabled || !syncScroll() || mode() != Mode::Split ||
      !absoluteBounds().contains(x, y)) return false;
  // 指针所在栏无需滚动时，仍能带动内容更长的另一栏。
  CodePane& other = leftPane()->maxScrollPixels() ? *leftPane() : *rightPane();
  if (!other.maxScrollPixels()) return false;
  other.scrollByWheel(delta);
  return true;
}

bool MarkdownCodeView::setProperty(const std::string& name, const Value& value) {
  if (name == "text") {
    if (leftPane()->text != value.toString()) {
      sourceLine_ = -1;
      progress_ = 0;
    }
    return leftPane()->setProperty(name, value);
  }
  if (name == "language" || name == "read_only" || name == "readonly" ||
      name == "line_numbers" || name == "tab_size" || name == "highlight" ||
      name == "caret") return leftPane()->setProperty(name, value);
  if (name == "render_style" || name == "image_sources" || name == "selectable" ||
      name == "max_width") {
    return rightPane()->setProperty(name, value);
  }
  if (name == "font_size" || name == "line_height" || name == "highlight_colors") {
    leftPane()->setProperty(name, value);
    return rightPane()->setProperty(name, value);
  }
  if (name == "selection") return primaryPane().setProperty(name, value);
  return CodeView::setProperty(name, value);
}

Value MarkdownCodeView::getProperty(const std::string& name) const {
  if (name == "text" || name == "language" || name == "read_only" || name == "readonly" ||
      name == "line_numbers" || name == "tab_size" || name == "highlight" ||
      name == "line_count" || name == "caret") return leftPane()->getProperty(name);
  if (name == "render_style" || name == "image_sources" || name == "selectable" || name == "plain_text" ||
      name == "links" || name == "layout_lines" || name == "tables" || name == "tasks" ||
      name == "max_width" || name == "content_width") {
    return rightPane()->getProperty(name);
  }
  if (name == "selected" || name == "selection" || name == "font_size" ||
      name == "line_height" || name == "highlight_colors") {
    return primaryPane().getProperty(name);
  }
  return CodeView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
