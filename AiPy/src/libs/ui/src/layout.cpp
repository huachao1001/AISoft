// 布局资源：把 XML 文本读成一棵 View 树。
//
// ── 与 AiUI / PyUI 的差别 ──
//
// 那两个都是**构建期把 XML 编成 C++**：`layoutgen` / `layoutc` 生成
// `new LinearLayout(...)` + 一串 setter，再注册成「名字 → 工厂」。它们换来
// 零解析开销，代价是每个布局都要过一次 C++ 编译器。
//
// AiPy 不能走那条路：铁律九明确「打包不编译 C++」，用户机器上只有
// `link.exe`。所以这里反过来——**XML 在打包期编成资源，运行时解析**。
//
// 解析开销值得吗？一次布局解析走的是几十个 `strcmp` 与一次建树，微秒级；
// 而它换来的能力是「改界面不用重新打包工具链」。对一个以脚本为主的项目，
// 这个方向是对的。
//
// ── 为什么不引入第三方 XML 库 ──
//
// 这里只需要一个受限子集：元素、属性、自闭合、注释、`<?xml?>` 声明、
// 文本节点（作为 `text` 属性）。没有命名空间、没有 DTD、没有实体引用。
// 为一个子集拖进一个完整解析器（几十 KB + 一堆和本项目无关的错误路径），
// 与 `json` 库自己做编解码是同一个判断。
//
// **不做「容错解析」**：格式错就报错并指出行号。那正是 XML 相对脚本建树
// 唯一真实的收益——错在哪个标签上，一眼看见。
#include "aipy/ui/layout.h"

#include "aipy/ui/ui.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace aipy {
namespace ui {
namespace {

// ── 最小 XML 读取器 ──
//
// 只做一件事：把 `源代码 → 节点流`。节点的属性值已经做完实体解码。
struct Attribute {
  std::string name;
  std::string value;
};

struct Node {
  std::string name;
  std::vector<Attribute> attributes;
  std::vector<Node> children;
  // 元素的直接文本内容（拼接后去首尾空白）。只用来填 `text` 属性。
  std::string text;
  int line = 0;
};

class Parser {
 public:
  Parser(const std::string& source, const std::string& origin)
      : source_(source), origin_(origin) {}

  bool run(Node* root, std::string* error) {
    // 跳过 BOM（编辑器「UTF-8 with BOM」会写 EF BB BF）。
    if (source_.size() >= 3 && static_cast<unsigned char>(source_[0]) == 0xEF &&
        static_cast<unsigned char>(source_[1]) == 0xBB &&
        static_cast<unsigned char>(source_[2]) == 0xBF) {
      offset_ = 3;
    }
    skipMisc();
    if (failed()) return fail(error);
    if (!starts_with("<")) {
      *error = where() + " 不是 XML：第一个非空字符必须 '<'";
      return false;
    }
    if (!parseElement(root)) return fail(error);
    skipMisc();
    if (failed()) return fail(error);
    if (offset_ < source_.size()) {
      fail_at("根元素之后还有内容（一个 XML 文件只能有一个根元素）");
      return fail(error);
    }
    return true;
  }

 private:
  bool failed() const { return !error_.empty(); }

  void fail_at(const std::string& message) {
    if (!error_.empty()) return;
    error_ = where() + " " + message;
  }

  bool fail(std::string* error) {
    *error = error_;
    return false;
  }

  // 1 基行号：报错要能直接对着编辑器找。
  int line() const {
    int count = 1;
    for (std::size_t i = 0; i < offset_ && i < source_.size(); ++i) {
      if (source_[i] == '\n') ++count;
    }
    return count;
  }

  std::string where() const {
    return origin_ + ":" + std::to_string(line()) + ":";
  }

  bool starts_with(const char* prefix) const {
    const std::size_t length = std::strlen(prefix);
    return source_.compare(offset_, length, prefix) == 0;
  }

  void skipSpace() {
    while (offset_ < source_.size() &&
           std::isspace(static_cast<unsigned char>(source_[offset_]))) {
      ++offset_;
    }
  }

  // 跳过空白、注释、`<?...?>`、`<!...>`。根元素前后与子元素之间都可能是它们。
  void skipMisc() {
    for (;;) {
      skipSpace();
      if (starts_with("<!--")) {
        const std::size_t end = source_.find("-->", offset_);
        if (end == std::string::npos) {
          fail_at("注释没有结束（缺 '-->'）");
          return;
        }
        offset_ = end + 3;
        continue;
      }
      if (starts_with("<?")) {
        const std::size_t end = source_.find("?>", offset_);
        if (end == std::string::npos) {
          fail_at("声明没有结束（缺 '?>'）");
          return;
        }
        offset_ = end + 2;
        continue;
      }
      // DOCTYPE 之类：整段跳过。本格式不认 DTD，但也不能因此报错——
      // 导出工具很爱加一行 DOCTYPE。
      if (starts_with("<!")) {
        const std::size_t end = source_.find('>', offset_);
        if (end == std::string::npos) {
          fail_at("声明没有结束（缺 '>'）");
          return;
        }
        offset_ = end + 1;
        continue;
      }
      return;
    }
  }

  static bool name_char(char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' ||
           ch == '-' || ch == '.' || ch == ':';
  }

  std::string readName() {
    const std::size_t start = offset_;
    while (offset_ < source_.size() && name_char(source_[offset_])) ++offset_;
    return source_.substr(start, offset_ - start);
  }

  // 实体解码：XML 里 `&lt;` `&amp;` `&quot;` `&apos;` 与数字引用。
  //
  // 为什么必须做：`text="a &amp; b"` 是作者唯一能写 `&` 的方式，不解码就是
  // 让界面上显示 `&amp;`——一个只在特定字符上出现的错误。
  std::string decode(const std::string& raw) const {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
      if (raw[i] != '&') {
        out.push_back(raw[i]);
        continue;
      }
      const std::size_t semicolon = raw.find(';', i);
      if (semicolon == std::string::npos || semicolon - i > 12) {
        // 不是实体（或者太长）：原样保留。不报错——`&` 在文本里是合法的
        // 字面量，只有后面跟着 `;` 的才可能是实体。
        out.push_back(raw[i]);
        continue;
      }
      const std::string entity = raw.substr(i + 1, semicolon - i - 1);
      if (entity == "lt") {
        out.push_back('<');
      } else if (entity == "gt") {
        out.push_back('>');
      } else if (entity == "amp") {
        out.push_back('&');
      } else if (entity == "quot") {
        out.push_back('"');
      } else if (entity == "apos") {
        out.push_back('\'');
      } else if (!entity.empty() && entity[0] == '#') {
        const bool hex = entity.size() > 1 &&
                         (entity[1] == 'x' || entity[1] == 'X');
        const long code = std::strtol(entity.c_str() + (hex ? 2 : 1), nullptr,
                                      hex ? 16 : 10);
        appendUtf8(&out, code > 0 ? code : 0xFFFD);
      } else {
        out.push_back(raw[i]);
        continue;
      }
      i = semicolon;
    }
    return out;
  }

  static void appendUtf8(std::string* out, long code) {
    if (code < 0x80) {
      out->push_back(static_cast<char>(code));
    } else if (code < 0x800) {
      out->push_back(static_cast<char>(0xC0 | (code >> 6)));
      out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
      out->push_back(static_cast<char>(0xE0 | (code >> 12)));
      out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (code >> 18)));
      out->push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
  }

  bool parseElement(Node* node) {
    node->line = line();
    if (offset_ >= source_.size() || source_[offset_] != '<') {
      fail_at("这里应该是一个元素");
      return false;
    }
    ++offset_;  // '<'
    node->name = readName();
    if (node->name.empty()) {
      fail_at("元素名是空的");
      return false;
    }

    // 属性
    for (;;) {
      skipSpace();
      if (offset_ >= source_.size()) {
        fail_at("元素 <" + node->name + "> 没有结束");
        return false;
      }
      if (source_[offset_] == '/') {
        ++offset_;
        if (offset_ >= source_.size() || source_[offset_] != '>') {
          fail_at("自闭合标签必须以 '/>' 结尾");
          return false;
        }
        ++offset_;
        return true;
      }
      if (source_[offset_] == '>') {
        ++offset_;
        break;
      }
      Attribute attribute;
      attribute.name = readName();
      if (attribute.name.empty()) {
        fail_at("元素 <" + node->name + "> 里读不出属性名");
        return false;
      }
      skipSpace();
      if (offset_ >= source_.size() || source_[offset_] != '=') {
        fail_at("属性 '" + attribute.name + "' 后面缺 '='");
        return false;
      }
      ++offset_;
      skipSpace();
      if (offset_ >= source_.size() ||
          (source_[offset_] != '"' && source_[offset_] != '\'')) {
        fail_at("属性 '" + attribute.name + "' 的值要用引号");
        return false;
      }
      const char quote = source_[offset_++];
      const std::size_t start = offset_;
      while (offset_ < source_.size() && source_[offset_] != quote) ++offset_;
      if (offset_ >= source_.size()) {
        fail_at("属性 '" + attribute.name + "' 的值没有结束引号");
        return false;
      }
      attribute.value = decode(source_.substr(start, offset_ - start));
      ++offset_;  // 引号
      node->attributes.push_back(attribute);
    }

    // 内容：子元素与文本节点
    for (;;) {
      if (offset_ >= source_.size()) {
        fail_at("元素 <" + node->name + "> 没有闭合");
        return false;
      }
      if (starts_with("</")) {
        offset_ += 2;
        const std::string closing = readName();
        skipSpace();
        if (offset_ >= source_.size() || source_[offset_] != '>') {
          fail_at("闭合标签 </" + closing + "> 缺 '>'");
          return false;
        }
        ++offset_;
        if (closing != node->name) {
          fail_at("闭合标签是 </" + closing + ">，但打开的是 <" + node->name + ">");
          return false;
        }
        return true;
      }
      if (starts_with("<!--")) {
        skipMisc();
        if (failed()) return false;
        continue;
      }
      if (starts_with("<![CDATA[")) {
        const std::size_t end = source_.find("]]>", offset_);
        if (end == std::string::npos) {
          fail_at("CDATA 没有结束（缺 ']]>'）");
          return false;
        }
        node->text += source_.substr(offset_ + 9, end - offset_ - 9);
        offset_ = end + 3;
        continue;
      }
      if (source_[offset_] == '<') {
        Node child;
        if (!parseElement(&child)) return false;
        node->children.push_back(std::move(child));
        continue;
      }
      // 文本节点：读到下一个 '<'。
      const std::size_t start = offset_;
      while (offset_ < source_.size() && source_[offset_] != '<') ++offset_;
      node->text += decode(source_.substr(start, offset_ - start));
    }
  }

  const std::string& source_;
  std::string origin_;
  std::size_t offset_ = 0;
  std::string error_;
};

// ── 标签名 → 控件 ──
//
// 名字按 Android 的习惯用大写开头（`LinearLayout` / `TextView`），因为写 XML
// 的人几乎都带着那个肌肉记忆。同时接受本库自己的小写名（`group` / `label`），
// **不引入第二套语义**——两个名字映射到同一个 `createView(kind)`。
//
// 为什么不做「任意类名都行」：拼错 `Linearlayout` 时，静默造出一个普通
// View 的症状是「布局不对」，而报错能直接指出是哪个标签。所以未知标签
// 一律报错并列出认得的名字。
struct Tag {
  const char* name;
  const char* kind;
};

const Tag kTags[] = {
    {"FrameLayout", "view"},  {"View", "view"},    {"Frame", "view"},
    {"LinearLayout", "group"}, {"GroupView", "group"}, {"Group", "group"},
    {"TextView", "label"},    {"Label", "label"},  {"Text", "label"},
    {"Button", "button"},     {"InputBox", "input"}, {"EditText", "input"},
    {"Input", "input"},
    // 现成的标题栏：标签名与 ui.title_bar() 同一个词。它只是个填好了
    // 默认值的 GroupView，所以 XML 里能直接写子节点（搜索框、菜单按钮）。
    {"TitleBar", "titlebar"}, {"titlebar", "titlebar"},
};

const char* kindOf(const std::string& name) {
  for (const Tag& tag : kTags) {
    if (name == tag.name) return tag.kind;
  }
  return nullptr;
}

std::string kindList() {
  std::string out;
  for (const Tag& tag : kTags) {
    if (!out.empty()) out += ", ";
    out += tag.name;
  }
  return out;
}

// 属性的键名映射：XML 里用 camelCase（Android/AiUI 的写法），
// `View::setProperty` 里用小写下划线（Python 的写法）。
//
// 两条都认，映射在这一处收敛。为什么不让 `setProperty` 同时认两种：那会
// 让每个属性有两个名字，而 `getProperty` 该返回哪个就成了一个问题——
// 一个属性只有一个真名，别名只属于「外部格式到真名」这一层。
const char* propertyOf(const std::string& name) {
  static const struct {
    const char* alias;
    const char* canonical;
  } kAliases[] = {
      {"textSize", "font_size"},      {"fontSize", "font_size"},
      {"font_size", "font_size"},     {"textAlign", "text_align"},
      {"text_align", "text_align"},   {"textColor", "foreground"},
      {"foreground", "foreground"},   {"background", "background"},
      {"borderColor", "border_color"}, {"border_color", "border_color"},
      {"borderWidth", "border_width"}, {"border_width", "border_width"},
      {"borderRadius", "border_radius"}, {"border_radius", "border_radius"},
      {"paddingLeft", "padding_left"}, {"padding_left", "padding_left"},
      {"paddingTop", "padding_top"},  {"padding_top", "padding_top"},
      {"paddingRight", "padding_right"}, {"padding_right", "padding_right"},
      {"paddingBottom", "padding_bottom"}, {"padding_bottom", "padding_bottom"},
      {"paddingHorizontal", ""},      {"paddingVertical", ""},
      {"marginLeft", "margin_left"},  {"margin_left", "margin_left"},
      {"marginTop", "margin_top"},    {"margin_top", "margin_top"},
      {"marginRight", "margin_right"}, {"margin_right", "margin_right"},
      {"marginBottom", "margin_bottom"}, {"margin_bottom", "margin_bottom"},
      {"minWidth", "min_width"},      {"min_width", "min_width"},
      {"minHeight", "min_height"},    {"min_height", "min_height"},
      {"align", "align"},             {"orientation", "orientation"},
      {"weight", "weight"},           {"width", "width"},
      {"height", "height"},           {"id", "id"},
      {"text", "text"},               {"visible", "visible"},
      {"enabled", "enabled"},         {"bold", "bold"},
      {"dragable", "dragable"},       {"resize", "resize"},
      {"role", "role"},               {"x", "x"},
      {"y", "y"},                     {"padding", "padding"},
      {"margin", "margin"},
      // ── 图标 ──
      {"icon", "icon"},               {"iconSize", "icon_size"},
      {"icon_size", "icon_size"},     {"iconGap", "icon_gap"},
      {"icon_gap", "icon_gap"},       {"iconPlacement", "icon_placement"},
      {"icon_placement", "icon_placement"},
      // ── TitleBar ──
      {"title", "title"},             {"showMinimize", "show_minimize"},
      {"show_minimize", "show_minimize"},
      {"showMaximize", "show_maximize"},
      {"show_maximize", "show_maximize"},
      {"showClose", "show_close"},     {"show_close", "show_close"},
      {"buttonWidth", "button_width"}, {"button_width", "button_width"},
  };
  for (const auto& entry : kAliases) {
    if (name == entry.alias) return entry.canonical;
  }
  return nullptr;
}

// 属性值：XML 里一切都是字符串。`width="match"` / `width="120"` / `bold="true"`
// 都要落成脚本里那种值。
//
// `View::setProperty` 本来就接受字符串（`sizeValue` 认 `"match"`、
// `colorFromValue` 认 `"#RRGGBB"`），所以这里只在**布尔**上需要翻译：
// `"false"` 这个非空字符串在 `toBool()` 里是 True。这是一个真实会踩的坑。
Value attributeValue(const std::string& name, const std::string& text) {
  if (name == "bold" || name == "visible" || name == "enabled" ||
      name == "dragable" || name == "show_minimize" ||
      name == "show_maximize" || name == "show_close") {
    if (text == "false" || text == "0" || text == "no") return Value(false);
    return Value(true);
  }
  return Value(text);
}

// 千分位无关的数字判断：`x="12"` 走整数，`weight="1.5"` 走浮点。
bool looksNumeric(const std::string& text, bool* isFloat) {
  if (text.empty()) return false;
  std::size_t i = 0;
  if (text[0] == '-' || text[0] == '+') ++i;
  bool dot = false;
  bool digit = false;
  for (; i < text.size(); ++i) {
    if (std::isdigit(static_cast<unsigned char>(text[i]))) {
      digit = true;
    } else if (text[i] == '.' && !dot) {
      dot = true;
    } else {
      return false;
    }
  }
  *isFloat = dot;
  return digit;
}

// 节点 → 视图。递归，因为树就是递归的。
ViewPtr buildNode(const Node& node, const std::string& origin,
                  std::string* error) {
  const char* kind = kindOf(node.name);
  if (kind == nullptr) {
    *error = origin + ":" + std::to_string(node.line) + ": 不认识的标签 <" +
             node.name + ">（认得的：" + kindList() + "）";
    return ViewPtr();
  }
  ViewPtr view = createView(kind);
  if (!view) {
    *error = origin + ": 造不出控件 " + kind;
    return ViewPtr();
  }

  // 文本：属性优先，没有属性时用元素的直接文字内容。
  // `<TextView text="hi"/>` 与 `<TextView>hi</TextView>` 等价——后者对长
  // 文案更好写（不用在引号里塞换行转义）。
  bool sawText = false;

  for (const Attribute& attribute : node.attributes) {
    const char* canonical = propertyOf(attribute.name);
    if (canonical == nullptr) {
      // 未知属性报错：拼错 `backgroud` 的正确症状是「加载时就说这个属性
      // 不认识」，而不是界面上少一块底色。
      *error = origin + ":" + std::to_string(node.line) + ": <" + node.name +
               "> 没有属性 '" + attribute.name + "'";
      return ViewPtr();
    }
    if (canonical[0] == '\0') {
      // paddingHorizontal / paddingVertical：两边的简写。这里直接展开成
      // 两个属性，而不是让 setProperty 多认两个名字——简写属于外部格式。
      const char* first = attribute.name == "paddingHorizontal" ? "padding_left"
                                                                : "padding_top";
      const char* second = attribute.name == "paddingHorizontal"
                               ? "padding_right"
                               : "padding_bottom";
      view->setProperty(first, Value(attribute.value));
      view->setProperty(second, Value(attribute.value));
      continue;
    }
    if (std::strcmp(canonical, "text") == 0) sawText = true;

    // 字符串型属性：这些字段本来就吃字符串，交给 setProperty 自己解释
    // （`sizeValue` 认 "match"、`colorFromValue` 认 "#RRGGBB"）。
    const bool textual =
        std::strcmp(canonical, "text") == 0 ||
        std::strcmp(canonical, "id") == 0 ||
        std::strcmp(canonical, "background") == 0 ||
        std::strcmp(canonical, "foreground") == 0 ||
        std::strcmp(canonical, "border_color") == 0 ||
        std::strcmp(canonical, "resize") == 0 ||
        std::strcmp(canonical, "role") == 0 ||
        std::strcmp(canonical, "align") == 0 ||
        std::strcmp(canonical, "orientation") == 0;

    bool isFloat = false;
    if (!textual && looksNumeric(attribute.value, &isFloat)) {
      // 数字走真正的数值：`weight="1.5"` 必须是浮点，`width="120"` 必须是
      // 整数。让 `toFloat` 从字符串里转也行，但那样读回来是字符串，而
      // 属性的契约是「数值就是数值」。
      if (isFloat) {
        view->setProperty(
            canonical, Value(std::strtod(attribute.value.c_str(), nullptr)));
      } else {
        view->setProperty(
            canonical,
            Value(static_cast<long long>(
                std::strtoll(attribute.value.c_str(), nullptr, 10))));
      }
      continue;
    }
    view->setProperty(canonical, attributeValue(canonical, attribute.value));
  }

  if (!sawText) {
    // 去首尾空白，但保留内部换行：多行文案只能靠子文本节点写。
    const std::string text = trim(node.text);
    if (!text.empty()) {
      // <TitleBar>我的应用</TitleBar> 写的是**标题**而不是控件文字：
      // 标题栏自己不画字（它交给子标签），所以 	ext 在这里没有意义。
      if (kind == std::string("titlebar")) {
        view->setProperty("title", Value(text));
      } else {
        view->text = text;
      }
    }
  }

  for (const Node& child : node.children) {
    ViewPtr built = buildNode(child, origin, error);
    if (!built) return ViewPtr();
    view->add(built);
  }
  return view;
}

}  // namespace

// ── 公开接口 ──

bool parseLayout(const std::string& xml, const std::string& origin,
                 ViewPtr* root, std::string* error) {
  if (root == nullptr) return false;
  Node node;
  Parser parser(xml, origin.empty() ? "<layout>" : origin);
  if (!parser.run(&node, error)) return false;

  ViewPtr built = buildNode(node, origin, error);
  if (!built) return false;
  *root = built;
  return true;
}

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

}  // namespace ui
}  // namespace aipy
