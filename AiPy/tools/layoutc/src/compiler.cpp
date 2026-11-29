// 布局编译器：XML 读取器 + 词汇表映射 + 二进制写出。
//
// 两段结构：上面是「文本 → 节点树」，下面是「节点树 → AIPYLAY1 字节」。
// 中间那层（标签与属性的规范化）在 `vocabulary.cpp`。
#include "layoutc/compiler.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "layoutc/format.h"
#include "layoutc/vocabulary.h"

namespace layoutc {
namespace {

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

// ── 最小 XML 读取器 ──
//
// 只做一件事：把 `源代码 → 节点流`。属性值已经做完实体解码。
struct Attribute {
  std::string name;
  std::string value;
  // 属性自己的行号。
  //
  // 为什么不能沿用元素的起始行：长元素常写成多行（`<FrameLayout\n
  // backgroud="...">`），属性错误若报第 1 行，作者去第 1 行找 `backgroud`
  // 只会看到标签名。行号的作用是「直接跳到出问题那一处」，差一行它就失效。
  int line = 0;
};

struct Node {
  std::string name;
  std::vector<Attribute> attributes;
  std::vector<Node> children;
  // 元素的直接文本内容（拼接后去首尾空白）。只用来填 `text` 字段。
  std::string text;
  int line = 0;
};

class Reader {
 public:
  Reader(const std::string& source, const std::string& origin)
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
      const int attributeLine = line();
      std::string name = readName();
      if (name.empty()) {
        fail_at("元素 <" + node->name + "> 里读不出属性名");
        return false;
      }
      skipSpace();
      if (offset_ >= source_.size() || source_[offset_] != '=') {
        fail_at("属性 '" + name + "' 后面缺 '='");
        return false;
      }
      ++offset_;
      skipSpace();
      if (offset_ >= source_.size() ||
          (source_[offset_] != '"' && source_[offset_] != '\'')) {
        fail_at("属性 '" + name + "' 的值要用引号");
        return false;
      }
      const char quote = source_[offset_++];
      const std::size_t start = offset_;
      while (offset_ < source_.size() && source_[offset_] != quote) ++offset_;
      if (offset_ >= source_.size()) {
        fail_at("属性 '" + name + "' 的值没有结束引号");
        return false;
      }
      Attribute attribute;
      attribute.line = attributeLine;
      attribute.name = std::move(name);
      attribute.value = decode(source_.substr(start, offset_ - start));
      ++offset_;  // 引号
      node->attributes.push_back(std::move(attribute));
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
          fail_at("闭合标签是 </" + closing + ">，但打开的是 <" + node->name +
                  ">");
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

// ── 字符串池 ──
//
// 名字与字符串值全部去重：`padding_left` 在一份布局里出现几十次，每个节点
// 各存一遍是纯浪费，而且产物比对会随属性顺序抖动。
class StringPool {
 public:
  std::uint32_t intern(const std::string& text) {
    const auto found = index_.find(text);
    if (found != index_.end()) return found->second;
    const std::uint32_t id = static_cast<std::uint32_t>(strings_.size());
    strings_.push_back(text);
    index_[text] = id;
    return id;
  }

  const std::vector<std::string>& strings() const { return strings_; }

 private:
  std::vector<std::string> strings_;
  std::map<std::string, std::uint32_t> index_;
};

// ── 字节写出 ──

void writeU32(std::vector<std::uint8_t>* out, std::uint32_t value) {
  out->push_back(static_cast<std::uint8_t>(value & 0xFF));
  out->push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
  out->push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
  out->push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

void writeI64(std::vector<std::uint8_t>* out, std::int64_t value) {
  const std::uint64_t bits = static_cast<std::uint64_t>(value);
  for (int i = 0; i < 8; ++i) {
    out->push_back(static_cast<std::uint8_t>((bits >> (i * 8)) & 0xFF));
  }
}

void writeF64(std::vector<std::uint8_t>* out, double value) {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  for (int i = 0; i < 8; ++i) {
    out->push_back(static_cast<std::uint8_t>((bits >> (i * 8)) & 0xFF));
  }
}

void writeString(std::vector<std::uint8_t>* out, const std::string& text) {
  writeU32(out, static_cast<std::uint32_t>(text.size()));
  out->insert(out->end(), text.begin(), text.end());
}

// ── 值的解析 ──
//
// 类型由词汇表决定，所以这里没有「猜」：整数只有整数写法，布尔只认
// true/false/1/0/yes/no。写错就报错并指出行号——这正是把它挪到编译期的
// 意义所在。

bool parseInt(const std::string& text, std::int64_t* out) {
  if (text.empty()) return false;
  std::size_t i = 0;
  if (text[0] == '-' || text[0] == '+') ++i;
  if (i >= text.size()) return false;
  for (std::size_t at = i; at < text.size(); ++at) {
    if (!std::isdigit(static_cast<unsigned char>(text[at]))) return false;
  }
  *out = std::strtoll(text.c_str(), nullptr, 10);
  return true;
}

bool parseFloat(const std::string& text, double* out) {
  if (text.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0') return false;
  *out = value;
  return true;
}

bool parseBool(const std::string& text, bool* out) {
  if (text == "true" || text == "1" || text == "yes" || text == "on") {
    *out = true;
    return true;
  }
  if (text == "false" || text == "0" || text == "no" || text == "off") {
    *out = false;
    return true;
  }
  return false;
}

// 写一个节点：记录头（kind / text / attrCount）+ 属性 + childCount + 子树。
//
// 深度优先前序。为什么不做「孩子偏移表」：顺序读本来就是最便宜的部分，
// 多一张偏移表就多一个会写错的地方。
class Writer {
 public:
  std::uint32_t nodeCount = 0;
  std::string error;

  const std::vector<std::string>& strings() const { return pool_.strings(); }

  std::vector<std::uint8_t> takeNodes() { return std::move(nodes_); }

  bool writeNode(const Node& node, const std::string& origin, int depth) {
    const std::string where =
        origin + ":" + std::to_string(node.line) + ":";
    if (depth > kMaxDepth) {
      return fail(where, "布局嵌套超过 " + std::to_string(kMaxDepth) +
                             " 层（是不是少写了一个闭合标签）");
    }

    const char* kind = kindOfTag(node.name);
    if (kind == nullptr) {
      return fail(where, "不认识的标签 <" + node.name + ">（认得的：" +
                             tagNames() + "）");
    }

    // text：属性优先，没有属性时才用元素的直接文字内容。
    //
    // 为什么要在写节点头之前先找一遍：`text` 在格式里是节点头的一个字段，
    // 不是普通属性——这样运行期不必为「文字」这条最常用的属性查一次
    // 属性表。而「属性赢过文本节点」这个优先级必须在这里就决定。
    const std::string* textAttribute = nullptr;
    for (const Attribute& attribute : node.attributes) {
      if (attribute.name == "text") textAttribute = &attribute.value;
    }
    std::string textValue;
    if (textAttribute != nullptr) {
      textValue = *textAttribute;
    } else {
      textValue = trim(node.text);
    }

    ++nodeCount;
    writeU32(&nodes_, pool_.intern(kind));
    if (textValue.empty() && textAttribute == nullptr) {
      writeU32(&nodes_, kNoIndex);
    } else {
      writeU32(&nodes_, pool_.intern(textValue));
    }

    // 属性区：先占一个 count，写完之后回填。
    //
    // 为什么要回填：展开（`paddingHorizontal` → 两条）之后才知道条数，
    // 而条数在属性之前。多遍历一遍属性只为数个数是另一种做法，但那会让
    // 「哪些属性真的写下去了」有两处判断——回填只有一处。
    const std::size_t countAt = nodes_.size();
    writeU32(&nodes_, 0);
    std::uint32_t written = 0;
    for (const Attribute& attribute : node.attributes) {
      // 属性错误用**属性自己的行**：多行写法的元素上，报元素起始行会让作者
      // 去那一行找一个不在那里的名字。
      const std::string at =
          origin + ":" + std::to_string(attribute.line) + ":";
      AttributeSpec specs[2];
      const int expanded = expandAttribute(attribute.name, specs);
      if (expanded == 0) {
        return fail(at, "<" + node.name + "> 没有属性 '" + attribute.name +
                            "'（认得的：" + attributeNames() + "）");
      }
      for (int i = 0; i < expanded; ++i) {
        // text 已经进了节点头，属性区不再写一份——两处写同一个值，迟早有
        // 一天不一致。
        if (std::strcmp(specs[i].canonical, "text") == 0) continue;
        if (!writeValue(at, specs[i], attribute.value)) return false;
        ++written;
      }
    }
    patchU32(countAt, written);

    writeU32(&nodes_, static_cast<std::uint32_t>(node.children.size()));
    for (const Node& child : node.children) {
      if (!writeNode(child, origin, depth + 1)) return false;
    }
    return true;
  }

 private:
  bool fail(const std::string& where, const std::string& message) {
    if (error.empty()) error = where + " " + message;
    return false;
  }

  void patchU32(std::size_t at, std::uint32_t value) {
    nodes_[at + 0] = static_cast<std::uint8_t>(value & 0xFF);
    nodes_[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    nodes_[at + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    nodes_[at + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
  }

  // 一条属性：名字下标 + 类型标记 + 值。
  bool writeValue(const std::string& where, const AttributeSpec& spec,
                  const std::string& raw) {
    writeU32(&nodes_, pool_.intern(spec.canonical));
    nodes_.push_back(static_cast<std::uint8_t>(spec.type));
    switch (spec.type) {
      case ValueType::kString: {
        writeU32(&nodes_, pool_.intern(raw));
        return true;
      }
      case ValueType::kInt: {
        std::int64_t value = 0;
        if (!parseInt(raw, &value)) {
          return fail(where, std::string("属性 '") + spec.canonical +
                                 "' 需要整数，得到 '" + raw + "'");
        }
        writeI64(&nodes_, value);
        return true;
      }
      case ValueType::kFloat: {
        double value = 0.0;
        if (!parseFloat(raw, &value)) {
          return fail(where, std::string("属性 '") + spec.canonical +
                                 "' 需要数值，得到 '" + raw + "'");
        }
        writeF64(&nodes_, value);
        return true;
      }
      case ValueType::kBool: {
        bool value = false;
        if (!parseBool(raw, &value)) {
          return fail(where, std::string("属性 '") + spec.canonical +
                                 "' 需要布尔值（true/false），得到 '" + raw +
                                 "'");
        }
        nodes_.push_back(value ? 1 : 0);
        return true;
      }
      case ValueType::kStringList: {
        // 逗号分隔。空元素保留（`items="a,,c"` 是三行，中间那行是空字符串）
        // ——这在脚本侧本来就是这个语义，编译器不该悄悄改掉。
        std::vector<std::string> parts;
        std::size_t start = 0;
        for (;;) {
          const std::size_t comma = raw.find(',', start);
          parts.push_back(comma == std::string::npos
                              ? raw.substr(start)
                              : raw.substr(start, comma - start));
          if (comma == std::string::npos) break;
          start = comma + 1;
        }
        writeU32(&nodes_, static_cast<std::uint32_t>(parts.size()));
        for (const std::string& part : parts) {
          writeU32(&nodes_, pool_.intern(part));
        }
        return true;
      }
      case ValueType::kSize: {
        // 数字就存数字，否则存关键字。判断只有一道：整串是整数吗。
        //
        // 为什么不在运行期判断：那正是 `looksNumeric()` 干的事，而它必须
        // 与「属性期望什么」配套才知道该不该转——决策在这里做一次，运行期
        // 只是按标记取值。
        std::int64_t number = 0;
        if (parseInt(raw, &number)) {
          nodes_.push_back(0);  // 0 = 数字
          writeI64(&nodes_, number);
        } else {
          nodes_.push_back(1);  // 1 = 关键字（match / wrap）
          writeU32(&nodes_, pool_.intern(raw));
        }
        return true;
      }
    }
    return fail(where, "内部错误：未知的值类型");
  }

  StringPool pool_;
  std::vector<std::uint8_t> nodes_;
};

}  // namespace

bool compileLayout(const std::string& xml, const std::string& origin,
                   std::vector<std::uint8_t>* out, std::string* error) {
  const std::string label = origin.empty() ? "<layout>" : origin;
  Node root;
  Reader reader(xml, label);
  if (!reader.run(&root, error)) return false;

  Writer writer;
  if (!writer.writeNode(root, label, 0)) {
    *error = writer.error;
    return false;
  }

  std::vector<std::uint8_t> bytes;
  bytes.insert(bytes.end(), kLayoutMagic, kLayoutMagic + sizeof(kLayoutMagic));
  const std::vector<std::string>& strings = writer.strings();
  writeU32(&bytes, static_cast<std::uint32_t>(strings.size()));
  for (const std::string& text : strings) writeString(&bytes, text);
  writeU32(&bytes, writer.nodeCount);
  const std::vector<std::uint8_t> nodes = writer.takeNodes();
  bytes.insert(bytes.end(), nodes.begin(), nodes.end());
  *out = std::move(bytes);
  return true;
}

}  // namespace layoutc
