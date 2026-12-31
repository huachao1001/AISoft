#include "aipy/ui/ui.h"
#include "core/mini_regex.h"
#include "core/scrollbar.h"
#include "platform/native.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aipy {
namespace ui {
namespace {

constexpr std::size_t kTokenKindCount = 17;
constexpr std::size_t kNoLineIndex = static_cast<std::size_t>(-1);
// 可视区之外多保留几行，滚动一小段时不立刻重新排版；缓存总量仍被
// `可视行数 + 2 * kLineCacheOverscan` 顶住，与文件总行数无关。
constexpr std::size_t kLineCacheOverscan = 8;
constexpr std::size_t kLineCacheMinCapacity = 48;
// 分词状态检查点间隔：块注释/多行字符串跨行时，从最近检查点向后扫最多
// 这么多行就能得到目标行的起始状态；检查点数量是 O(行数 / stride)。
constexpr std::size_t kTokenCheckpointStride = 64;

enum class TokenKind : std::uint8_t {
  plain = 0,
  keyword,
  type,
  function,
  string,
  number,
  comment,
  op,
  punctuation,
  property,
  tag,
  attribute,
  variable,
  constant,
  preprocessor,
  decorator,
  builtin,
};

const char* const kTokenKindNames[kTokenKindCount] = {
    "plain",    "keyword", "type",     "function", "string",    "number",
    "comment",  "operator", "punctuation", "property", "tag",    "attribute",
    "variable", "constant", "preprocessor", "decorator", "builtin"};

std::size_t tokenIndex(TokenKind kind) {
  return static_cast<std::size_t>(kind);
}

bool tokenKindFromName(const std::string& name, TokenKind* out) {
  for (std::size_t i = 0; i < kTokenKindCount; ++i) {
    if (name == kTokenKindNames[i]) {
      *out = static_cast<TokenKind>(i);
      return true;
    }
  }
  if (name == "operators") {
    *out = TokenKind::op;
    return true;
  }
  return false;
}

std::string lowerAscii(const std::string& raw) {
  std::string out = raw;
  for (char& ch : out) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return out;
}

std::vector<std::string> splitWords(const char* text) {
  std::vector<std::string> out;
  if (text == nullptr) return out;
  std::string word;
  for (const char* p = text; *p != '\0'; ++p) {
    if (std::isspace(static_cast<unsigned char>(*p))) {
      if (!word.empty()) {
        out.push_back(word);
        word.clear();
      }
    } else {
      word.push_back(*p);
    }
  }
  if (!word.empty()) out.push_back(word);
  return out;
}

std::string normalizeLanguageId(const std::string& raw) {
  std::string id = lowerAscii(raw);
  while (!id.empty() && std::isspace(static_cast<unsigned char>(id.back()))) {
    id.pop_back();
  }
  std::size_t begin = 0;
  while (begin < id.size() &&
         std::isspace(static_cast<unsigned char>(id[begin]))) {
    ++begin;
  }
  if (begin > 0) id.erase(0, begin);
  if (id == "py" || id == "python3" || id == "pyw") return "python";
  if (id == "js" || id == "jsx" || id == "node" || id == "mjs" ||
      id == "cjs") {
    return "javascript";
  }
  if (id == "ts" || id == "tsx") return "typescript";
  if (id == "c++" || id == "cxx" || id == "cc" || id == "hpp") return "cpp";
  if (id == "cs") return "csharp";
  if (id == "sh" || id == "bash" || id == "zsh" || id == "shellscript") {
    return "shell";
  }
  if (id == "bat" || id == "cmd" || id == "batchfile") return "batch";
  if (id == "ps1" || id == "pwsh" || id == "ps") return "powershell";
  if (id == "md") return "markdown";
  if (id == "yml") return "yaml";
  if (id == "htm" || id == "vue" || id == "svelte") return "html";
  if (id == "svg" || id == "xhtml" || id == "xaml" || id == "plist" ||
      id == "csproj" || id == "props" || id == "targets" || id == "xsl" ||
      id == "xslt") {
    return "xml";
  }
  if (id == "scss" || id == "less") return "css";
  if (id == "golang") return "go";
  if (id == "rs") return "rust";
  if (id == "kt" || id == "kts") return "kotlin";
  if (id == "rb") return "ruby";
  if (id == "jsonc") return "json";
  if (id == "mts" || id == "cts") return "typescript";
  if (id == "gradle" || id == "jenkinsfile") return "groovy";
  if (id == "pl" || id == "pm" || id == "perl5") return "perl";
  if (id == "rscript") return "r";
  if (id == "octave") return "matlab";
  if (id == "objective-c" || id == "objectivec" || id == "objc" ||
      id == "mm") {
    return "objectivec";
  }
  if (id == "docker") return "dockerfile";
  if (id == "make" || id == "mk" || id == "gnumakefile") return "makefile";
  if (id == "cmakelists" || id == "cmakelists.txt") return "cmake";
  if (id == "gql") return "graphql";
  if (id == "proto") return "protobuf";
  if (id == "nginxconf" || id == "nginx.conf") return "nginx";
  if (id == "asm" || id == "s") return "assembly";
  if (id == "sol") return "solidity";
  if (id == "jl") return "julia";
  if (id == "hs" || id == "lhs") return "haskell";
  if (id == "ex" || id == "exs") return "elixir";
  if (id == "erl" || id == "hrl") return "erlang";
  if (id == "sc") return "scala";
  if (id == "txt" || id == "text" || id == "plain" || id.empty()) {
    return "plaintext";
  }
  return id;
}

std::string normalizeNewlines(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const char ch = raw[i];
    if (ch == '\r') {
      if (i + 1 < raw.size() && raw[i + 1] == '\n') ++i;
      out.push_back('\n');
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::size_t utf8Next(const std::string& text, std::size_t from) {
  if (from >= text.size()) return text.size();
  std::size_t at = from + 1;
  while (at < text.size() &&
         (static_cast<unsigned char>(text[at]) & 0xC0u) == 0x80u) {
    ++at;
  }
  return at;
}

std::size_t utf8Prev(const std::string& text, std::size_t from) {
  if (from == 0) return 0;
  std::size_t at = std::min(from, text.size()) - 1;
  while (at > 0 &&
         (static_cast<unsigned char>(text[at]) & 0xC0u) == 0x80u) {
    --at;
  }
  return at;
}

void decodeUtf8(const std::string& text, std::size_t at, int* codepoint,
                std::size_t* length) {
  const std::size_t left = text.size() - at;
  if (left == 0) {
    *codepoint = 0;
    *length = 0;
    return;
  }
  const unsigned char b0 = static_cast<unsigned char>(text[at]);
  if (b0 < 0x80u) {
    *codepoint = b0;
    *length = 1;
    return;
  }
  int need = 1;
  int value = b0 & 0x1Fu;
  if ((b0 & 0xE0u) == 0xC0u) {
    need = 2;
    value = b0 & 0x1Fu;
  } else if ((b0 & 0xF0u) == 0xE0u) {
    need = 3;
    value = b0 & 0x0Fu;
  } else if ((b0 & 0xF8u) == 0xF0u) {
    need = 4;
    value = b0 & 0x07u;
  } else {
    *codepoint = b0;
    *length = 1;
    return;
  }
  if (static_cast<std::size_t>(need) > left) {
    *codepoint = b0;
    *length = 1;
    return;
  }
  for (int i = 1; i < need; ++i) {
    const unsigned char bx = static_cast<unsigned char>(text[at + i]);
    if ((bx & 0xC0u) != 0x80u) {
      *codepoint = b0;
      *length = 1;
      return;
    }
    value = (value << 6) | (bx & 0x3Fu);
  }
  *codepoint = value;
  *length = static_cast<std::size_t>(need);
}

bool isWordStart(int cp) {
  if (cp >= 0x80) return true;
  return cp == '_' || std::isalpha(static_cast<unsigned char>(cp)) != 0;
}

bool isWordChar(int cp) {
  if (cp >= 0x80) return true;
  return cp == '_' || std::isalnum(static_cast<unsigned char>(cp)) != 0;
}

bool isSpaceByte(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

int hexValue(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

std::size_t prevNonspace(const std::string& text, std::size_t pos) {
  std::size_t at = pos;
  while (at > 0 && isSpaceByte(text[at - 1])) --at;
  return at;
}

std::size_t nextNonspace(const std::string& text, std::size_t pos) {
  std::size_t at = pos;
  while (at < text.size() && isSpaceByte(text[at])) ++at;
  return at;
}

bool matchAt(const std::string& text, std::size_t pos, const std::string& needle,
             bool caseInsensitive) {
  if (needle.empty() || pos + needle.size() > text.size()) return false;
  if (!caseInsensitive) {
    return text.compare(pos, needle.size(), needle) == 0;
  }
  for (std::size_t i = 0; i < needle.size(); ++i) {
    const char a = static_cast<char>(
        std::tolower(static_cast<unsigned char>(text[pos + i])));
    const char b = static_cast<char>(
        std::tolower(static_cast<unsigned char>(needle[i])));
    if (a != b) return false;
  }
  return true;
}

Color defaultTokenColor(TokenKind kind) {
  // VS Code Light+ 默认浅色配色：白底高对比，关键字蓝、字符串暗红、
  // 数字青绿、注释绿、函数橄榄棕、类型青蓝、变量藏蓝。
  switch (kind) {
    case TokenKind::plain: return 0xFF1F2328;
    case TokenKind::keyword: return 0xFF0000FF;
    case TokenKind::type: return 0xFF267F99;
    case TokenKind::function: return 0xFF795E26;
    case TokenKind::string: return 0xFFA31515;
    case TokenKind::number: return 0xFF098658;
    case TokenKind::comment: return 0xFF008000;
    case TokenKind::op: return 0xFF1F2328;
    case TokenKind::punctuation: return 0xFF1F2328;
    case TokenKind::property: return 0xFF0451A5;
    case TokenKind::tag: return 0xFF800000;
    case TokenKind::attribute: return 0xFFE50000;
    case TokenKind::variable: return 0xFF001080;
    case TokenKind::constant: return 0xFF0070C1;
    case TokenKind::preprocessor: return 0xFFAF00DB;
    case TokenKind::decorator: return 0xFF795E26;
    case TokenKind::builtin: return 0xFF795E26;
  }
  return 0xFF1F2328;
}

// ── 轻量正则引擎 ──
//
// 语言配置用正则描述关键字/注释/字符串等片段，但 ui 库禁止引入 std::regex
// （重量级 STL，会让产物膨胀几十 KB，见 AGENTS.md 铁律）。这里实现一个
// Thompson NFA 子集：字面量、`.`、字符类、分组、分支、量词、^/$ 与 \b。
// 足够覆盖语法高亮，且不会回溯爆炸。
// ── 极简 JSON 解析（只服务语言配置文件）──
struct JsonValue {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool boolean = false;
  double number = 0.0;
  std::string str;
  std::vector<JsonValue> items;
  std::vector<std::pair<std::string, JsonValue>> fields;

  const JsonValue* get(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& entry : fields) {
      if (entry.first == key) return &entry.second;
    }
    return nullptr;
  }
};

class JsonReader {
 public:
  explicit JsonReader(const std::string& text) : text_(text) {}

  bool parse(JsonValue* out) {
    skipSpace();
    if (!parseValue(out)) return false;
    skipSpace();
    return pos_ == text_.size();
  }

 private:
  const std::string& text_;
  std::size_t pos_ = 0;

  void skipSpace() {
    while (pos_ < text_.size() &&
           std::isspace(static_cast<unsigned char>(text_[pos_]))) {
      ++pos_;
    }
  }

  bool parseValue(JsonValue* out) {
    skipSpace();
    if (pos_ >= text_.size()) return false;
    const char ch = text_[pos_];
    if (ch == '{') return parseObject(out);
    if (ch == '[') return parseArray(out);
    if (ch == '"') {
      out->type = JsonValue::Type::String;
      return parseString(&out->str);
    }
    if (ch == 't' && text_.compare(pos_, 4, "true") == 0) {
      pos_ += 4;
      out->type = JsonValue::Type::Bool;
      out->boolean = true;
      return true;
    }
    if (ch == 'f' && text_.compare(pos_, 5, "false") == 0) {
      pos_ += 5;
      out->type = JsonValue::Type::Bool;
      out->boolean = false;
      return true;
    }
    if (ch == 'n' && text_.compare(pos_, 4, "null") == 0) {
      pos_ += 4;
      out->type = JsonValue::Type::Null;
      return true;
    }
    if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
      const std::size_t begin = pos_;
      while (pos_ < text_.size() &&
             (std::isdigit(static_cast<unsigned char>(text_[pos_])) ||
              text_[pos_] == '-' || text_[pos_] == '+' || text_[pos_] == '.' ||
              text_[pos_] == 'e' || text_[pos_] == 'E')) {
        ++pos_;
      }
      out->type = JsonValue::Type::Number;
      out->number = std::atof(text_.substr(begin, pos_ - begin).c_str());
      return true;
    }
    return false;
  }

  bool parseString(std::string* out) {
    if (pos_ >= text_.size() || text_[pos_] != '"') return false;
    ++pos_;
    out->clear();
    while (pos_ < text_.size()) {
      char ch = text_[pos_++];
      if (ch == '"') return true;
      if (ch != '\\') {
        out->push_back(ch);
        continue;
      }
      if (pos_ >= text_.size()) return false;
      char esc = text_[pos_++];
      switch (esc) {
        case '"': out->push_back('"'); break;
        case '\\': out->push_back('\\'); break;
        case '/': out->push_back('/'); break;
        case 'b': out->push_back('\b'); break;
        case 'f': out->push_back('\f'); break;
        case 'n': out->push_back('\n'); break;
        case 'r': out->push_back('\r'); break;
        case 't': out->push_back('\t'); break;
        case 'u': {
          if (pos_ + 4 > text_.size()) return false;
          int code = 0;
          for (int i = 0; i < 4; ++i) {
            const int h = hexValue(text_[pos_ + i]);
            if (h < 0) return false;
            code = (code << 4) | h;
          }
          pos_ += 4;
          if (code < 0x80) {
            out->push_back(static_cast<char>(code));
          } else if (code < 0x800) {
            out->push_back(static_cast<char>(0xC0 | (code >> 6)));
            out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
          } else {
            out->push_back(static_cast<char>(0xE0 | (code >> 12)));
            out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
          }
          break;
        }
        default:
          out->push_back(esc);
          break;
      }
    }
    return false;
  }

  bool parseArray(JsonValue* out) {
    ++pos_;
    out->type = JsonValue::Type::Array;
    out->items.clear();
    skipSpace();
    if (pos_ < text_.size() && text_[pos_] == ']') {
      ++pos_;
      return true;
    }
    while (pos_ < text_.size()) {
      JsonValue item;
      if (!parseValue(&item)) return false;
      out->items.push_back(std::move(item));
      skipSpace();
      if (pos_ < text_.size() && text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (pos_ < text_.size() && text_[pos_] == ']') {
        ++pos_;
        return true;
      }
      return false;
    }
    return false;
  }

  bool parseObject(JsonValue* out) {
    ++pos_;
    out->type = JsonValue::Type::Object;
    out->fields.clear();
    skipSpace();
    if (pos_ < text_.size() && text_[pos_] == '}') {
      ++pos_;
      return true;
    }
    while (pos_ < text_.size()) {
      skipSpace();
      std::string key;
      if (!parseString(&key)) return false;
      skipSpace();
      if (pos_ >= text_.size() || text_[pos_] != ':') return false;
      ++pos_;
      JsonValue value;
      if (!parseValue(&value)) return false;
      out->fields.push_back(std::make_pair(std::move(key), std::move(value)));
      skipSpace();
      if (pos_ < text_.size() && text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (pos_ < text_.size() && text_[pos_] == '}') {
        ++pos_;
        return true;
      }
      return false;
    }
    return false;
  }
};

Color parseConfigColor(const std::string& raw) {
  std::string text = raw;
  if (!text.empty() && text[0] == '#') text.erase(0, 1);
  if (text.size() == 6) {
    const unsigned long long value = std::strtoull(text.c_str(), nullptr, 16);
    return 0xFF000000ULL | static_cast<Color>(value & 0xFFFFFFULL);
  }
  if (text.size() == 8) {
    const unsigned long long value = std::strtoull(text.c_str(), nullptr, 16);
    return static_cast<Color>(value & 0xFFFFFFFFULL);
  }
  return kNoColor;
}

struct HighlightRule {
  std::string type;
  std::string pattern;
  std::string endPattern;
  TokenKind kind = TokenKind::plain;
  Color color = kNoColor;
  bool hasColor = false;
  MiniRegex regex;
  MiniRegex endRegex;
  bool multiline = false;
  bool valid = false;
};

// 一种语言 = 一组正则规则 + 可选的展示样式（字号/粗体/行高/行号/只读/高亮）。
// C++ 不再认识任何具体语言：关键字、注释、字符串等全部由配置里的正则描述。
struct LanguageSpec {
  std::string id;
  std::string base;
  bool caseInsensitive = false;
  bool hasFontSize = false;
  int fontSize = 14;
  bool hasBold = false;
  bool bold = false;
  bool hasLineHeight = false;
  int lineHeight = 0;
  bool hasLineNumbers = false;
  bool lineNumbers = true;
  bool hasReadOnly = false;
  bool readOnly = false;
  bool hasHighlight = false;
  bool highlight = true;
  std::vector<HighlightRule> rules;
};

bool jsonBool(const JsonValue& root, const char* key, bool* out) {
  const JsonValue* v = root.get(key);
  if (v == nullptr || v->type != JsonValue::Type::Bool) return false;
  *out = v->boolean;
  return true;
}

bool jsonInt(const JsonValue& root, const char* key, int* out) {
  const JsonValue* v = root.get(key);
  if (v == nullptr || v->type != JsonValue::Type::Number) return false;
  *out = static_cast<int>(v->number);
  return true;
}

bool compileRule(const std::string& pattern, const std::string& endPattern,
                 const std::string& type, const std::string& colorText,
                 bool ignoreCase, HighlightRule* rule) {
  if (rule == nullptr || pattern.empty()) return false;
  HighlightRule parsed;
  parsed.type = type;
  parsed.pattern = pattern;
  parsed.endPattern = endPattern;
  if (!parsed.type.empty()) {
    if (!tokenKindFromName(parsed.type, &parsed.kind)) {
      parsed.kind = parsed.type == "selector" ? TokenKind::tag
                                               : TokenKind::plain;
    }
  }
  if (!colorText.empty()) {
    parsed.color = parseConfigColor(colorText);
    parsed.hasColor = parsed.color != kNoColor;
  }
  if (!parsed.regex.compile(pattern, ignoreCase)) return false;
  parsed.valid = true;
  if (!endPattern.empty()) {
    if (!parsed.endRegex.compile(endPattern, ignoreCase)) return false;
    parsed.multiline = true;
  }
  *rule = std::move(parsed);
  return true;
}

bool parseLanguageConfig(const std::string& id, const std::string& json,
                         LanguageSpec* spec) {
  if (spec == nullptr) return false;
  JsonValue root;
  JsonReader reader(json);
  if (!reader.parse(&root) || root.type != JsonValue::Type::Object) {
    return false;
  }
  *spec = LanguageSpec();
  spec->id = id;
  if (const JsonValue* idValue = root.get("id")) {
    if (idValue->type == JsonValue::Type::String &&
        !idValue->str.empty()) {
      const std::string parsedId = normalizeLanguageId(idValue->str);
      if (!parsedId.empty()) spec->id = parsedId;
    }
  }
  bool flag = false;
  if (jsonBool(root, "ignore_case", &flag)) spec->caseInsensitive = flag;
  int number = 0;
  if (jsonInt(root, "font_size", &number) && number > 0) {
    spec->hasFontSize = true;
    spec->fontSize = number;
  }
  if (jsonBool(root, "bold", &flag)) {
    spec->hasBold = true;
    spec->bold = flag;
  }
  if (jsonInt(root, "line_height", &number) && number >= 0) {
    spec->hasLineHeight = true;
    spec->lineHeight = number;
  }
  if (jsonBool(root, "line_numbers", &flag)) {
    spec->hasLineNumbers = true;
    spec->lineNumbers = flag;
  }
  if (jsonBool(root, "read_only", &flag)) {
    spec->hasReadOnly = true;
    spec->readOnly = flag;
  }
  if (jsonBool(root, "highlight", &flag)) {
    spec->hasHighlight = true;
    spec->highlight = flag;
  }
  const JsonValue* rules = root.get("rules");
  if (rules != nullptr && rules->type == JsonValue::Type::Array) {
    for (const JsonValue& item : rules->items) {
      if (item.type != JsonValue::Type::Object) continue;
      const JsonValue* regexValue = item.get("regex");
      if (regexValue == nullptr ||
          regexValue->type != JsonValue::Type::String) {
        continue;
      }
      std::string type;
      std::string endPattern;
      std::string color;
      if (const JsonValue* v = item.get("type")) {
        if (v->type == JsonValue::Type::String) type = v->str;
      }
      if (const JsonValue* v = item.get("end")) {
        if (v->type == JsonValue::Type::String) endPattern = v->str;
      }
      if (const JsonValue* v = item.get("color")) {
        if (v->type == JsonValue::Type::String) color = v->str;
      }
      HighlightRule rule;
      if (compileRule(regexValue->str, endPattern, type, color,
                      spec->caseInsensitive, &rule)) {
        spec->rules.push_back(std::move(rule));
      }
    }
  }
  return true;
}

const std::vector<std::pair<const char*, const char*>>& embeddedLangConfigs() {
  static const std::vector<std::pair<const char*, const char*>> configs = {
#include "code_editor_languages.inc"
  };
  return configs;
}

struct Token {
  std::size_t rawStart = 0;
  std::size_t rawEnd = 0;
  std::size_t dispStart = 0;
  std::size_t dispEnd = 0;
  TokenKind kind = TokenKind::plain;
  Color color = kNoColor;
};

struct TokenState {
  int mode = 0;
  int blockIndex = 0;
  std::string stringEnd;
};

// 只给当前可视区（加少量 overscan）用的行对象。素材复用同一个 Line，
// 字符串/向量 clear 后保留容量，滚出视口的行由后面的行回收覆盖。
// 超长行只保存分段的起始字节、制表列与像素位置。命中测试和绘制
// 都使用同一段布局，原始文档的字节位置、行号和复制内容保持不变。
constexpr std::size_t kLongLineBytes = 4096;
constexpr std::size_t kChunkBytes = 512;
struct LineChunk {
  std::size_t byte;
  std::size_t column;
  int x;
};

struct Line {
  std::vector<LineChunk> chunks;
  std::size_t docStart = 0;
  std::string raw;
  std::string display;
  bool hasNewline = false;
  std::vector<std::size_t> dispBoundaryBytes;
  std::vector<std::size_t> displayToRaw;
  std::vector<std::size_t> rawToDisp;
  bool offsetsValid = false;
  std::vector<int> offsets;
  int width = 0;
  std::vector<Token> tokens;
  bool tokensValid = false;
  TokenState tokensStartState;
  TokenState tokensEndState;

  std::size_t displayChars() const {
    return displayToRaw.empty() ? 0 : displayToRaw.size() - 1;
  }
};

struct LineSlot {
  std::size_t index = kNoLineIndex;
  std::size_t lastUse = 0;
  Line line;
};

struct Palette {
  std::array<Color, kTokenKindCount> tokens{};
  Color lineNumber = 0xFF237893;
  Color activeLineNumber = 0xFF0B216F;
  Color gutter = 0xFFFFFFFF;
  Color activeLine = 0xFFF7F7F7;
  Color selection = 0xFFADD6FF;
  Color caret = 0xFF1F2328;
  Color scrollTrack = 0xFFF7F7F7;
  Color scrollThumb = 0xFFC8C8C8;
};

Palette makePalette(const Value& overrides) {
  Palette palette;
  for (std::size_t i = 0; i < kTokenKindCount; ++i) {
    palette.tokens[i] = defaultTokenColor(static_cast<TokenKind>(i));
  }
  if (!overrides.isDict()) return palette;
  const Value::List& keys = overrides.dictKeys();
  const Value::List& values = overrides.dictValues();
  for (std::size_t i = 0; i < keys.size() && i < values.size(); ++i) {
    const std::string key = keys[i].toString();
    const Color color = colorFromValue(values[i]);
    if (color == kNoColor) continue;
    TokenKind kind = TokenKind::plain;
    if (tokenKindFromName(key, &kind)) {
      palette.tokens[tokenIndex(kind)] = color;
    } else if (key == "line_number") {
      palette.lineNumber = color;
    } else if (key == "active_line_number") {
      palette.activeLineNumber = color;
    } else if (key == "gutter") {
      palette.gutter = color;
    } else if (key == "active_line" || key == "line_highlight") {
      palette.activeLine = color;
    } else if (key == "selection") {
      palette.selection = color;
    } else if (key == "caret") {
      palette.caret = color;
    } else if (key == "scroll_track") {
      palette.scrollTrack = color;
    } else if (key == "scroll_thumb") {
      palette.scrollThumb = color;
    }
  }
  return palette;
}

}  // namespace
}  // namespace ui
}  // namespace aipy

namespace aipy {
namespace ui {

struct CodeEditor::Impl {
  enum class Drag { none, select, vThumb, hThumb };
  CodeEditor* owner = nullptr;
  mutable std::unordered_map<std::string, LanguageSpec> builtins;
  std::unordered_map<std::string, LanguageSpec> custom;
  std::vector<std::string> builtinOrder;
  mutable std::unordered_map<std::string, std::string> embeddedJson;
  mutable LanguageSpec fallback;
  // 行索引只存每行起始字节偏移（8 字节/行），不复制行文本，也不为每行
  // 建映射表/高亮 token。真正的内容与布局只在 LineSlot 池里按需生成。
  mutable std::vector<std::size_t> lineStarts;
  // 仅在差异对比中指定原始行到显示行的映射。占位行不进入原文、选区或分词缓存。
  std::vector<int> displayRows;
  int displayCount = 0;
  int displayRow(std::size_t line) const {
    return line < displayRows.size() ? displayRows[line] : static_cast<int>(line);
  }
  int lineAtRow(int row) const {
    if (displayRows.empty()) return row;
    return static_cast<int>(std::lower_bound(displayRows.begin(), displayRows.end(), row)
                            - displayRows.begin());
  }
  mutable std::vector<LineSlot> linePool;
  mutable std::unordered_map<std::size_t, std::size_t> lineSlots;
  mutable std::size_t lineUseTick = 0;
  mutable std::size_t frameFirst = 0;
  mutable std::size_t frameLast = kNoLineIndex;
  mutable std::size_t renderedFirst = kNoLineIndex;
  mutable std::size_t renderedLast = kNoLineIndex;
  mutable std::size_t recycledLines = 0;
  mutable std::map<std::size_t, TokenState> tokenCheckpoints;
  mutable bool linesDirty = true;
  mutable bool maxLineWidthValid = false;
  mutable int maxLineWidth = 0;
  int scrollValue = 0;
  int scrollXValue = 0;
  std::size_t caretPos = 0;
  std::size_t selectBegin = 0;
  std::size_t selectEnd = 0;
  std::size_t lastAnchor = 0;
  bool selecting = false;
  Drag drag = Drag::none;
  int dragGrab = 0;
  int desiredCol = -1;
  ScrollBarStyle scrollStyle;
  ScrollBarState scrollBar;

  explicit Impl(CodeEditor* editor);
  int px(int design) const;
  int fontPx() const;
  int linePx() const;
  int topPad() const;
  int rightPad() const;
  int barThickness() const;
  int barHitZone() const;
  int lineCount() const;
  int numberArea() const;
  int gutterDivider() const;
  int textLeft() const;
  int contentHeight() const;
  int maxScroll() const;
  int maxScrollX() const;
  void ensureLines() const;
  void resetLineCache() const;
  bool lineBounds(std::size_t index, std::size_t* start, std::size_t* end,
                  bool* hasNewline) const;
  void fillLine(Line& line, std::size_t index) const;
  void expandLine(Line& line, std::size_t col) const;
  void measureLineOffsets(Line& line) const;
  void layoutChunk(const Line& line, std::size_t index, Line& part) const;
  int byteX(const Line& line, std::size_t byte) const;
  std::size_t byteAtX(const Line& line, int x) const;
  void ensurePoolCapacity(std::size_t needed) const;
  void setFrameRange(std::size_t first, std::size_t last) const;
  Line* lineAt(std::size_t index) const;
  void ensureMaxWidth() const;
  TokenState stateAtLine(std::size_t target) const;
  void markOffsetsDirty();
  void markTokensDirty();
  void markTextDirty();
  std::size_t dispIndex(const Line& line, std::size_t bytePos) const;
  void pushToken(Line& line, std::size_t dStart, std::size_t dEnd,
                 TokenKind kind, Color color = kNoColor) const;
  void tokenizeRegex(Line& line, TokenState& state,
                     const LanguageSpec& spec) const;
  void tokenizeLine(Line& line, TokenState& state, const LanguageSpec& spec,
                    bool enabled) const;
  const LanguageSpec& specFor(const std::string& lang) const;
  void applySpecStyle(const LanguageSpec& spec);
  bool selectionRange(std::size_t* begin, std::size_t* end) const;
  std::size_t clampOffset(std::size_t value) const;
  std::size_t lineForOffset(std::size_t offset) const;
  std::size_t hitTestOffset(int localX, int localY) const;
  void updateImeCaret() const;
  void ensureCaretVisible();
  void setCaret(std::size_t target, bool extend, bool resetGoal);
  std::size_t wordLeft(std::size_t from) const;
  std::size_t wordRight(std::size_t from) const;
  bool moveHorizontal(int direction, bool extend, bool word);
  bool moveVertical(int direction, bool extend, bool page);
  bool moveLineBoundary(bool toEnd, bool extend);
  void insertText(const std::string& utf8);
  void insertTab();
  void backspace(bool word);
  void eraseForward(bool word);
  void eraseRange(std::size_t begin, std::size_t end);
  void afterEdit();
  bool copySelectionImpl() const;
  bool cutSelectionImpl();
  bool pasteClipboardImpl();
  void scrollToValue(int offset);
  void scrollXTo(int offset);
  bool vScrollable() const;
  bool hScrollable() const;
  Rect vTrackRect() const;
  Rect vThumbRect() const;
  Rect hTrackRect() const;
  Rect hThumbRect() const;
  int scrollFromVThumb(int thumbTop) const;
  int scrollFromHThumb(int thumbLeft) const;
  void updateCursorAt(int lx, int ly);
  bool shiftGesture() const;
  void draw(Canvas& canvas);
  bool setHighlightImpl(const std::string& lang, const Value& rules);
  Value getHighlightImpl(const std::string& lang) const;
  bool resetHighlightImpl(const std::string& lang);
  Value highlightSpansImpl() const;
  Value highlightColoredSpansImpl() const;
  Value languageNamesImpl() const;
};

CodeEditor::Impl::Impl(CodeEditor* editor) : owner(editor) {
  for (const auto& entry : embeddedLangConfigs()) {
    const std::string id = normalizeLanguageId(entry.first);
    if (id.empty()) continue;
    embeddedJson[id] = entry.second;
    if (std::find(builtinOrder.begin(), builtinOrder.end(), id) ==
        builtinOrder.end()) {
      builtinOrder.push_back(id);
    }
  }
  fallback = LanguageSpec();
  fallback.id = "plaintext";
}

int CodeEditor::Impl::px(int design) const {
  return static_cast<int>(static_cast<long long>(design) * owner->dpi() / 96);
}

int CodeEditor::Impl::fontPx() const {
  return std::max(1, px(owner->fontSize));
}

int CodeEditor::Impl::linePx() const {
  if (owner->lineHeight > 0) return std::max(1, px(owner->lineHeight));
  // VS Code 默认行高为字号的 1.5 倍（14px 字号 -> 21px 行高）；
  // 各行选区/当前行底色依然逐行贴合、不留缝隙。
  const int pixel = fontPx();
  return std::max(1, (pixel * 3 + 1) / 2);
}

int CodeEditor::Impl::topPad() const { return 0; }

int CodeEditor::Impl::rightPad() const { return px(12); }

int CodeEditor::Impl::barThickness() const {
  return std::max(2, scrollBarPx(scrollStyle.width, owner->dpi()));
}

int CodeEditor::Impl::barHitZone() const { return barThickness() + px(4); }

void CodeEditor::Impl::ensureLines() const {
  if (!linesDirty) return;
  linesDirty = false;
  lineStarts.clear();
  const std::string& text = owner->text;
  lineStarts.push_back(0);
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\n') lineStarts.push_back(i + 1);
  }
  resetLineCache();
  tokenCheckpoints.clear();
  maxLineWidthValid = false;
  maxLineWidth = 0;
}

void CodeEditor::Impl::resetLineCache() const {
  lineSlots.clear();
  for (LineSlot& slot : linePool) {
    slot.index = kNoLineIndex;
    slot.lastUse = 0;
    Line& line = slot.line;
    line.docStart = 0;
    line.raw.clear();
    line.chunks.clear();
    line.display.clear();
    line.hasNewline = false;
    line.dispBoundaryBytes.clear();
    line.displayToRaw.clear();
    line.rawToDisp.clear();
    line.offsetsValid = false;
    line.offsets.clear();
    line.width = 0;
    line.tokens.clear();
    line.tokensValid = false;
    line.tokensStartState = TokenState{};
    line.tokensEndState = TokenState{};
  }
  lineUseTick = 0;
  frameFirst = 0;
  frameLast = kNoLineIndex;
  renderedFirst = renderedLast = kNoLineIndex;
  recycledLines = 0;
}

bool CodeEditor::Impl::lineBounds(std::size_t index, std::size_t* start,
                                  std::size_t* end, bool* hasNewline) const {
  ensureLines();
  if (index >= lineStarts.size()) return false;
  const std::size_t begin = lineStarts[index];
  const bool nl = index + 1 < lineStarts.size();
  const std::size_t finish = nl ? lineStarts[index + 1] - 1
                                : owner->text.size();
  if (start) *start = begin;
  if (end) *end = finish;
  if (hasNewline) *hasNewline = nl;
  return true;
}

void CodeEditor::Impl::fillLine(Line& line, std::size_t index) const {
  std::size_t start = 0;
  std::size_t end = 0;
  bool hasNL = false;
  if (!lineBounds(index, &start, &end, &hasNL)) return;
  const std::string& text = owner->text;
  line.docStart = start;
  line.hasNewline = hasNL;
  line.raw.assign(text, start, end - start);
  line.chunks.clear();
  line.offsetsValid = false;
  line.offsets.clear();
  line.width = 0;
  line.tokens.clear();
  line.tokensValid = false;
  line.tokensStartState = TokenState{};
  line.tokensEndState = TokenState{};
  if (line.raw.size() <= kLongLineBytes) {
    expandLine(line, 0);
  } else {
    line.display.clear();
    line.displayToRaw.clear();
  }
}

void CodeEditor::Impl::expandLine(Line& line, std::size_t col) const {
  const int tabs = std::max(1, owner->tabSize);
  line.display.clear();
  line.displayToRaw.clear();
  line.displayToRaw.push_back(0);
  line.dispBoundaryBytes.clear();
  line.rawToDisp.assign(line.raw.size() + 1, 0);
  for (std::size_t at = 0; at < line.raw.size();) {
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(line.raw, at, &cp, &len);
    if (len == 0) break;
    const std::size_t baseCp = line.displayToRaw.size() - 1;
    if (cp == '\t') {
      const int spaces =
          tabs - static_cast<int>(col % static_cast<std::size_t>(tabs));
      for (int j = 0; j < spaces; ++j) {
        line.dispBoundaryBytes.push_back(line.display.size());
        line.display.push_back(' ');
        line.displayToRaw.push_back(j + 1 == spaces ? at + len : at);
      }
      for (std::size_t b = at; b < at + len; ++b) line.rawToDisp[b] = baseCp;
      line.rawToDisp[at + len] = baseCp + static_cast<std::size_t>(spaces);
      col += static_cast<std::size_t>(spaces);
    } else {
      line.dispBoundaryBytes.push_back(line.display.size());
      line.display.append(line.raw, at, len);
      line.displayToRaw.push_back(at + len);
      for (std::size_t b = at; b < at + len; ++b) line.rawToDisp[b] = baseCp;
      line.rawToDisp[at + len] = baseCp + 1;
      col += 1;
    }
    at += len;
  }
  line.dispBoundaryBytes.push_back(line.display.size());
}

void CodeEditor::Impl::measureLineOffsets(Line& line) const {
  if (line.offsetsValid) return;
  if (line.raw.size() > kLongLineBytes) {
    line.chunks.clear();
    std::size_t col = 0;
    int x = 0;
    Line part;
    // 常见的压缩文本只包含可打印 ASCII，建索引时直接查表累加，
    // 不必为看不到的分段生成逐字节映射。
    std::string alphabet;
    for (char ch = 32; ch <= 126; ++ch) alphabet.push_back(ch);
    const auto widths = native::runOffsets(alphabet, fontPx(), owner->bold, true);
    line.chunks.reserve(line.raw.size() / kChunkBytes + 1);
    // 分段时保留完整的 UTF-8 码点及相邻的 emoji 修饰符和连接序列。
    for (std::size_t at = 0; at < line.raw.size();) {
      const std::size_t begin = at;
      at = std::min(begin + kChunkBytes, line.raw.size());
      while (at < line.raw.size() && (line.raw[at] & 0xc0) == 0x80) ++at;
      while (at < line.raw.size()) {
        int cp = 0;
        std::size_t len = 0;
        decodeUtf8(line.raw, at, &cp, &len);
        if (cp != 0x200D && cp != 0xFE0E && cp != 0xFE0F && cp != 0x20E3 &&
            !(cp >= 0x1F3FB && cp <= 0x1F3FF) &&
            !(cp >= 0x1F1E6 && cp <= 0x1F1FF) &&
            !(cp >= 0xE0020 && cp <= 0xE007F) &&
            line.raw.compare(at - 3, 3, "\xE2\x80\x8D") != 0) break;
        if (!len || at - begin >= kChunkBytes * 2) break;
        at += len;
      }
      line.chunks.push_back({begin, col, x});
      if (widths.size() == alphabet.size() + 1) {
        std::size_t j = begin;
        int advance = 0;
        for (; j < at; ++j) {
          const unsigned char ch = line.raw[j];
          if (ch < 32 || ch > 126) break;
          advance += widths[ch - 31] - widths[ch - 32];
        }
        if (j == at) {
          x += advance;
          col += at - begin;
          continue;
        }
      }
      part.raw.assign(line.raw, begin, at - begin);
      expandLine(part, col);
      part.offsetsValid = false;
      measureLineOffsets(part);
      x += part.width;
      col += part.displayChars();
    }
    line.width = x;
    line.offsetsValid = true;
    return;
  }
  const int pixel = fontPx();
  const std::size_t chars = line.displayChars();
  auto offs = native::runOffsets(line.display, pixel, owner->bold, true);
  if (offs.size() != chars + 1) {
    // 测量后端暂不可用时也保持线性开销。
    offs.resize(chars + 1);
    const int step = std::max(1, native::advanceText("M", pixel, owner->bold, true));
    for (std::size_t i = 0; i <= chars; ++i) offs[i] = static_cast<int>(i) * step;
  }
  for (std::size_t i = 1; i < offs.size(); ++i) {
    if (offs[i] < offs[i - 1]) offs[i] = offs[i - 1];
  }
  line.offsets = std::move(offs);
  line.width = line.offsets.empty() ? 0 : line.offsets.back();
  line.offsetsValid = true;
}

void CodeEditor::Impl::layoutChunk(const Line& line, std::size_t index,
                                   Line& part) const {
  const auto& chunk = line.chunks[index];
  const auto end = index + 1 < line.chunks.size()
                       ? line.chunks[index + 1].byte : line.raw.size();
  part.raw.assign(line.raw, chunk.byte, end - chunk.byte);
  expandLine(part, chunk.column);
  part.offsetsValid = false;
  measureLineOffsets(part);
}

static std::size_t chunkAtX(const Line& line, int x) {
  auto it = std::upper_bound(line.chunks.begin(), line.chunks.end(), x,
      [](int value, const LineChunk& chunk) { return value < chunk.x; });
  return it == line.chunks.begin() ? 0 : it - line.chunks.begin() - 1;
}

int CodeEditor::Impl::byteX(const Line& line, std::size_t byte) const {
  if (byte >= line.raw.size()) return line.width;
  if (line.chunks.empty()) return line.offsets[line.rawToDisp[byte]];
  const auto it = std::upper_bound(line.chunks.begin(), line.chunks.end(), byte,
      [](std::size_t value, const LineChunk& chunk) { return value < chunk.byte; }) - 1;
  Line part;
  layoutChunk(line, it - line.chunks.begin(), part);
  return it->x + byteX(part, byte - it->byte);
}

std::size_t CodeEditor::Impl::byteAtX(const Line& line, int x) const {
  if (x <= 0) return 0;
  if (x >= line.width) return line.raw.size();
  if (!line.chunks.empty()) {
    const auto index = chunkAtX(line, x);
    const auto& chunk = line.chunks[index];
    Line part;
    layoutChunk(line, index, part);
    return chunk.byte + byteAtX(part, x - chunk.x);
  }
  const auto& offsets = line.offsets;
  auto it = std::lower_bound(offsets.begin(), offsets.end(), x);
  if (x - it[-1] <= *it - x) --it;
  return line.displayToRaw[it - offsets.begin()];
}

void CodeEditor::Impl::ensurePoolCapacity(std::size_t needed) const {
  if (linePool.size() >= needed) return;
  const std::size_t grown = linePool.size() * 2;
  const std::size_t cap = std::max(needed, std::max(kLineCacheMinCapacity, grown));
  linePool.resize(cap);
}

void CodeEditor::Impl::setFrameRange(std::size_t first,
                                     std::size_t last) const {
  frameFirst = first;
  frameLast = last;
}

Line* CodeEditor::Impl::lineAt(std::size_t index) const {
  ensureLines();
  if (index >= lineStarts.size()) return nullptr;
  auto it = lineSlots.find(index);
  if (it != lineSlots.end()) {
    LineSlot& slot = linePool[it->second];
    slot.lastUse = ++lineUseTick;
    // 字号/粗体变化会把缓存行的字宽标脏，但行对象仍在复用池里。
    // 这里按需重建可视行的 offsets，避免 drawRange 因空 offsets 整行跳过。
    measureLineOffsets(slot.line);
    return &slot.line;
  }
  ensurePoolCapacity(kLineCacheMinCapacity);
  std::size_t slotIndex = kNoLineIndex;
  std::size_t victim = kNoLineIndex;
  for (std::size_t i = 0; i < linePool.size(); ++i) {
    if (linePool[i].index == kNoLineIndex) {
      slotIndex = i;
      break;
    }
    const bool outside =
        linePool[i].index < frameFirst || linePool[i].index > frameLast;
    if (victim == kNoLineIndex) {
      victim = i;
    } else {
      const bool victimOutside = linePool[victim].index < frameFirst ||
                                 linePool[victim].index > frameLast;
      if (outside && !victimOutside) {
        victim = i;
      } else if (outside == victimOutside &&
                 linePool[i].lastUse < linePool[victim].lastUse) {
        victim = i;
      }
    }
  }
  if (slotIndex == kNoLineIndex) {
    slotIndex = victim;
    LineSlot& old = linePool[slotIndex];
    if (old.index != kNoLineIndex) {
      lineSlots.erase(old.index);
      ++recycledLines;
    }
  }
  LineSlot& slot = linePool[slotIndex];
  slot.index = index;
  slot.lastUse = ++lineUseTick;
  fillLine(slot.line, index);
  Line& line = slot.line;
  measureLineOffsets(line);
  lineSlots[index] = slotIndex;
  return &line;
}

void CodeEditor::Impl::ensureMaxWidth() const {
  if (maxLineWidthValid) return;
  ensureLines();
  maxLineWidthValid = true;
  maxLineWidth = 0;
  if (lineStarts.empty()) return;
  const std::string& text = owner->text;
  const int tabs = std::max(1, owner->tabSize);
  long long bestWeight = -1;
  std::size_t bestIndex = 0;
  for (std::size_t i = 0; i < lineStarts.size(); ++i) {
    const std::size_t start = lineStarts[i];
    const std::size_t end =
        (i + 1 < lineStarts.size()) ? lineStarts[i + 1] - 1 : text.size();
    long long weight = 0;
    int col = 0;
    for (std::size_t at = start; at < end;) {
      int cp = 0;
      std::size_t len = 0;
      decodeUtf8(text, at, &cp, &len);
      if (len == 0) break;
      if (cp == '\t') {
        const int spaces = tabs - (col % tabs);
        weight += spaces;
        col += spaces;
      } else {
        const int w = cp >= 0x1100 ? 2 : 1;
        weight += w;
        col += w;
      }
      at += len;
    }
    if (weight > bestWeight) {
      bestWeight = weight;
      bestIndex = i;
    }
  }
  if (bestWeight <= 0) return;
  if (const Line* line = lineAt(bestIndex)) maxLineWidth = line->width;
}

TokenState CodeEditor::Impl::stateAtLine(std::size_t target) const {
  TokenState state;
  ensureLines();
  if (!owner->highlight || lineStarts.empty()) return state;
  const LanguageSpec& spec = specFor(owner->language);
  if (spec.rules.empty()) return state;
  if (target >= lineStarts.size()) target = lineStarts.size() - 1;
  std::size_t startLine = 0;
  auto it = tokenCheckpoints.upper_bound(target);
  if (it != tokenCheckpoints.begin()) {
    --it;
    startLine = it->first;
    state = it->second;
  }
  // 跳到远处时只回看邻近的代码，避免在首帧扫描数十万行正则。
  if (lineStarts.size() > 4096 && target - startLine > kTokenCheckpointStride * 2) {
    startLine = target - kTokenCheckpointStride;
    state = TokenState{};
  }
  if (startLine < target) {
    Line scratch;
    for (std::size_t i = startLine; i < target; ++i) {
      if (i % kTokenCheckpointStride == 0 &&
          tokenCheckpoints.find(i) == tokenCheckpoints.end()) {
        tokenCheckpoints[i] = state;
      }
      fillLine(scratch, i);
      tokenizeLine(scratch, state, spec, true);
    }
  }
  if (target % kTokenCheckpointStride == 0) tokenCheckpoints[target] = state;
  return state;
}

void CodeEditor::Impl::markOffsetsDirty() {
  maxLineWidthValid = false;
  maxLineWidth = 0;
  for (LineSlot& slot : linePool) {
    slot.line.offsetsValid = false;
    slot.line.offsets.clear();
    slot.line.width = 0;
  }
}

void CodeEditor::Impl::markTokensDirty() {
  tokenCheckpoints.clear();
  for (LineSlot& slot : linePool) {
    Line& line = slot.line;
    line.tokensValid = false;
    line.tokens.clear();
    line.tokensStartState = TokenState{};
    line.tokensEndState = TokenState{};
  }
}

void CodeEditor::Impl::markTextDirty() {
  linesDirty = true;
  tokenCheckpoints.clear();
  maxLineWidthValid = false;
  maxLineWidth = 0;
}

const LanguageSpec& CodeEditor::Impl::specFor(const std::string& lang) const {
  const std::string id = normalizeLanguageId(lang);
  auto customIt = custom.find(id);
  if (customIt != custom.end()) return customIt->second;
  auto builtinIt = builtins.find(id);
  if (builtinIt != builtins.end()) return builtinIt->second;
  auto embedded = embeddedJson.find(id);
  if (embedded != embeddedJson.end()) {
    LanguageSpec parsed;
    parsed.id = id;
    if (parseLanguageConfig(id, embedded->second, &parsed)) {
      auto inserted = builtins.emplace(id, std::move(parsed));
      return inserted.first->second;
    }
  }
  fallback.id = id.empty() ? "plaintext" : id;
  return fallback;
}

int CodeEditor::Impl::lineCount() const {
  ensureLines();
  return std::max(1, static_cast<int>(lineStarts.size()));
}

int CodeEditor::Impl::numberArea() const {
  int digits = 1;
  int count = lineCount();
  while (count >= 10) {
    ++digits;
    count /= 10;
  }
  const std::string probe(static_cast<std::size_t>(digits), '9');
  const int digitWidth = native::advanceText(probe, fontPx(), false, true);
  return std::max(px(42), digitWidth + px(10));
}

int CodeEditor::Impl::gutterDivider() const {
  if (!owner->showLineNumbers) return 0;
  return px(owner->padX) + numberArea();
}

int CodeEditor::Impl::textLeft() const {
  if (!owner->showLineNumbers) return px(owner->padX) + px(2);
  return gutterDivider() + px(10);
}

int CodeEditor::Impl::contentHeight() const {
  return std::max(displayCount, lineCount()) * linePx() + topPad() * 2;
}

int CodeEditor::Impl::maxScroll() const {
  return std::max(0, contentHeight() - owner->bounds().height());
}

int CodeEditor::Impl::maxScrollX() const {
  ensureMaxWidth();
  const int vbar = vScrollable() ? barThickness() : 0;
  return std::max(0, maxLineWidth + textLeft() + rightPad() + vbar -
                         owner->bounds().width());
}

std::size_t CodeEditor::Impl::dispIndex(const Line& line,
                                        std::size_t bytePos) const {
  const std::vector<std::size_t>& bounds = line.dispBoundaryBytes;
  if (bounds.empty()) return 0;
  auto it = std::lower_bound(bounds.begin(), bounds.end(), bytePos);
  if (it == bounds.end()) return bounds.size() - 1;
  return static_cast<std::size_t>(it - bounds.begin());
}

void CodeEditor::Impl::pushToken(Line& line, std::size_t dStart,
                                 std::size_t dEnd, TokenKind kind,
                                 Color color) const {
  if (dEnd <= dStart) return;
  std::size_t sCp = dispIndex(line, dStart);
  std::size_t eCp = dispIndex(line, dEnd);
  const std::size_t maxCp = line.displayChars();
  sCp = std::min(sCp, maxCp);
  eCp = std::min(eCp, maxCp);
  if (eCp <= sCp) return;
  std::size_t rawS = line.displayToRaw[sCp];
  std::size_t rawE = line.displayToRaw[eCp];
  if (rawE < rawS) rawE = rawS;
  if (!line.tokens.empty()) {
    Token& last = line.tokens.back();
    if (last.kind == kind && last.color == color &&
        last.dispEnd == sCp && last.rawEnd == rawS) {
      last.dispEnd = eCp;
      last.rawEnd = rawE;
      return;
    }
  }
  Token token;
  token.rawStart = rawS;
  token.rawEnd = rawE;
  token.dispStart = sCp;
  token.dispEnd = eCp;
  token.kind = kind;
  token.color = color;
  line.tokens.push_back(token);
}

void CodeEditor::Impl::tokenizeLine(Line& line, TokenState& state,
                                    const LanguageSpec& spec,
                                    bool enabled) const {
  // 超长行保留纯文本，避免用正则在整行上反复查找。
  if (line.raw.size() > kLongLineBytes) return;
  if (!enabled || spec.rules.empty()) {
    pushToken(line, 0, line.display.size(), TokenKind::plain);
    return;
  }
  tokenizeRegex(line, state, spec);
}

void CodeEditor::Impl::tokenizeRegex(Line& line, TokenState& state,
                                     const LanguageSpec& spec) const {
  const std::string& s = line.display;
  const std::size_t n = s.size();
  if (n == 0) return;
  std::size_t pos = 0;

  // 延续上一行未闭合的多行规则（块注释/三引号字符串等）。
  if (state.mode > 0) {
    const int index = state.mode - 1;
    if (index >= 0 && index < static_cast<int>(spec.rules.size()) &&
        spec.rules[static_cast<std::size_t>(index)].multiline &&
        spec.rules[static_cast<std::size_t>(index)].valid) {
      const HighlightRule& rule = spec.rules[static_cast<std::size_t>(index)];
      std::size_t es = 0;
      std::size_t ee = 0;
      if (rule.endRegex.find(s, 0, &es, &ee)) {
        pushToken(line, 0, ee, rule.kind, rule.color);
        state.mode = 0;
        pos = ee;
      } else {
        pushToken(line, 0, n, rule.kind, rule.color);
        return;
      }
    } else {
      state.mode = 0;
    }
  }

  while (pos < n) {
    std::size_t bestStart = n;
    std::size_t bestEnd = 0;
    int bestRule = -1;
    bool openMultiline = false;
    for (std::size_t i = 0; i < spec.rules.size(); ++i) {
      const HighlightRule& rule = spec.rules[i];
      if (!rule.valid) continue;
      std::size_t ms = 0;
      std::size_t me = 0;
      if (!rule.regex.find(s, pos, &ms, &me)) continue;
      if (ms > bestStart) continue;
      if (ms == bestStart && bestRule >= 0) continue;
      std::size_t end = me;
      bool open = false;
      if (rule.multiline) {
        std::size_t es = 0;
        std::size_t ee = 0;
        if (rule.endRegex.find(s, me, &es, &ee)) {
          end = ee;
        } else {
          end = n;
          open = true;
        }
      }
      if (end <= ms) continue;
      bestStart = ms;
      bestEnd = end;
      bestRule = static_cast<int>(i);
      openMultiline = open;
    }
    if (bestRule < 0) break;
    if (bestStart > pos) {
      pushToken(line, pos, bestStart, TokenKind::plain);
    }
    const HighlightRule& rule =
        spec.rules[static_cast<std::size_t>(bestRule)];
    pushToken(line, bestStart, bestEnd, rule.kind, rule.color);
    pos = bestEnd;
    if (openMultiline) {
      state.mode = bestRule + 1;
      return;
    }
    if (pos <= bestStart) pos = bestStart + 1;
  }
}

bool CodeEditor::Impl::selectionRange(std::size_t* begin,
                                      std::size_t* end) const {
  const std::size_t size = owner->text.size();
  const std::size_t a = std::min(selectBegin, size);
  const std::size_t b = std::min(selectEnd, size);
  if (a == b) return false;
  *begin = std::min(a, b);
  *end = std::max(a, b);
  return true;
}

std::size_t CodeEditor::Impl::clampOffset(std::size_t value) const {
  return std::min(value, owner->text.size());
}

std::size_t CodeEditor::Impl::lineForOffset(std::size_t offset) const {
  ensureLines();
  if (lineStarts.empty()) return 0;
  offset = clampOffset(offset);
  auto it = std::upper_bound(lineStarts.begin(), lineStarts.end(), offset);
  if (it == lineStarts.begin()) return 0;
  return static_cast<std::size_t>(it - lineStarts.begin() - 1);
}

std::size_t CodeEditor::Impl::hitTestOffset(int localX, int localY) const {
  ensureLines();
  if (lineStarts.empty()) return 0;
  const int relativeY = localY - topPad() + scrollValue;
  const int row = relativeY <= 0 ? 0 : relativeY / linePx();
  const int index = std::min(lineAtRow(row), static_cast<int>(lineStarts.size()) - 1);
  if (displayRow(index) > row) return lineStarts[index];
  const Line* resolved = lineAt(static_cast<std::size_t>(index));
  if (resolved == nullptr) return 0;
  const Line& line = *resolved;
  const int x = localX - textLeft() + scrollXValue;
  return line.docStart + byteAtX(line, x);
}

void CodeEditor::Impl::updateImeCaret() const {
  if (!owner->focused) return;
  Window* host = owner->window();
  if (host == nullptr) return;
  ensureLines();
  const std::size_t index = lineForOffset(caretPos);
  const Line* resolved = lineAt(index);
  if (resolved == nullptr) return;
  const Line& line = *resolved;
  const std::size_t local =
      std::min(caretPos - line.docStart, line.raw.size());
  const int caretX = byteX(line, local);
  const Rect abs = owner->absoluteBounds();
  const int x = abs.left + textLeft() + caretX - scrollXValue;
  const int y = abs.top + topPad() +
                displayRow(index) * linePx() - scrollValue;
  host->setImeCaret(x, y, linePx());
}

void CodeEditor::Impl::ensureCaretVisible() {
  const int width = owner->bounds().width();
  const int height = owner->bounds().height();
  if (width <= 0 || height <= 0) {
    scrollValue = 0;
    scrollXValue = 0;
    return;
  }
  int target = std::min(scrollValue, maxScroll());
  scrollXValue = std::max(0, std::min(scrollXValue, maxScrollX()));

  ensureLines();
  const std::size_t index = lineForOffset(caretPos);
  const Line* resolved = lineAt(index);
  if (resolved == nullptr) return;

  const int lineHeightPx = linePx();
  const int viewBottom =
      height - topPad() - (hScrollable() ? barThickness() : 0);
  const int row = displayRow(index);
  const int lineTop = topPad() + row * lineHeightPx - target;
  if (lineTop < topPad()) {
    target = row * lineHeightPx;
  } else if (lineTop + lineHeightPx > viewBottom) {
    target = (row + 1) * lineHeightPx - (viewBottom - topPad());
  }
  scrollToValue(target);

  const Line& line = *resolved;
  const std::size_t local =
      std::min(caretPos - line.docStart, line.raw.size());
  const int caretX = byteX(line, local);
  const int viewLeft = textLeft();
  const int viewRight =
      width - rightPad() - (vScrollable() ? barThickness() : 0);
  const int room = std::max(1, viewRight - viewLeft);
  if (caretX < scrollXValue) {
    scrollXTo(caretX);
  } else if (caretX - scrollXValue > room) {
    scrollXTo(caretX - room);
  }
}

void CodeEditor::Impl::setCaret(std::size_t target, bool extend,
                                bool resetGoal) {
  target = clampOffset(target);
  if (extend) {
    if (selectBegin == selectEnd) selectBegin = caretPos;
    selectEnd = target;
    caretPos = target;
  } else {
    caretPos = target;
    selectBegin = selectEnd = target;
  }
  if (resetGoal) desiredCol = -1;
  ensureCaretVisible();
  updateImeCaret();
  owner->resetCaretBlink();
  owner->invalidateSelf();
}

std::size_t CodeEditor::Impl::wordLeft(std::size_t from) const {
  const std::string& text = owner->text;
  std::size_t p = clampOffset(from);
  auto isSpaceCp = [](int cp) {
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' ||
           cp == '\f' || cp == '\v';
  };
  while (p > 0) {
    const std::size_t prev = utf8Prev(text, p);
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(text, prev, &cp, &len);
    if (!isSpaceCp(cp)) break;
    p = prev;
  }
  while (p > 0) {
    const std::size_t prev = utf8Prev(text, p);
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(text, prev, &cp, &len);
    if (!isWordChar(cp)) break;
    p = prev;
  }
  return p;
}

std::size_t CodeEditor::Impl::wordRight(std::size_t from) const {
  const std::string& text = owner->text;
  std::size_t p = clampOffset(from);
  auto isSpaceCp = [](int cp) {
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' ||
           cp == '\f' || cp == '\v';
  };
  while (p < text.size()) {
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(text, p, &cp, &len);
    if (len == 0 || !isSpaceCp(cp)) break;
    p += len;
  }
  while (p < text.size()) {
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(text, p, &cp, &len);
    if (len == 0 || !isWordChar(cp)) break;
    p += len;
  }
  if (p == from && p < text.size()) p = utf8Next(text, p);
  return p;
}

bool CodeEditor::Impl::moveHorizontal(int direction, bool extend, bool word) {
  std::size_t begin = 0;
  std::size_t end = 0;
  const bool hadSelection = selectionRange(&begin, &end);
  std::size_t target = caretPos;
  if (direction < 0) {
    if (!extend && hadSelection) {
      target = begin;
    } else if (word) {
      target = wordLeft(caretPos);
    } else {
      target = utf8Prev(owner->text, caretPos);
    }
  } else {
    if (!extend && hadSelection) {
      target = end;
    } else if (word) {
      target = wordRight(caretPos);
    } else {
      target = utf8Next(owner->text, caretPos);
    }
  }
  setCaret(target, extend, true);
  return true;
}

bool CodeEditor::Impl::moveVertical(int direction, bool extend, bool page) {
  ensureLines();
  if (lineStarts.empty()) return false;
  const std::size_t index = lineForOffset(caretPos);
  const Line* current = lineAt(index);
  if (current == nullptr) return false;
  if (desiredCol < 0) {
    const std::size_t local =
        std::min(caretPos - current->docStart, current->raw.size());
    desiredCol = byteX(*current, local);
  }

  int stride = 1;
  if (page) {
    const int usable = owner->bounds().height() - topPad() * 2;
    stride = std::max(1, usable / linePx() - 1);
  }
  long long targetIndex =
      static_cast<long long>(index) + static_cast<long long>(direction) * stride;
  if (page && !displayRows.empty()) {
    targetIndex = lineAtRow(displayRow(index) + direction * stride);
    if (direction < 0 && targetIndex >= static_cast<long long>(index)) --targetIndex;
  }
  if (targetIndex < 0) targetIndex = 0;
  if (targetIndex >= static_cast<long long>(lineStarts.size())) {
    targetIndex = static_cast<long long>(lineStarts.size()) - 1;
  }
  const std::size_t targetLine = static_cast<std::size_t>(targetIndex);
  const Line* resolved = lineAt(targetLine);
  if (resolved == nullptr) return false;
  const Line& next = *resolved;
  setCaret(next.docStart + byteAtX(next, desiredCol), extend, false);
  return true;
}

bool CodeEditor::Impl::moveLineBoundary(bool toEnd, bool extend) {
  ensureLines();
  const std::size_t index = lineForOffset(caretPos);
  std::size_t start = 0;
  std::size_t end = 0;
  if (!lineBounds(index, &start, &end, nullptr)) return false;
  setCaret(toEnd ? end : start, extend, true);
  return true;
}

void CodeEditor::Impl::insertText(const std::string& utf8) {
  if (owner->readOnly || utf8.empty()) return;
  std::size_t begin = caretPos;
  std::size_t end = caretPos;
  if (selectionRange(&begin, &end)) {
    owner->text.erase(begin, end - begin);
  }
  owner->text.insert(begin, utf8);
  caretPos = begin + utf8.size();
  selectBegin = selectEnd = caretPos;
  desiredCol = -1;
  markTextDirty();
  afterEdit();
}

void CodeEditor::Impl::insertTab() {
  if (owner->readOnly) return;
  insertText("\t");
}

void CodeEditor::Impl::backspace(bool word) {
  if (owner->readOnly) return;
  std::size_t begin = 0;
  std::size_t end = 0;
  if (selectionRange(&begin, &end)) {
    eraseRange(begin, end);
    return;
  }
  if (caretPos == 0) return;
  const std::size_t target =
      word ? wordLeft(caretPos) : utf8Prev(owner->text, caretPos);
  eraseRange(target, caretPos);
}

void CodeEditor::Impl::eraseForward(bool word) {
  if (owner->readOnly) return;
  std::size_t begin = 0;
  std::size_t end = 0;
  if (selectionRange(&begin, &end)) {
    eraseRange(begin, end);
    return;
  }
  if (caretPos >= owner->text.size()) return;
  const std::size_t target =
      word ? wordRight(caretPos) : utf8Next(owner->text, caretPos);
  eraseRange(caretPos, target);
}

void CodeEditor::Impl::eraseRange(std::size_t begin, std::size_t end) {
  if (owner->readOnly) return;
  begin = clampOffset(begin);
  end = clampOffset(end);
  if (begin > end) std::swap(begin, end);
  if (begin >= end) return;
  owner->text.erase(begin, end - begin);
  caretPos = begin;
  selectBegin = selectEnd = caretPos;
  desiredCol = -1;
  markTextDirty();
  afterEdit();
}

void CodeEditor::Impl::afterEdit() {
  desiredCol = -1;
  ensureCaretVisible();
  updateImeCaret();
  owner->resetCaretBlink();
  owner->invalidateSelf();
  owner->onTextChanged();
  if (owner->onChange) owner->onChange(Value(owner->text));
}

bool CodeEditor::Impl::copySelectionImpl() const {
  const std::string part = owner->selectedText();
  if (part.empty()) return false;
  return native::setClipboardText(part);
}

bool CodeEditor::Impl::cutSelectionImpl() {
  if (owner->readOnly) return false;
  const std::string part = owner->selectedText();
  if (part.empty()) return false;
  if (!native::setClipboardText(part)) return false;
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!selectionRange(&begin, &end)) return true;
  eraseRange(begin, end);
  return true;
}

bool CodeEditor::Impl::pasteClipboardImpl() {
  if (owner->readOnly) return false;
  std::string pasted;
  if (!native::clipboardText(&pasted)) return false;
  pasted = normalizeNewlines(pasted);
  if (pasted.empty()) return false;
  insertText(pasted);
  return true;
}

void CodeEditor::Impl::scrollToValue(int offset) {
  ensureLines();
  const int next = std::max(0, std::min(offset, maxScroll()));
  if (next == scrollValue) return;
  scrollValue = next;
  updateImeCaret();
  owner->notifyScrollChanged();
  owner->invalidateSelf();
}

void CodeEditor::Impl::scrollXTo(int offset) {
  const int next = std::max(0, std::min(offset, maxScrollX()));
  if (next == scrollXValue) return;
  scrollXValue = next;
  owner->scrollBarVisibility_.showFor(*owner);
  updateImeCaret();
  owner->invalidateSelf();
}

bool CodeEditor::Impl::vScrollable() const { return maxScroll() > 0; }

bool CodeEditor::Impl::hScrollable() const { return maxScrollX() > 0; }

Rect CodeEditor::Impl::vTrackRect() const {
  const int width = owner->bounds().width();
  const int height = owner->bounds().height();
  if (width <= 0 || height <= 0) return Rect{};
  return scrollBarVTrack(Rect{0, topPad(), width, height}, owner->dpi(),
                         scrollStyle, hScrollable());
}

Rect CodeEditor::Impl::vThumbRect() const {
  if (!vScrollable()) return Rect{};
  return scrollBarVThumb(vTrackRect(), owner->dpi(), scrollStyle,
                         scrollBar.vHot, vScrollable(), owner->bounds().height(),
                         contentHeight(), maxScroll(), scrollValue);
}

Rect CodeEditor::Impl::hTrackRect() const {
  const int width = owner->bounds().width();
  const int height = owner->bounds().height();
  if (width <= 0 || height <= 0) return Rect{};
  return scrollBarHTrack(Rect{0, topPad(), width, height}, owner->dpi(),
                         scrollStyle, vScrollable());
}

Rect CodeEditor::Impl::hThumbRect() const {
  if (!hScrollable()) return Rect{};
  ensureMaxWidth();
  const int content = std::max(1, maxLineWidth + textLeft() + rightPad());
  return scrollBarHThumb(hTrackRect(), owner->dpi(), scrollStyle,
                         scrollBar.hHot, hScrollable(), owner->bounds().width(),
                         content, maxScrollX(), scrollXValue);
}

void CodeEditor::Impl::updateCursorAt(int lx, int ly) {
  const Rect area{0, topPad(), owner->bounds().width(),
                  owner->bounds().height()};
  const bool onBar = scrollBarPointerHit(area, owner->dpi(), scrollStyle,
                                         vScrollable(), hScrollable(),
                                         Point{lx, ly});
  const bool dragBar = drag == Drag::vThumb || drag == Drag::hThumb;
  owner->cursor = (onBar || dragBar) ? "arrow" : "text";
}

int CodeEditor::Impl::scrollFromVThumb(int thumbTop) const {
  return scrollBarScrollFromV(vTrackRect(), vThumbRect(), maxScroll(),
                              thumbTop);
}

int CodeEditor::Impl::scrollFromHThumb(int thumbLeft) const {
  return scrollBarScrollFromH(hTrackRect(), hThumbRect(), maxScrollX(),
                              thumbLeft);
}

bool CodeEditor::Impl::shiftGesture() const {
  const Window* host = owner->window();
  return host != nullptr && host->gestureShift();
}

void CodeEditor::Impl::draw(Canvas& canvas) {
  const Rect all = owner->localRect();
  if (all.isEmpty()) return;
  ensureLines();
  if (lineStarts.empty()) return;
  ensureMaxWidth();

  const int width = all.width();
  const int height = all.height();
  const int lineHeightPx = linePx();
  const int pixelSize = fontPx();
  const int top = topPad();
  scrollValue = std::max(0, std::min(scrollValue, maxScroll()));
  scrollXValue = std::max(0, std::min(scrollXValue, maxScrollX()));

  const bool vbar = vScrollable();
  const bool hbar = hScrollable();
  const int vbarWidth = vbar ? barThickness() : 0;
  const int hbarHeight = hbar ? barThickness() : 0;
  const int gutterRight = gutterDivider();
  const int textX = textLeft();
  const int contentRight = std::max(textX, width - rightPad() - vbarWidth);
  const int totalLines = static_cast<int>(lineStarts.size());

  int firstLine = lineAtRow(std::max(0, (scrollValue - top) / lineHeightPx));
  if (firstLine > 0) --firstLine;
  const int lastLine = std::min(totalLines - 1,
      lineAtRow((scrollValue + height - top) / lineHeightPx + 1));

  // 只把可视区（含 overscan 容量）的行对象放进缓存池；其余行不建对象、
  // 不存 token、不测量字宽，滚出去的行由后续行回收覆盖。
  const std::size_t visibleCount =
      static_cast<std::size_t>(lastLine - firstLine + 1);
  setFrameRange(static_cast<std::size_t>(firstLine),
                static_cast<std::size_t>(lastLine));
  ensurePoolCapacity(visibleCount + kLineCacheOverscan * 2);
  std::vector<Line*> frame;
  frame.reserve(visibleCount);
  for (int i = firstLine; i <= lastLine; ++i) {
    frame.push_back(lineAt(static_cast<std::size_t>(i)));
  }
  renderedFirst = static_cast<std::size_t>(firstLine);
  renderedLast = static_cast<std::size_t>(lastLine);

  Palette palette = makePalette(owner->highlightColors);
  const LanguageSpec& spec = specFor(owner->language);

  // 分词只做可视行。跨行状态（块注释/多行字符串）从最近检查点起算；
  // 已经分好的行把结束状态留在行对象上，下一帧直接续上。
  if (owner->highlight && !spec.rules.empty()) {
    TokenState state;
    if (!frame.empty() && frame[0] != nullptr && frame[0]->tokensValid) {
      state = frame[0]->tokensStartState;
    } else {
      state = stateAtLine(static_cast<std::size_t>(firstLine));
    }
    for (Line* raw : frame) {
      if (raw == nullptr) continue;
      Line& line = *raw;
      if (!line.tokensValid) {
        line.tokens.clear();
        TokenState local = state;
        tokenizeLine(line, local, spec, true);
        line.tokensStartState = state;
        line.tokensEndState = local;
        line.tokensValid = true;
      }
      state = line.tokensEndState;
    }
  }

  std::size_t selBegin = 0;
  std::size_t selEnd = 0;
  const bool hasSelection = selectionRange(&selBegin, &selEnd);

  const std::size_t activeLine =
      owner->focused ? lineForOffset(caretPos)
                     : static_cast<std::size_t>(totalLines);

  // VS Code 风格：聚焦且没有文本选区时以极浅底色标出当前行。
  // 拖选文字时整行底色会和选区叠在一起，反而显得脏，选区期间不画。
  if (owner->showActiveLine && !hasSelection &&
      activeLine < static_cast<std::size_t>(totalLines)) {
    const int lineY =
        top + displayRow(activeLine) * lineHeightPx - scrollValue;
    if (lineY + lineHeightPx > 0 && lineY < height) {
      // 高亮从行号栏右侧开始，避免遮住/染色行号区域。
      canvas.fillRect(Rect{gutterRight, lineY, width, lineY + lineHeightPx},
                      palette.activeLine);
    }
  }

  if (hasSelection && contentRight > textX) {
    canvas.pushClip(Rect{textX, 0, contentRight, height});
    for (int i = firstLine; i <= lastLine; ++i) {
      Line* resolved = frame[static_cast<std::size_t>(i - firstLine)];
      if (resolved == nullptr) continue;
      const Line& line = *resolved;
      const std::size_t lineStart = line.docStart;
      const std::size_t lineEnd = lineStart + line.raw.size();
      const std::size_t segmentEnd = lineEnd + (line.hasNewline ? 1 : 0);
      if (selEnd <= lineStart || selBegin >= segmentEnd) continue;

      int x1 = 0;
      int x2 = line.width;
      if (selBegin > lineStart) {
        const std::size_t local =
            std::min(selBegin - lineStart, line.raw.size());
        x1 = byteX(line, local);
      }
      if (selEnd < lineEnd) {
        const std::size_t local = selEnd - lineStart;
        x2 = byteX(line, local);
      } else if (line.hasNewline && selEnd > lineEnd) {
        if (line.raw.empty() && selBegin >= lineStart) {
          x2 = std::min(contentRight - textX, px(8));
        } else if (selBegin <= lineStart) {
          x2 = contentRight - textX;
        } else if (x2 <= x1) {
          x2 = std::min(contentRight - textX, x1 + px(8));
        } else {
          x2 = contentRight - textX;
        }
      }
      if (x2 <= x1) continue;
      const int y = top + displayRow(i) * lineHeightPx - scrollValue;
      const int sx1 = textX + x1 - scrollXValue;
      const int sx2 = textX + x2 - scrollXValue;
      // 行与行之间不留缝：多行选区的底色直接贴合。
      const Rect highlight{sx1, y, std::max(sx1 + 1, sx2),
                           y + lineHeightPx};
      if (highlight.right > textX && highlight.left < contentRight) {
        canvas.fillRect(highlight, palette.selection);
      }
    }
    canvas.popClip();
  }

  if (owner->showLineNumbers && gutterRight > 0) {
    const int numberFont = std::max(8, pixelSize);
    const int numberRight =
        std::max(px(owner->padX) + 1, gutterRight - px(6));
    for (int i = firstLine; i <= lastLine; ++i) {
      const int y = top + displayRow(i) * lineHeightPx - scrollValue;
      if (y >= height || y + lineHeightPx <= 0) continue;
      const Color ink =
          static_cast<std::size_t>(i) == activeLine
              ? palette.activeLineNumber
              : palette.lineNumber;
      const std::string number = std::to_string(i + 1);
      const int numberWidth =
          native::advanceText(number, numberFont, false, true);
      const int numberLeft =
          std::max(px(owner->padX), numberRight - numberWidth);
      const Rect box{numberLeft, y, numberRight, y + lineHeightPx};
      canvas.drawRunMono(number, box, ink, numberFont, false);
    }
    canvas.fillRect(Rect{gutterRight, top, gutterRight + std::max(1, px(1)),
                         std::max(top, height - top - hbarHeight)},
                    palette.gutter);
  }

  if (contentRight > textX) {
    canvas.pushClip(Rect{textX, 0, contentRight, height});
    for (int i = firstLine; i <= lastLine; ++i) {
      const int y = top + displayRow(i) * lineHeightPx - scrollValue;
      if (y >= height || y + lineHeightPx <= 0) continue;
      Line* resolved = frame[static_cast<std::size_t>(i - firstLine)];
      if (resolved == nullptr) continue;
      auto drawPart = [&](const Line& line, int partX) {
        const std::size_t maxCp = line.displayChars();
        if (maxCp == 0 || partX + line.width < scrollXValue) return;
        // 先裁到视口，再复制 UTF-8 片段与偏移。相同偏移属于同一个字形簇。
        const auto& xs = line.offsets;
        const int left = scrollXValue - partX;
        const int right = left + contentRight - textX;
        const auto first = std::upper_bound(xs.begin(), xs.end(), left);
        std::size_t from = first == xs.begin() ? 0 : first - xs.begin() - 1;
        while (from && xs[from] == xs[from - 1]) --from;
        const std::size_t to = std::lower_bound(xs.begin(), xs.end(), right) - xs.begin();
        auto drawRange = [&](std::size_t a, std::size_t b, Color color) {
          a = std::max(a, from);
          b = std::min(b, to);
          if (b <= a || b > maxCp || line.dispBoundaryBytes.size() <= b ||
              line.offsets.size() < maxCp + 1) {
            return;
          }
          const std::size_t byteStart = line.dispBoundaryBytes[a];
          const std::size_t byteEnd = line.dispBoundaryBytes[b];
          if (byteEnd <= byteStart) return;
          const std::string part = line.display.substr(byteStart,
                                                        byteEnd - byteStart);
          if (part.empty()) return;
          const int baseOffset = line.offsets[a];
          std::vector<int> localOffsets;
          localOffsets.reserve(b - a + 1);
          for (std::size_t j = a; j <= b; ++j) {
            localOffsets.push_back(line.offsets[j] - baseOffset);
          }
          const int originX = textX + partX + baseOffset - scrollXValue;
          if (originX > contentRight) return;
          const Rect box{originX, y,
                         originX + std::max(px(2), line.offsets[b] - baseOffset +
                                                       px(4)),
                         y + lineHeightPx};
          canvas.drawRunAtMono(part, localOffsets, originX, box, color,
                               pixelSize, owner->bold);
        };

        if (line.tokens.empty()) {
          drawRange(0, maxCp, palette.tokens[tokenIndex(TokenKind::plain)]);
        } else {
          std::size_t cursor = 0;
          for (const Token& token : line.tokens) {
            const std::size_t a = std::min(token.dispStart, maxCp);
            const std::size_t b = std::min(token.dispEnd, maxCp);
            if (a > cursor) {
              drawRange(cursor, a, palette.tokens[tokenIndex(TokenKind::plain)]);
            }
            if (b > a) {
              const std::size_t kindIndex = tokenIndex(token.kind);
              Color ink = palette.tokens[kindIndex];
              if (token.color != kNoColor) ink = token.color;
              drawRange(a, b, ink);
            }
            if (b > cursor) cursor = b;
          }
          if (cursor < maxCp) {
            drawRange(cursor, maxCp,
                      palette.tokens[tokenIndex(TokenKind::plain)]);
          }
        }
      };
      if (resolved->chunks.empty()) {
        drawPart(*resolved, 0);
      } else {
        Line part;
        for (auto k = chunkAtX(*resolved, scrollXValue); k < resolved->chunks.size(); ++k) {
          const int x = resolved->chunks[k].x;
          if (x - scrollXValue >= contentRight - textX) break;
          layoutChunk(*resolved, k, part);
          drawPart(part, x);
        }
      }
    }

    if (owner->focused && owner->caretVisible && !selecting &&
        drag == Drag::none) {
      const std::size_t index = lineForOffset(caretPos);
      if (index >= static_cast<std::size_t>(firstLine) &&
          index <= static_cast<std::size_t>(lastLine)) {
        Line* resolved = frame[index - static_cast<std::size_t>(firstLine)];
        if (resolved != nullptr) {
          const Line& line = *resolved;
          const std::size_t local =
              std::min(caretPos - line.docStart, line.raw.size());
          const int caretX = byteX(line, local);
          const int x = textX + caretX - scrollXValue;
          const int y =
              top + displayRow(index) * lineHeightPx - scrollValue;
          const int bar = std::max(1, px(1));
          if (x + bar > textX && x < contentRight &&
              y + lineHeightPx > 0 && y < height) {
            canvas.fillRect(Rect{x, y, x + bar, y + lineHeightPx},
                            palette.caret);
          }
        }
      }
    }
    canvas.popClip();
  }

  if (!owner->scrollBarVisibility_.shown(*owner)) return;
  ScrollBarStyle barStyle = scrollStyle;
  bool customTrack = false;
  bool customThumb = false;
  if (owner->highlightColors.isDict()) {
    const Value::List& keys = owner->highlightColors.dictKeys();
    for (std::size_t i = 0; i < keys.size(); ++i) {
      const std::string key = keys[i].toString();
      if (key == "scroll_track") customTrack = true;
      if (key == "scroll_thumb") customThumb = true;
    }
  }
  if (customTrack) {
    barStyle.track = palette.scrollTrack;
  } else {
    barStyle.track = kNoColor;
  }
  const Theme& th = owner->theme();
  const Color thumbColor = customThumb ? palette.scrollThumb : th.scrollThumb;
  const Color hotColor = th.scrollThumbHover;
  ScrollBarState barState = scrollBar;
  if (drag == Drag::vThumb) {
    barState.drag = 1;
  } else if (drag == Drag::hThumb) {
    barState.drag = 2;
  }
  scrollBarDraw(canvas,
                Rect{0, topPad(), owner->bounds().width(),
                     owner->bounds().height()},
                owner->dpi(), barStyle, barState, vThumbRect(), hThumbRect(),
                thumbColor, hotColor);
}

void CodeEditor::Impl::applySpecStyle(const LanguageSpec& spec) {
  bool changed = false;
  if (spec.hasFontSize && spec.fontSize != owner->fontSize) {
    owner->fontSize = spec.fontSize;
    changed = true;
  }
  if (spec.hasBold && spec.bold != owner->bold) {
    owner->bold = spec.bold;
    changed = true;
  }
  if (spec.hasLineHeight && spec.lineHeight != owner->lineHeight) {
    owner->lineHeight = spec.lineHeight;
    changed = true;
  }
  if (spec.hasLineNumbers && spec.lineNumbers != owner->showLineNumbers) {
    owner->showLineNumbers = spec.lineNumbers;
    changed = true;
  }
  if (spec.hasReadOnly && spec.readOnly != owner->readOnly) {
    owner->readOnly = spec.readOnly;
    changed = true;
  }
  if (spec.hasHighlight && spec.highlight != owner->highlight) {
    owner->highlight = spec.highlight;
    changed = true;
  }
  if (changed) {
    markOffsetsDirty();
    markTokensDirty();
    ensureCaretVisible();
    owner->invalidateSelf();
  }
}

bool CodeEditor::Impl::setHighlightImpl(const std::string& lang,
                                        const Value& rules) {
  if (!rules.isDict()) return false;
  std::string id = normalizeLanguageId(lang);
  if (id.empty()) id = "plaintext";

  const Value::List& keys = rules.dictKeys();
  const Value::List& values = rules.dictValues();
  auto findRule = [&](const char* name) -> const Value* {
    for (std::size_t i = 0; i < keys.size() && i < values.size(); ++i) {
      if (keys[i].toString() == name) return &values[i];
    }
    return nullptr;
  };

  LanguageSpec spec;
  bool inherited = false;
  if (const Value* baseValue = findRule("base")) {
    if (!baseValue->isNone()) {
      const std::string baseId = normalizeLanguageId(baseValue->toString());
      spec = specFor(baseId);
      spec.base = baseId;
      inherited = true;
    }
  }
  spec.id = id;
  if (const Value* v = findRule("ignore_case")) {
    spec.caseInsensitive = v->toBool();
  }
  if (const Value* v = findRule("font_size")) {
    spec.hasFontSize = true;
    spec.fontSize = std::max(1, static_cast<int>(v->toInt()));
  }
  if (const Value* v = findRule("bold")) {
    spec.hasBold = true;
    spec.bold = v->toBool();
  }
  if (const Value* v = findRule("line_height")) {
    spec.hasLineHeight = true;
    spec.lineHeight = std::max(0, static_cast<int>(v->toInt()));
  }
  if (const Value* v = findRule("line_numbers")) {
    spec.hasLineNumbers = true;
    spec.lineNumbers = v->toBool();
  }
  if (const Value* v = findRule("read_only")) {
    spec.hasReadOnly = true;
    spec.readOnly = v->toBool();
  }
  if (const Value* v = findRule("highlight")) {
    spec.hasHighlight = true;
    spec.highlight = v->toBool();
  }
  if (!inherited) spec.rules.clear();
  if (const Value* rulesValue = findRule("rules")) {
    if (rulesValue->isSequence()) {
      for (const Value& item : rulesValue->asList()) {
        if (!item.isDict()) continue;
        const Value::List& rkeys = item.dictKeys();
        const Value::List& rvalues = item.dictValues();
        auto get = [&](const char* name) -> const Value* {
          for (std::size_t i = 0; i < rkeys.size() && i < rvalues.size();
               ++i) {
            if (rkeys[i].toString() == name) return &rvalues[i];
          }
          return nullptr;
        };
        const Value* regexValue = get("regex");
        if (regexValue == nullptr || regexValue->isNone()) continue;
        std::string type;
        std::string endPattern;
        std::string color;
        if (const Value* v = get("type")) type = v->toString();
        if (const Value* v = get("end")) endPattern = v->toString();
        if (const Value* v = get("color")) color = v->toString();
        HighlightRule rule;
        if (compileRule(regexValue->toString(), endPattern, type, color,
                        spec.caseInsensitive, &rule)) {
          spec.rules.push_back(std::move(rule));
        }
      }
    }
  }
  if (const Value* colorsValue = findRule("colors")) {
    if (colorsValue->isDict()) {
      const Value::List& ckeys = colorsValue->dictKeys();
      const Value::List& cvalues = colorsValue->dictValues();
      for (std::size_t i = 0; i < ckeys.size() && i < cvalues.size(); ++i) {
        TokenKind kind = TokenKind::plain;
        if (!tokenKindFromName(ckeys[i].toString(), &kind)) continue;
        const Color color = colorFromValue(cvalues[i]);
        if (color == kNoColor) continue;
        for (HighlightRule& rule : spec.rules) {
          if (rule.kind == kind) {
            rule.color = color;
            rule.hasColor = true;
          }
        }
      }
    }
  }
  custom[id] = std::move(spec);
  if (id == owner->language) applySpecStyle(custom[id]);
  markTokensDirty();
  owner->invalidateSelf();
  return true;
}

Value CodeEditor::Impl::getHighlightImpl(const std::string& lang) const {
  const std::string id = normalizeLanguageId(lang);
  const LanguageSpec& spec = specFor(id);
  Value::List keys;
  Value::List values;
  auto put = [&](const char* key, const Value& value) {
    keys.push_back(Value(key));
    values.push_back(value);
  };
  put("id", Value(spec.id.empty() ? id : spec.id));
  if (!spec.base.empty()) put("base", Value(spec.base));
  put("case_insensitive", Value(spec.caseInsensitive));
  if (spec.hasFontSize) {
    put("font_size", Value(static_cast<long long>(spec.fontSize)));
  }
  if (spec.hasBold) put("bold", Value(spec.bold));
  if (spec.hasLineHeight) {
    put("line_height", Value(static_cast<long long>(spec.lineHeight)));
  }
  if (spec.hasLineNumbers) put("line_numbers", Value(spec.lineNumbers));
  if (spec.hasReadOnly) put("read_only", Value(spec.readOnly));
  if (spec.hasHighlight) put("highlight", Value(spec.highlight));
  Value::List rulesOut;
  for (const HighlightRule& rule : spec.rules) {
    Value::List rkeys;
    Value::List rvalues;
    rkeys.push_back(Value("regex"));
    rvalues.push_back(Value(rule.pattern));
    if (!rule.type.empty()) {
      rkeys.push_back(Value("type"));
      rvalues.push_back(Value(rule.type));
    }
    if (rule.multiline) {
      rkeys.push_back(Value("end"));
      rvalues.push_back(Value(rule.endPattern));
    }
    if (rule.hasColor) {
      rkeys.push_back(Value("color"));
      rvalues.push_back(Value(formatColor(rule.color)));
    }
    rulesOut.push_back(Value::dict(rkeys, rvalues));
  }
  put("rules", Value::list(std::move(rulesOut)));
  return Value::dict(keys, values);
}

bool CodeEditor::Impl::resetHighlightImpl(const std::string& lang) {
  const std::string id = normalizeLanguageId(lang);
  auto it = custom.find(id);
  if (it == custom.end()) return false;
  custom.erase(it);
  markTokensDirty();
  owner->invalidateSelf();
  return true;
}

Value CodeEditor::Impl::highlightColoredSpansImpl() const {
  ensureLines();
  Value::List out;
  if (lineStarts.empty()) return Value::list(std::move(out));
  const LanguageSpec& spec = specFor(owner->language);
  const Palette palette = makePalette(owner->highlightColors);
  TokenState state;
  Line scratch;
  for (std::size_t i = 0; i < lineStarts.size(); ++i) {
    fillLine(scratch, i);
    TokenState local = state;
    tokenizeLine(scratch, local, spec, owner->highlight);
    for (const Token& token : scratch.tokens) {
      if (token.rawEnd <= token.rawStart) continue;
      // plain token 不返回：调用方用自己的正文色填充空隙，避免颜色打架。
      if (token.kind == TokenKind::plain && token.color == kNoColor) continue;
      Color ink = palette.tokens[tokenIndex(token.kind)];
      if (token.color != kNoColor) ink = token.color;
      Value::List item;
      item.push_back(Value(static_cast<long long>(scratch.docStart + token.rawStart)));
      item.push_back(Value(static_cast<long long>(scratch.docStart + token.rawEnd)));
      item.push_back(Value(std::string(kTokenKindNames[tokenIndex(token.kind)])));
      item.push_back(Value(formatColor(ink)));
      out.push_back(Value::list(std::move(item)));
    }
    state = local;
  }
  return Value::list(std::move(out));
}

Value CodeEditor::Impl::highlightSpansImpl() const {
  ensureLines();
  Value::List out;
  if (lineStarts.empty()) return Value::list(std::move(out));
  const LanguageSpec& spec = specFor(owner->language);
  TokenState state;
  Line scratch;
  for (std::size_t i = 0; i < lineStarts.size(); ++i) {
    fillLine(scratch, i);
    TokenState local = state;
    tokenizeLine(scratch, local, spec, owner->highlight);
    for (const Token& token : scratch.tokens) {
      if (token.kind == TokenKind::plain || token.rawEnd <= token.rawStart) {
        continue;
      }
      Value::List item;
      item.push_back(
          Value(static_cast<long long>(scratch.docStart + token.rawStart)));
      item.push_back(
          Value(static_cast<long long>(scratch.docStart + token.rawEnd)));
      item.push_back(Value(std::string(kTokenKindNames[tokenIndex(token.kind)])));
      out.push_back(Value::list(std::move(item)));
    }
    state = local;
  }
  return Value::list(std::move(out));
}

Value CodeEditor::Impl::languageNamesImpl() const {
  Value::List out;
  for (const std::string& name : builtinOrder) out.push_back(Value(name));
  std::vector<std::string> extra;
  for (const auto& entry : custom) {
    if (std::find(builtinOrder.begin(), builtinOrder.end(), entry.first) ==
        builtinOrder.end()) {
      extra.push_back(entry.first);
    }
  }
  std::sort(extra.begin(), extra.end());
  for (const std::string& name : extra) out.push_back(Value(name));
  return Value::list(std::move(out));
}

CodeEditor::CodeEditor() : impl_(new Impl(this)) {
  cursor = "text";
  background = kNoColor;
  borderWidth = 0;
}

CodeEditor::~CodeEditor() = default;

Size CodeEditor::measureSelf(const Size& available) {
  const int fallbackWidth = available.width > 0 ? available.width : 480;
  const int fallbackHeight =
      available.height > 0 ? available.height
                           : std::max(120, impl_->linePx() * 4 +
                                               impl_->topPad() * 2);
  return Size{fallbackWidth, fallbackHeight};
}

void CodeEditor::drawSelf(Canvas& canvas) { impl_->draw(canvas); }

bool CodeEditor::setProperty(const std::string& name, const Value& value) {
  if (name == "text") {
    std::string next = value.toString();
    if (next.find('\r') != std::string::npos) next = normalizeNewlines(next);
    if (next == text) return true;
    text = std::move(next);
    impl_->displayRows.clear();
    impl_->displayCount = 0;
    impl_->caretPos = 0;
    impl_->selectBegin = impl_->selectEnd = 0;
    impl_->lastAnchor = 0;
    impl_->desiredCol = -1;
    impl_->scrollXValue = 0;
    impl_->selecting = false;
    impl_->drag = Impl::Drag::none;
    impl_->markTextDirty();
    impl_->resetLineCache();
    if (impl_->scrollValue != 0) impl_->scrollToValue(0);
    onTextChanged();
    invalidateSelf();
    return true;
  }
  if (name == "language") {
    std::string next = normalizeLanguageId(value.toString());
    if (next.empty()) next = "plaintext";
    if (next != language) {
      language = next;
      // 切换语言时把选区/拖拽状态清干净，避免选中态残留导致新语言不重绘。
      impl_->selectBegin = impl_->selectEnd = impl_->caretPos = 0;
      impl_->lastAnchor = 0;
      impl_->selecting = false;
      impl_->drag = Impl::Drag::none;
      impl_->desiredCol = -1;
      impl_->markTokensDirty();
      impl_->markTextDirty();
      impl_->resetLineCache();
      impl_->applySpecStyle(impl_->specFor(language));
      invalidateSelf();
    }
    return true;
  }
  if (name == "read_only" || name == "readonly") {
    readOnly = value.toBool();
    return true;
  }
  if (name == "line_numbers" || name == "show_line_numbers") {
    const bool next = value.toBool();
    if (next != showLineNumbers) {
      showLineNumbers = next;
      impl_->ensureCaretVisible();
      invalidateSelf();
    }
    return true;
  }
  if (name == "highlight") {
    const bool next = value.toBool();
    if (next != highlight) {
      highlight = next;
      impl_->markTokensDirty();
      invalidateSelf();
    }
    return true;
  }
  if (name == "show_active_line") {
    const bool next = value.toBool();
    if (next != showActiveLine) {
      showActiveLine = next;
      invalidateSelf();
    }
    return true;
  }
  if (name == "highlight_colors") {
    if (value.isNone()) {
      highlightColors = Value();
    } else if (value.isDict()) {
      highlightColors = value;
    } else {
      return false;
    }
    invalidateSelf();
    return true;
  }
  if (name == "line_height") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != lineHeight) {
      lineHeight = next;
      impl_->ensureCaretVisible();
      invalidateSelf();
    }
    return true;
  }
  if (name == "tab_size") {
    const int next = std::max(1, static_cast<int>(value.toInt()));
    if (next != tabSize) {
      tabSize = next;
      impl_->markTextDirty();
      impl_->ensureCaretVisible();
      impl_->updateImeCaret();
      invalidateSelf();
    }
    return true;
  }
  if (name == "pad_x") {
    const int next = std::max(0, static_cast<int>(value.toInt()));
    if (next != padX) {
      padX = next;
      impl_->ensureCaretVisible();
      invalidateSelf();
    }
    return true;
  }
  if (name == "scroll") {
    scrollTo(static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "scroll_x") {
    scrollToX(static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "selection") {
    if (value.isNone()) {
      impl_->selectBegin = impl_->selectEnd = impl_->caretPos;
      impl_->lastAnchor = impl_->caretPos;
      invalidateSelf();
      return true;
    }
    if (!value.isSequence()) return false;
    const Value::List& items = value.asList();
    if (items.size() < 2) return false;
    const long long rawBegin = items[0].toInt();
    const long long rawEnd = items[1].toInt();
    selectRange(rawBegin < 0 ? 0 : static_cast<std::size_t>(rawBegin),
                rawEnd < 0 ? 0 : static_cast<std::size_t>(rawEnd));
    return true;
  }
  if (name == "caret") {
    const long long raw = value.toInt();
    impl_->setCaret(raw < 0 ? 0 : static_cast<std::size_t>(raw), false, true);
    return true;
  }

  if (name == "font_size") {
    const int next = std::max(1, static_cast<int>(value.toInt()));
    if (next == fontSize) return true;
  } else if (name == "bold") {
    const bool next = value.toBool();
    if (next == bold) return true;
  }

  const bool handled = View::setProperty(name, value);
  if (handled && (name == "font_size" || name == "bold")) {
    impl_->markOffsetsDirty();
    impl_->ensureCaretVisible();
    impl_->updateImeCaret();
    invalidateSelf();
  }
  return handled;
}

Value CodeEditor::getProperty(const std::string& name) const {
  if (name == "language") return Value(language);
  if (name == "read_only" || name == "readonly") return Value(readOnly);
  if (name == "line_numbers" || name == "show_line_numbers") {
    return Value(showLineNumbers);
  }
  if (name == "highlight") return Value(highlight);
  if (name == "show_active_line") return Value(showActiveLine);
  if (name == "highlight_colors") return highlightColors;
  if (name == "line_height") {
    return Value(static_cast<long long>(lineHeight));
  }
  if (name == "tab_size") return Value(static_cast<long long>(tabSize));
  if (name == "pad_x") return Value(static_cast<long long>(padX));
  if (name == "scroll") return Value(static_cast<long long>(impl_->scrollValue));
  if (name == "scroll_x") {
    return Value(static_cast<long long>(impl_->scrollXValue));
  }
  if (name == "line_count") {
    return Value(static_cast<long long>(impl_->lineCount()));
  }
  if (name == "cached_lines") {
    return Value(static_cast<long long>(impl_->lineSlots.size()));
  }
  if (name == "recycled_lines") {
    return Value(static_cast<long long>(impl_->recycledLines));
  }
  if (name == "rendered_first" || name == "rendered_last") {
    const std::size_t index =
        name == "rendered_first" ? impl_->renderedFirst : impl_->renderedLast;
    return Value(index == kNoLineIndex ? -1LL
                                       : static_cast<long long>(index));
  }
  if (name == "max_scroll") {
    return Value(static_cast<long long>(impl_->maxScroll()));
  }
  if (name == "max_scroll_x") {
    return Value(static_cast<long long>(impl_->maxScrollX()));
  }
  if (name == "scrollable") return Value(impl_->vScrollable());
  if (name == "scrollable_x") return Value(impl_->hScrollable());
  if (name == "scrollbar_visible" || name == "hscrollbar_visible") {
    return Value(scrollBarVisibility_.shown(*this) &&
                 (name == "scrollbar_visible" ? impl_->vScrollable() : impl_->hScrollable()));
  }
  if (name == "scrollbar") return scrollBarThumbValue(impl_->vThumbRect(), dpi());
  if (name == "scrollbar_x") return scrollBarThumbValue(impl_->hThumbRect(), dpi());
  if (name == "selection") return selectionIndices();
  if (name == "selected") return Value(selectedText());
  if (name == "caret") return Value(static_cast<long long>(impl_->caretPos));
  if (name == "languages") return languageNames();
  if (name == "highlight_spans") return highlightSpans();
  return View::getProperty(name);
}

bool CodeEditor::dispatchKey(const std::string& key) {
  if (!visible || !enabled || !focused) return false;
  std::string base = key;
  bool ctrl = false;
  bool shift = false;
  for (int i = 0; i < 3; ++i) {
    if (base.compare(0, 5, "Ctrl+") == 0) {
      ctrl = true;
      base.erase(0, 5);
      continue;
    }
    if (base.compare(0, 6, "Shift+") == 0) {
      shift = true;
      base.erase(0, 6);
      continue;
    }
    break;
  }

  if (ctrl) {
    if (base == "A") {
      selectAll();
      return true;
    }
    if (base == "C") return impl_->copySelectionImpl();
    if (base == "X") {
      if (readOnly) return true;
      return impl_->cutSelectionImpl();
    }
    if (base == "V") {
      if (readOnly) return true;
      return impl_->pasteClipboardImpl();
    }
  }

  if (base == "Backspace") {
    if (!readOnly) impl_->backspace(ctrl);
    return true;
  }
  if (base == "Delete") {
    if (!readOnly) impl_->eraseForward(ctrl);
    return true;
  }
  if (base == "Return") {
    if (!readOnly) impl_->insertText("\n");
    return true;
  }
  if (base == "Tab") {
    if (!readOnly) impl_->insertTab();
    return true;
  }
  if (base == "Escape") {
    impl_->selectBegin = impl_->selectEnd = impl_->caretPos;
    impl_->selecting = false;
    impl_->drag = Impl::Drag::none;
    pressed = false;
    invalidateSelf();
    return true;
  }
  if (base == "Left") return impl_->moveHorizontal(-1, shift, ctrl);
  if (base == "Right") return impl_->moveHorizontal(1, shift, ctrl);
  if (base == "Up") return impl_->moveVertical(-1, shift, false);
  if (base == "Down") return impl_->moveVertical(1, shift, false);
  if (base == "PageUp") return impl_->moveVertical(-1, shift, true);
  if (base == "PageDown") return impl_->moveVertical(1, shift, true);
  if (base == "Home") {
    if (ctrl) {
      impl_->setCaret(0, shift, true);
      return true;
    }
    return impl_->moveLineBoundary(false, shift);
  }
  if (base == "End") {
    if (ctrl) {
      impl_->setCaret(text.size(), shift, true);
      return true;
    }
    return impl_->moveLineBoundary(true, shift);
  }
  return false;
}

bool CodeEditor::dispatchText(const std::string& utf8) {
  if (!visible || !enabled || !focused || readOnly || utf8.empty()) {
    return false;
  }
  std::string filtered;
  filtered.reserve(utf8.size());
  for (char ch : utf8) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    if (byte == '\t' || (byte >= 0x20 && byte != 0x7F)) filtered.push_back(ch);
  }
  if (filtered.empty()) return false;
  impl_->insertText(filtered);
  return true;
}

bool CodeEditor::dispatchMouseDown(int windowX, int windowY) {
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
      impl_->updateCursorAt(lx, ly);
      invalidateSelf();
      return true;
    }
    if (!track.isEmpty() && track.contains(lx, ly)) {
      const int page = std::max(1, bounds().height() - impl_->px(8));
      impl_->scrollToValue(impl_->scrollValue + (ly < thumb.top ? -page : page));
      impl_->updateCursorAt(lx, ly);
      invalidateSelf();
      return true;
    }
  }
  if (impl_->hScrollable()) {
    const Rect track = impl_->hTrackRect();
    const Rect thumb = impl_->hThumbRect();
    if (scrollBarHitThumb(thumb, dpi(), local, false)) {
      impl_->selecting = false;
      pressed = true;
      impl_->drag = Impl::Drag::hThumb;
      impl_->dragGrab = lx - thumb.left;
      impl_->updateCursorAt(lx, ly);
      invalidateSelf();
      return true;
    }
    if (!track.isEmpty() && track.contains(lx, ly)) {
      const int page = std::max(1, bounds().width() - impl_->px(8));
      impl_->scrollXTo(impl_->scrollXValue + (lx < thumb.left ? -page : page));
      impl_->updateCursorAt(lx, ly);
      invalidateSelf();
      return true;
    }
  }

  const std::size_t offset = impl_->hitTestOffset(lx, ly);
  pressed = true;
  impl_->drag = Impl::Drag::select;
  impl_->selecting = true;
  impl_->desiredCol = -1;
  if (impl_->shiftGesture()) {
    std::size_t begin = 0;
    std::size_t end = 0;
    if (!impl_->selectionRange(&begin, &end)) {
      impl_->selectBegin = impl_->lastAnchor;
    }
    impl_->selectEnd = offset;
    impl_->caretPos = offset;
  } else {
    impl_->caretPos = offset;
    impl_->selectBegin = impl_->selectEnd = offset;
    impl_->lastAnchor = offset;
  }
  impl_->ensureCaretVisible();
  impl_->updateImeCaret();
  resetCaretBlink();
  invalidateSelf();
  return true;
}

bool CodeEditor::dispatchMouseUp(int windowX, int windowY) {
  const bool active = impl_->selecting || pressed ||
                      impl_->drag != Impl::Drag::none;
  if (!active) return false;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  const Rect abs = absoluteBounds();
  impl_->updateCursorAt(windowX - abs.left, windowY - abs.top);
  impl_->updateImeCaret();
  invalidateSelf();
  return true;
}

void CodeEditor::dispatchMouseMove(int windowX, int windowY) {
  CodePane::dispatchMouseMove(windowX, windowY);
  const Rect abs = absoluteBounds();
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  const Point local{lx, ly};
  const bool vHot = hovered && scrollBarHitThumb(impl_->vThumbRect(), dpi(), local, true);
  const bool hHot = hovered && scrollBarHitThumb(impl_->hThumbRect(), dpi(), local, false);
  if (impl_->scrollBar.updateHot(vHot, hHot)) invalidateSelf();
  impl_->updateCursorAt(lx, ly);
  if (impl_->drag == Impl::Drag::vThumb) {
    impl_->scrollToValue(impl_->scrollFromVThumb(ly - impl_->dragGrab));
    return;
  }
  if (impl_->drag == Impl::Drag::hThumb) {
    impl_->scrollXTo(impl_->scrollFromHThumb(lx - impl_->dragGrab));
    return;
  }
  if (!impl_->selecting || !pressed) return;
  const std::size_t offset = impl_->hitTestOffset(lx, ly);
  if (offset != impl_->selectEnd) {
    impl_->selectEnd = offset;
    impl_->caretPos = offset;
    impl_->desiredCol = -1;
    impl_->ensureCaretVisible();
    impl_->updateImeCaret();
    resetCaretBlink();
    invalidateSelf();
  }
}

void CodeEditor::dispatchMouseLeave() {
  View::dispatchMouseLeave();
  impl_->scrollBar.updateHot(false);
}

bool CodeEditor::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  const std::size_t offset = impl_->hitTestOffset(lx, ly);
  std::size_t start = offset;
  std::size_t end = offset;

  if (showLineNumbers && lx < impl_->textLeft()) {
    const std::size_t index = impl_->lineForOffset(offset);
    std::size_t lineStart = 0;
    std::size_t lineEnd = 0;
    if (impl_->lineBounds(index, &lineStart, &lineEnd, nullptr)) {
      start = lineStart;
      end = lineEnd;
    }
  } else if (offset < text.size()) {
    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(text, offset, &cp, &len);
    if (len > 0) {
      if (isWordChar(cp)) {
        start = offset;
        while (start > 0) {
          const std::size_t prev = utf8Prev(text, start);
          int prevCp = 0;
          std::size_t prevLen = 0;
          decodeUtf8(text, prev, &prevCp, &prevLen);
          if (!isWordChar(prevCp)) break;
          start = prev;
        }
        end = offset;
        while (end < text.size()) {
          int endCp = 0;
          std::size_t endLen = 0;
          decodeUtf8(text, end, &endCp, &endLen);
          if (endLen == 0 || !isWordChar(endCp)) break;
          end += endLen;
        }
      } else {
        end = offset + len;
      }
    }
  }

  impl_->selectBegin = start;
  impl_->selectEnd = end;
  impl_->caretPos = end;
  impl_->lastAnchor = start;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->desiredCol = -1;
  impl_->ensureCaretVisible();
  impl_->updateImeCaret();
  resetCaretBlink();
  invalidateSelf();
  return true;
}

void CodeEditor::setDisplayRows(std::vector<int> rows, int count) {
  impl_->displayRows = std::move(rows);
  impl_->displayCount = count;
  invalidateSelf();
}

int CodeEditor::linePixels() const { return impl_->linePx(); }

bool CodeEditor::continuesGestureOutsideWindow() const {
  return impl_->selecting || impl_->drag != Impl::Drag::none ||
         View::continuesGestureOutsideWindow();
}

void CodeEditor::cancelGesture() {
  const bool active = impl_->selecting || pressed ||
                      impl_->drag != Impl::Drag::none;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  if (active) invalidateSelf();
}

void CodeEditor::toggleCaretBlink() {
  if (impl_->selecting || impl_->drag != Impl::Drag::none) return;
  caretVisible = !caretVisible;
  invalidateSelf();
}

void CodeEditor::clearFocus() {
  std::size_t begin = 0;
  std::size_t end = 0;
  const bool hadSelection = impl_->selectionRange(&begin, &end);
  impl_->lastAnchor = hadSelection ? impl_->selectBegin : impl_->caretPos;
  impl_->selectBegin = impl_->selectEnd = impl_->caretPos;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  impl_->desiredCol = -1;
  View::clearFocus();
  if (hadSelection) invalidateSelf();
}

void CodeEditor::selectAll() {
  impl_->selectBegin = 0;
  impl_->selectEnd = text.size();
  impl_->caretPos = text.size();
  impl_->lastAnchor = 0;
  impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  impl_->desiredCol = -1;
  impl_->ensureCaretVisible();
  impl_->updateImeCaret();
  resetCaretBlink();
  invalidateSelf();
}

void CodeEditor::selectRange(std::size_t begin, std::size_t end) {
  const std::size_t size = text.size();
  begin = std::min(begin, size);
  end = std::min(end, size);
  impl_->selectBegin = begin;
  impl_->selectEnd = end;
  impl_->caretPos = end;
  impl_->lastAnchor = begin;
  impl_->selecting = false;
  impl_->drag = Impl::Drag::none;
  impl_->desiredCol = -1;
  impl_->ensureCaretVisible();
  impl_->updateImeCaret();
  resetCaretBlink();
  invalidateSelf();
}

std::string CodeEditor::selectedText() const {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!impl_->selectionRange(&begin, &end)) return std::string();
  return text.substr(begin, end - begin);
}

Value CodeEditor::selectionIndices() const {
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!impl_->selectionRange(&begin, &end)) return Value();
  Value::List out;
  out.push_back(Value(static_cast<long long>(begin)));
  out.push_back(Value(static_cast<long long>(end)));
  return Value::list(std::move(out));
}

bool CodeEditor::copySelection() { return impl_->copySelectionImpl(); }

bool CodeEditor::cutSelection() { return impl_->cutSelectionImpl(); }

bool CodeEditor::pasteClipboard() { return impl_->pasteClipboardImpl(); }

void CodeEditor::scrollTo(int offset) { impl_->scrollToValue(offset); }

void CodeEditor::scrollToX(int offset) { impl_->scrollXTo(offset); }

int CodeEditor::scrollY() const { return impl_->scrollValue; }

int CodeEditor::scrollX() const { return impl_->scrollXValue; }

int CodeEditor::lineCount() const { return impl_->lineCount(); }

int CodeEditor::maxScroll() const { return impl_->maxScroll(); }

int CodeEditor::maxScrollX() const { return impl_->maxScrollX(); }

bool CodeEditor::setHighlight(const std::string& lang, const Value& rules) {
  return impl_->setHighlightImpl(lang, rules);
}

Value CodeEditor::getHighlight(const std::string& lang) const {
  return impl_->getHighlightImpl(lang);
}

bool CodeEditor::resetHighlight(const std::string& lang) {
  return impl_->resetHighlightImpl(lang);
}

bool CodeEditor::loadLanguageFile(const std::string& path) {
  std::string json;
  if (!native::readTextFile(path, &json)) return false;
  std::string id = path;
  const std::size_t slash = id.find_last_of("/\\");
  if (slash != std::string::npos) id = id.substr(slash + 1);
  const std::size_t dot = id.find_last_of('.');
  if (dot != std::string::npos) id = id.substr(0, dot);
  id = normalizeLanguageId(id);
  if (id.empty()) return false;
  LanguageSpec spec;
  if (!parseLanguageConfig(id, json, &spec)) return false;
  if (spec.id.empty()) spec.id = id;
  const std::string parsedId = spec.id;
  impl_->custom[parsedId] = std::move(spec);
  if (parsedId == language) impl_->applySpecStyle(impl_->specFor(parsedId));
  impl_->markTokensDirty();
  invalidateSelf();
  return true;
}

Value CodeEditor::highlightSpans() const { return impl_->highlightSpansImpl(); }

Value CodeEditor::highlightColoredSpans() const {
  return impl_->highlightColoredSpansImpl();
}

Value CodeEditor::languageNames() const { return impl_->languageNamesImpl(); }

}  // namespace ui
}  // namespace aipy
