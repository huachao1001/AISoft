#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

enum class LangKind : std::uint8_t {
  plain = 0,
  generic,
  css,
  json,
  markup,
  markdown,
  config,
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

struct LanguageSpec {
  std::string id;
  std::string base;
  LangKind kind = LangKind::generic;
  bool caseInsensitive = false;
  bool preprocessor = false;
  bool sqlDoubledQuote = false;
  bool hashNeedsSpace = false;
  bool dollarVariable = false;
  bool atDecorator = false;
  bool multilineBacktick = false;
  std::vector<std::string> keywords;
  std::vector<std::string> types;
  std::vector<std::string> builtins;
  std::vector<std::string> constants;
  std::vector<std::string> lineComments;
  std::vector<std::string> strings;
  std::vector<std::pair<std::string, std::string>> blockComments;
  std::string operators = "+-*/%=!<>&|^~?";
  std::array<Color, kTokenKindCount> colors{};
  std::unordered_set<std::string> keywordSet;
  std::unordered_set<std::string> typeSet;
  std::unordered_set<std::string> builtinSet;
  std::unordered_set<std::string> constantSet;
};

void fillWordSet(const std::vector<std::string>& words, bool caseInsensitive,
                 std::unordered_set<std::string>* out) {
  out->clear();
  for (const std::string& word : words) {
    out->insert(caseInsensitive ? lowerAscii(word) : word);
  }
}

void finalizeSpec(LanguageSpec& spec) {
  fillWordSet(spec.keywords, spec.caseInsensitive, &spec.keywordSet);
  fillWordSet(spec.types, spec.caseInsensitive, &spec.typeSet);
  fillWordSet(spec.builtins, spec.caseInsensitive, &spec.builtinSet);
  fillWordSet(spec.constants, spec.caseInsensitive, &spec.constantSet);
  std::sort(spec.strings.begin(), spec.strings.end(),
            [](const std::string& a, const std::string& b) {
              return a.size() > b.size();
            });
  std::sort(spec.lineComments.begin(), spec.lineComments.end(),
            [](const std::string& a, const std::string& b) {
              return a.size() > b.size();
            });
  std::sort(spec.blockComments.begin(), spec.blockComments.end(),
            [](const std::pair<std::string, std::string>& a,
               const std::pair<std::string, std::string>& b) {
              return a.first.size() > b.first.size();
            });
}

bool containsWord(const std::unordered_set<std::string>& set,
                  const std::string& word, bool caseInsensitive) {
  if (caseInsensitive) return set.count(lowerAscii(word)) > 0;
  return set.count(word) > 0;
}

LanguageSpec makeLanguage(LangKind kind = LangKind::generic) {
  LanguageSpec spec;
  spec.kind = kind;
  return spec;
}

void putLanguage(std::unordered_map<std::string, LanguageSpec>& out,
                 std::vector<std::string>& order, LanguageSpec spec) {
  if (spec.id.empty()) spec.id = "plaintext";
  finalizeSpec(spec);
  if (order.end() == std::find(order.begin(), order.end(), spec.id)) {
    order.push_back(spec.id);
  }
  out[spec.id] = std::move(spec);
}

void buildBuiltinLanguages(std::unordered_map<std::string, LanguageSpec>& out,
                           std::vector<std::string>& order,
                           LanguageSpec* fallback) {
  auto appendWords = [](std::vector<std::string>& dst, const char* words) {
    const std::vector<std::string> more = splitWords(words);
    dst.insert(dst.end(), more.begin(), more.end());
  };
  LanguageSpec plain = makeLanguage(LangKind::plain);
  plain.id = "plaintext";
  putLanguage(out, order, plain);
  *fallback = makeLanguage();

  LanguageSpec python = makeLanguage();
  python.id = "python";
  python.keywords = splitWords(
      "and as assert async await break class continue def del elif else except "
      "finally for from global if import in is lambda nonlocal not or pass raise "
      "return try while with yield match case");
  python.types = splitWords(
      "int float str bool list dict set tuple bytes object type range Any "
      "Optional List Dict Tuple Set Callable Union Iterable Iterator Generator "
      "Sequence Mapping MutableMapping TextIO BinaryIO");
  python.builtins = splitWords(
      "print len range open enumerate zip map filter sum min max abs all any "
      "sorted reversed isinstance issubclass super getattr setattr hasattr "
      "input repr iter next id hash round pow divmod bin hex oct ord chr format "
      "vars dir globals locals exec eval compile");
  python.constants = splitWords("True False None NotImplemented Ellipsis");
  python.lineComments = {"#"};
  python.strings = {"\"\"\"", "'''", "\"", "'"};
  python.operators = "+-*/%=!<>&|^~@";
  python.atDecorator = true;
  putLanguage(out, order, python);

  LanguageSpec html = makeLanguage(LangKind::markup);
  html.id = "html";
  html.blockComments = {{"<!--", "-->"}};
  html.strings = {"\"", "'"};
  putLanguage(out, order, html);

  LanguageSpec xml = makeLanguage(LangKind::markup);
  xml.id = "xml";
  xml.blockComments = {{"<!--", "-->"}};
  xml.strings = {"\"", "'"};
  putLanguage(out, order, xml);

  LanguageSpec css = makeLanguage(LangKind::css);
  css.id = "css";
  css.blockComments = {{"/*", "*/"}};
  css.strings = {"\"", "'"};
  css.keywords = splitWords(
      "@media @import @charset @keyframes @font-face @supports @layer "
      "@container @page @namespace");
  css.constants = splitWords(
      "inherit initial unset revert none auto block inline flex grid hidden "
      "visible absolute relative fixed sticky solid dashed dotted transparent "
      "currentColor");
  putLanguage(out, order, css);

  LanguageSpec js = makeLanguage();
  js.id = "javascript";
  js.keywords = splitWords(
      "as async await break case catch class const continue debugger default "
      "delete do else export extends finally for from function get if import in "
      "instanceof let new of return set static super switch this throw try "
      "typeof var void while with yield");
  js.types = splitWords(
      "Array ArrayBuffer BigInt Boolean Date Error Function Map Number Object "
      "Promise Proxy RegExp Set String Symbol WeakMap WeakSet URL");
  js.builtins = splitWords(
      "console window document Math JSON Date Object Array String Number Boolean "
      "Promise Set Map parseInt parseFloat isNaN isFinite setTimeout "
      "setInterval clearTimeout clearInterval fetch require module exports "
      "process Buffer");
  js.constants = splitWords("true false null undefined NaN Infinity");
  js.lineComments = {"//"};
  js.blockComments = {{"/*", "*/"}};
  js.strings = {"`", "\"", "'"};
  js.multilineBacktick = true;
  putLanguage(out, order, js);

  LanguageSpec ts = js;
  ts.id = "typescript";
  ts.base = "javascript";
  appendWords(ts.keywords,
              "interface type enum implements declare namespace abstract "
              "readonly public private protected as is keyof infer asserts "
              "override satisfies");
  appendWords(ts.types,
              "Record Partial Required Readonly Pick Omit Exclude Extract "
              "NonNullable ReturnType Parameters Awaited unknown never any void "
              "string number boolean symbol bigint object");
  ts.constants.push_back("never");
  putLanguage(out, order, ts);

  LanguageSpec json = makeLanguage(LangKind::json);
  json.id = "json";
  json.strings = {"\""};
  json.constants = splitWords("true false null");
  json.lineComments = {"//"};
  json.blockComments = {{"/*", "*/"}};
  putLanguage(out, order, json);
  LanguageSpec c = makeLanguage();
  c.id = "c";
  c.preprocessor = true;
  c.keywords = splitWords(
      "auto break case const continue default do else enum extern for goto if "
      "inline register restrict return sizeof static struct switch typedef union "
      "volatile while _Alignas _Alignof _Atomic _Generic _Noreturn "
      "_Static_assert _Thread_local");
  c.types = splitWords(
      "void char short int long float double signed unsigned bool size_t "
      "ptrdiff_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t "
      "uint64_t FILE");
  c.constants = splitWords("NULL true false");
  c.lineComments = {"//"};
  c.blockComments = {{"/*", "*/"}};
  c.strings = {"\"", "'"};
  putLanguage(out, order, c);

  LanguageSpec cpp = c;
  cpp.id = "cpp";
  cpp.base = "c";
  appendWords(cpp.keywords,
              "alignas alignof and and_eq asm bitand bitor catch class compl "
              "concept consteval constexpr constinit const_cast co_await "
              "co_return co_yield decltype delete dynamic_cast explicit export "
              "friend mutable namespace new noexcept not not_eq operator or "
              "or_eq private protected public reinterpret_cast requires "
              "static_assert static_cast template this thread_local throw try "
              "typeid typename using virtual wchar_t xor xor_eq override final");
  appendWords(cpp.types,
              "string vector map unordered_map set unordered_set pair unique_ptr "
              "shared_ptr weak_ptr optional variant string_view span size_t "
              "nullptr_t ostream istream");
  cpp.constants.push_back("nullptr");
  putLanguage(out, order, cpp);

  LanguageSpec java = makeLanguage();
  java.id = "java";
  java.keywords = splitWords(
      "abstract assert break case catch class const continue default do else "
      "enum extends final finally for goto if implements import instanceof "
      "interface native new package private protected public return static "
      "strictfp super switch synchronized this throw throws transient try var "
      "void volatile while record sealed permits yield");
  java.types = splitWords(
      "boolean byte char double float int long short String Object Integer Long "
      "Double Float Boolean Character Byte Short List Map Set ArrayList HashMap "
      "HashSet Optional Stream");
  java.constants = splitWords("true false null");
  java.lineComments = {"//"};
  java.blockComments = {{"/*", "*/"}};
  java.strings = {"\"\"\"", "\"", "'"};
  putLanguage(out, order, java);

  LanguageSpec csharp = makeLanguage();
  csharp.id = "csharp";
  csharp.preprocessor = true;
  csharp.keywords = splitWords(
      "abstract as base bool break byte case catch char checked class const "
      "continue decimal default delegate do double else enum event explicit "
      "extern finally fixed float for foreach goto if implicit in int interface "
      "internal is lock long namespace new null object operator out override "
      "params private protected public readonly ref return sbyte sealed short "
      "sizeof stackalloc static string struct switch this throw true try typeof "
      "uint ulong unchecked unsafe ushort using virtual void volatile while async "
      "await var record init with yield partial");
  csharp.types = splitWords(
      "String Int32 Int64 Double Boolean Object List Dictionary IEnumerable Task "
      "DateTime Guid Stream Span Memory");
  csharp.constants = splitWords("true false null");
  csharp.lineComments = {"//"};
  csharp.blockComments = {{"/*", "*/"}};
  csharp.strings = {"\"", "'"};
  putLanguage(out, order, csharp);

  LanguageSpec go = makeLanguage();
  go.id = "go";
  go.keywords = splitWords(
      "break default func interface select case defer go map struct chan else "
      "goto package switch const fallthrough if range type continue for import "
      "return var");
  go.types = splitWords(
      "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 "
      "int64 rune string uint uint8 uint16 uint32 uint64 uintptr any");
  go.builtins = splitWords(
      "append cap close complex copy delete imag len make new panic print "
      "println real recover");
  go.constants = splitWords("true false iota nil");
  go.lineComments = {"//"};
  go.blockComments = {{"/*", "*/"}};
  go.strings = {"`", "\"", "'"};
  go.multilineBacktick = true;
  putLanguage(out, order, go);

  LanguageSpec rust = makeLanguage();
  rust.id = "rust";
  rust.keywords = splitWords(
      "as async await break const continue crate dyn else enum extern fn for if "
      "impl in let loop match mod move mut pub ref return self Self static struct "
      "super trait type unsafe use where while");
  rust.types = splitWords(
      "bool char str i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 "
      "String Vec Option Result Box Rc Arc HashMap HashSet Cow Path PathBuf "
      "OsString");
  rust.builtins = splitWords(
      "Some None Ok Err vec println format panic assert macro_rules");
  rust.constants = splitWords("true false");
  rust.lineComments = {"//"};
  rust.blockComments = {{"/*", "*/"}};
  rust.strings = {"\"", "'"};
  putLanguage(out, order, rust);
  LanguageSpec kotlin = makeLanguage();
  kotlin.id = "kotlin";
  kotlin.keywords = splitWords(
      "as break class continue do else for fun if in interface is object package "
      "return super this throw try typealias val var when while by catch "
      "constructor delegate dynamic field file finally get import init param "
      "property receiver set setparam where actual abstract annotation companion "
      "const crossinline data enum expect external final infix inline inner "
      "internal lateinit noinline open operator out override private protected "
      "public reified sealed suspend tailrec vararg");
  kotlin.types = splitWords(
      "Int Long Short Byte Float Double Boolean Char String Any Unit Nothing "
      "List Map Set MutableList Array");
  kotlin.constants = splitWords("true false null");
  kotlin.lineComments = {"//"};
  kotlin.blockComments = {{"/*", "*/"}};
  kotlin.strings = {"\"\"\"", "\"", "'"};
  putLanguage(out, order, kotlin);

  LanguageSpec ruby = makeLanguage();
  ruby.id = "ruby";
  ruby.keywords = splitWords(
      "alias and begin break case class def defined do else elsif end ensure for "
      "if in module next not or redo rescue retry return self super then undef "
      "unless until when while yield require require_relative attr_reader "
      "attr_writer attr_accessor");
  ruby.builtins = splitWords(
      "puts print p gets raise loop lambda proc rand sleep");
  ruby.constants = splitWords("true false nil");
  ruby.lineComments = {"#"};
  ruby.strings = {"\"", "'"};
  ruby.dollarVariable = true;
  putLanguage(out, order, ruby);

  LanguageSpec php = makeLanguage();
  php.id = "php";
  php.keywords = splitWords(
      "abstract and array as break callable case catch class clone const continue "
      "declare default do echo else elseif empty enddeclare endfor endforeach "
      "endif endswitch endwhile enum extends final finally fn for foreach "
      "function global goto if implements include include_once instanceof "
      "insteadof interface isset list match namespace new or print private "
      "protected public readonly require require_once return static switch throw "
      "trait try unset use var while xor yield");
  php.types = splitWords(
      "int float string bool array object mixed void never iterable callable "
      "self parent static");
  php.builtins = splitWords(
      "strlen count array_map array_filter implode explode json_encode "
      "json_decode str_replace preg_match sprintf printf var_dump");
  php.constants = splitWords("true false null TRUE FALSE NULL");
  php.lineComments = {"//", "#"};
  php.blockComments = {{"/*", "*/"}};
  php.strings = {"\"", "'"};
  php.dollarVariable = true;
  putLanguage(out, order, php);

  LanguageSpec markdown = makeLanguage(LangKind::markdown);
  markdown.id = "markdown";
  markdown.strings = {"`"};
  putLanguage(out, order, markdown);

  LanguageSpec sql = makeLanguage();
  sql.id = "sql";
  sql.caseInsensitive = true;
  sql.sqlDoubledQuote = true;
  sql.keywords = splitWords(
      "SELECT FROM WHERE INSERT INTO VALUES UPDATE SET DELETE CREATE TABLE ALTER "
      "DROP INDEX VIEW JOIN LEFT RIGHT INNER OUTER FULL ON AS AND OR NOT IS IN "
      "LIKE BETWEEN GROUP BY ORDER HAVING LIMIT OFFSET UNION ALL DISTINCT CASE "
      "WHEN THEN ELSE END EXISTS PRIMARY KEY FOREIGN REFERENCES UNIQUE DEFAULT "
      "CONSTRAINT CHECK IF BEGIN COMMIT ROLLBACK TRANSACTION PROCEDURE FUNCTION "
      "TRIGGER RETURN DECLARE");
  sql.types = splitWords(
      "INT INTEGER BIGINT SMALLINT VARCHAR CHAR TEXT DATE DATETIME TIMESTAMP "
      "DECIMAL NUMERIC FLOAT DOUBLE BOOLEAN BLOB JSON");
  sql.builtins = splitWords(
      "COUNT SUM AVG MIN MAX COALESCE IFNULL NOW CURRENT_DATE CURRENT_TIME "
      "CURRENT_TIMESTAMP CAST CONVERT LOWER UPPER LENGTH SUBSTRING TRIM ROUND");
  sql.constants = splitWords("TRUE FALSE NULL");
  sql.lineComments = {"--"};
  sql.blockComments = {{"/*", "*/"}};
  sql.strings = {"'", "\"", "`"};
  putLanguage(out, order, sql);

  LanguageSpec shell = makeLanguage();
  shell.id = "shell";
  shell.hashNeedsSpace = true;
  shell.dollarVariable = true;
  shell.keywords = splitWords(
      "if then else elif fi for while until do done case esac function in select "
      "time coproc return exit export local readonly declare typeset unset shift "
      "source alias unalias break continue eval exec trap set");
  shell.builtins = splitWords(
      "echo printf read cd pwd test grep sed awk find xargs sort uniq head tail "
      "cat cut tr wc chmod chown mkdir rm cp mv ln touch ls env");
  shell.constants = splitWords("true false");
  shell.lineComments = {"#"};
  shell.strings = {"\"", "'", "`"};
  putLanguage(out, order, shell);

  LanguageSpec batch = makeLanguage();
  batch.id = "batch";
  batch.caseInsensitive = true;
  batch.lineComments = {"REM", "::"};
  batch.keywords = splitWords(
      "if else for in do goto call set echo exit endlocal setlocal shift pause "
      "start title cd copy del move mkdir rmdir ren type find findstr");
  batch.strings = {"\""};
  putLanguage(out, order, batch);

  LanguageSpec powershell = makeLanguage();
  powershell.id = "powershell";
  powershell.caseInsensitive = true;
  powershell.dollarVariable = true;
  powershell.keywords = splitWords(
      "if else elseif switch foreach for while do until break continue return "
      "function param begin process end try catch finally throw trap class enum "
      "using namespace filter workflow parallel sequence in");
  powershell.builtins = splitWords(
      "Write-Host Write-Output Get-ChildItem Get-Content Set-Content Get-Item "
      "Set-Item Remove-Item New-Item Copy-Item Move-Item Get-Command "
      "Get-Process Start-Process Stop-Process Select-Object Where-Object "
      "ForEach-Object Sort-Object Measure-Object ConvertTo-Json ConvertFrom-Json "
      "Invoke-WebRequest");
  powershell.constants = splitWords("$true $false $null");
  powershell.lineComments = {"#"};
  powershell.blockComments = {{"<#", "#>"}};
  powershell.strings = {"\"", "'"};
  putLanguage(out, order, powershell);

  LanguageSpec yaml = makeLanguage(LangKind::config);
  yaml.id = "yaml";
  yaml.hashNeedsSpace = true;
  yaml.constants = splitWords("true false null yes no on off");
  yaml.lineComments = {"#"};
  yaml.strings = {"\"", "'"};
  putLanguage(out, order, yaml);

  LanguageSpec toml = makeLanguage(LangKind::config);
  toml.id = "toml";
  toml.hashNeedsSpace = true;
  toml.constants = splitWords("true false");
  toml.lineComments = {"#"};
  toml.strings = {"\"\"\"", "'''", "\"", "'"};
  putLanguage(out, order, toml);

  LanguageSpec ini = makeLanguage(LangKind::config);
  ini.id = "ini";
  ini.hashNeedsSpace = true;
  ini.constants = splitWords("true false yes no");
  ini.lineComments = {";", "#"};
  ini.strings = {"\"", "'"};
  putLanguage(out, order, ini);

  LanguageSpec swift = makeLanguage();
  swift.id = "swift";
  swift.atDecorator = true;
  swift.keywords = splitWords(
      "associatedtype class deinit enum extension fileprivate func import init "
      "inout internal let open operator private precedencegroup protocol public "
      "rethrows static struct subscript typealias var break case catch continue "
      "default defer do else fallthrough for guard if in repeat return throw "
      "switch where while as await async is nil super self Self throws try some "
      "any actor consuming borrowing sending nonisolated isolated package");
  swift.types = splitWords(
      "Int Int8 Int16 Int32 Int64 UInt UInt8 UInt16 UInt32 UInt64 Float Double "
      "Bool String Character Array Dictionary Set Optional Result Void Any "
      "AnyObject Never Error");
  swift.builtins = splitWords(
      "print abs min max map filter reduce zip stride sqrt pow assert fatalError");
  swift.constants = splitWords("true false nil");
  swift.lineComments = {"//"};
  swift.blockComments = {{"/*", "*/"}};
  swift.strings = {"\"\"\"", "\""};
  putLanguage(out, order, swift);

  LanguageSpec dart = makeLanguage();
  dart.id = "dart";
  dart.atDecorator = true;
  dart.keywords = splitWords(
      "abstract as assert async await base break case catch class const continue "
      "covariant default deferred do dynamic else enum export extends extension "
      "external factory false final finally for Function get hide if implements "
      "import in interface is late library mixin new null on operator part "
      "required rethrow return sealed set show static super switch sync this "
      "throw true try typedef var void when while with yield");
  dart.types = splitWords(
      "int double num String bool List Map Set Iterable Future Stream Duration "
      "DateTime Object dynamic void");
  dart.builtins = splitWords("print assert identical");
  dart.constants = splitWords("true false null");
  dart.lineComments = {"//"};
  dart.blockComments = {{"/*", "*/"}};
  dart.strings = {"\"\"\"", "'''", "\"", "'"};
  putLanguage(out, order, dart);

  LanguageSpec scala = makeLanguage();
  scala.id = "scala";
  scala.atDecorator = true;
  scala.keywords = splitWords(
      "abstract case catch class def do else extends false final finally for "
      "forSome if implicit import lazy match new null object override package "
      "private protected return sealed super this throw trait try true type val "
      "var while with yield given using enum export extension then derives "
      "transparent inline opaque open");
  scala.types = splitWords(
      "Int Long Short Byte Double Float Boolean Char String Unit Any AnyRef "
      "AnyVal Nothing Null Option Some None List Seq Set Map Vector Array Either "
      "Try Future");
  scala.builtins = splitWords(
      "println print require assert Seq List Map Set Vector apply range");
  scala.constants = splitWords("true false null");
  scala.lineComments = {"//"};
  scala.blockComments = {{"/*", "*/"}};
  scala.strings = {"\"\"\"", "\"", "'"};
  putLanguage(out, order, scala);

  LanguageSpec groovy = makeLanguage();
  groovy.id = "groovy";
  groovy.atDecorator = true;
  groovy.keywords = splitWords(
      "abstract as assert break case catch class const continue def default do "
      "else enum extends final finally for goto if implements import in "
      "instanceof interface native new package private protected public return "
      "static strictfp super switch synchronized this throw throws trait "
      "transient try var void volatile while");
  groovy.types = splitWords(
      "Object String Integer Long Double Float Boolean BigDecimal BigInteger "
      "List Map Set Closure GString Range");
  groovy.builtins = splitWords("println print assert each collect findAll inject");
  groovy.constants = splitWords("true false null");
  groovy.lineComments = {"//"};
  groovy.blockComments = {{"/*", "*/"}};
  groovy.strings = {"\"\"\"", "'''", "\"", "'"};
  putLanguage(out, order, groovy);

  LanguageSpec lua = makeLanguage();
  lua.id = "lua";
  lua.keywords = splitWords(
      "and break do else elseif end false for function goto if in local nil not "
      "or repeat return then true until while");
  lua.types = splitWords(
      "table string number boolean function thread userdata nil");
  lua.builtins = splitWords(
      "print pairs ipairs pcall xpcall require tonumber tostring type "
      "setmetatable getmetatable rawget rawset rawlen select next error assert "
      "table math io os coroutine");
  lua.constants = splitWords("true false nil");
  lua.lineComments = {"--"};
  lua.blockComments = {{"--[[", "]]"}};
  lua.strings = {"\"", "'"};
  putLanguage(out, order, lua);

  LanguageSpec perl = makeLanguage();
  perl.id = "perl";
  perl.dollarVariable = true;
  perl.keywords = splitWords(
      "my our local sub if elsif else unless while until for foreach do last next "
      "redo goto return package use no require BEGIN END eval die warn");
  perl.types = splitWords("SCALAR ARRAY HASH CODE GLOB REF");
  perl.builtins = splitWords(
      "print printf say open close read write chomp chop length substr index "
      "split join sort reverse push pop shift unshift keys values each exists "
      "delete map grep defined undef ref scalar bless");
  perl.constants = splitWords("undef");
  perl.lineComments = {"#"};
  perl.strings = {"\"", "'"};
  putLanguage(out, order, perl);

  LanguageSpec r = makeLanguage();
  r.id = "r";
  r.keywords = splitWords(
      "if else repeat while function for in next break return");
  r.types = splitWords(
      "numeric character logical integer complex list data.frame matrix vector "
      "factor");
  r.builtins = splitWords(
      "c length sum mean median sd var min max print cat paste paste0 apply "
      "lapply sapply vapply seq rep library require data.frame read.csv "
      "write.csv ggplot2");
  r.constants = splitWords("TRUE FALSE NULL NA NaN Inf");
  r.lineComments = {"#"};
  r.strings = {"\"", "'", "`"};
  putLanguage(out, order, r);

  LanguageSpec matlab = makeLanguage();
  matlab.id = "matlab";
  matlab.keywords = splitWords(
      "break case catch classdef continue else elseif end for function global if "
      "otherwise parfor persistent return spmd switch try while");
  matlab.types = splitWords(
      "double single logical char string cell struct table datetime duration");
  matlab.builtins = splitWords(
      "disp fprintf sprintf zeros ones eye rand randn size length numel ndims "
      "reshape linspace plot figure hold grid axis xlabel ylabel title legend");
  matlab.constants = splitWords("true false Inf NaN pi eps i j");
  matlab.lineComments = {"%"};
  matlab.blockComments = {{"%{", "%}"}};
  matlab.strings = {"\"", "'"};
  putLanguage(out, order, matlab);

  LanguageSpec haskell = makeLanguage();
  haskell.id = "haskell";
  haskell.keywords = splitWords(
      "as case class data default deriving do else forall foreign hiding if "
      "import in infix infixl infixr instance let module newtype of qualified "
      "then type where");
  haskell.types = splitWords(
      "Int Integer Float Double Bool Char String Maybe Either IO List Map Set "
      "Word");
  haskell.builtins = splitWords(
      "map filter foldl foldr zip unzip head tail length null sum product print "
      "putStrLn getLine show read");
  haskell.constants = splitWords("True False Nothing Just");
  haskell.lineComments = {"--"};
  haskell.blockComments = {{"{-", "-}"}};
  haskell.strings = {"\"", "'"};
  putLanguage(out, order, haskell);

  LanguageSpec elixir = makeLanguage();
  elixir.id = "elixir";
  elixir.atDecorator = true;
  elixir.keywords = splitWords(
      "def defp defmodule defprotocol defimpl defstruct defmacro defmacrop "
      "defguard do end fn if unless case cond with for receive after try rescue "
      "catch else when in and or not true false nil");
  elixir.types = splitWords(
      "IO Enum String List Map Kernel Atom BitString Float Function Integer PID "
      "Port Reference Tuple");
  elixir.builtins = splitWords(
      "inspect puts gets write map filter reduce each length upcase downcase "
      "split first last get put merge spawn send self");
  elixir.constants = splitWords("true false nil");
  elixir.lineComments = {"#"};
  elixir.strings = {"\"\"\"", "\"", "'"};
  putLanguage(out, order, elixir);

  LanguageSpec erlang = makeLanguage();
  erlang.id = "erlang";
  erlang.keywords = splitWords(
      "after and andalso band begin bnot bor bsl bsr bxor case catch cond div "
      "end fun if let not of or orelse receive rem try when xor");
  erlang.types = splitWords(
      "atom binary boolean float function integer list map maybe number pid port "
      "record reference tuple");
  erlang.builtins = splitWords(
      "spawn spawn_link self send exit throw error process_flag register "
      "whereis");
  erlang.constants = splitWords("true false undefined ok error");
  erlang.lineComments = {"%"};
  erlang.strings = {"\"", "'"};
  putLanguage(out, order, erlang);

  LanguageSpec zig = makeLanguage();
  zig.id = "zig";
  zig.atDecorator = true;
  zig.keywords = splitWords(
      "addrspace align allowzero and anyframe anytype asm async await break "
      "callconv catch comptime const continue defer else enum errdefer error "
      "export extern fn for if inline noalias noinline nosuspend opaque or "
      "orelse packed pub resume return linksection struct suspend switch test "
      "threadlocal try union unreachable usingnamespace var volatile while");
  zig.types = splitWords(
      "i8 i16 i32 i64 i128 u8 u16 u32 u64 u128 isize usize f16 f32 f64 f80 f128 "
      "bool void noreturn type anyerror anyopaque comptime_int comptime_float");
  zig.builtins = splitWords(
      "import sizeOf alignOf ptrCast intCast as field typeInfo This "
      "compileError embedFile");
  zig.constants = splitWords("true false null undefined");
  zig.lineComments = {"//"};
  zig.strings = {"\"", "'"};
  putLanguage(out, order, zig);

  LanguageSpec objectivec = makeLanguage();
  objectivec.id = "objectivec";
  objectivec.preprocessor = true;
  objectivec.atDecorator = true;
  objectivec.keywords = splitWords(
      "auto break case char const continue default do double else enum extern "
      "float for goto if inline int long register restrict return short signed "
      "sizeof static struct switch typedef union unsigned void volatile while id "
      "Class SEL IMP BOOL interface implementation end property synthesize "
      "dynamic protocol optional required readonly readwrite nonatomic atomic "
      "strong weak copy assign retain");
  objectivec.types = splitWords(
      "NSObject NSString NSArray NSDictionary NSNumber NSData NSDate NSError "
      "UIView UIViewController NSInteger NSUInteger CGFloat");
  objectivec.builtins = splitWords(
      "NSLog alloc init new copy mutableCopy description class "
      "respondToSelector performSelector");
  objectivec.constants = splitWords("YES NO nil Nil NULL");
  objectivec.lineComments = {"//"};
  objectivec.blockComments = {{"/*", "*/"}};
  objectivec.strings = {"\"", "'"};
  putLanguage(out, order, objectivec);

  LanguageSpec dockerfile = makeLanguage();
  dockerfile.id = "dockerfile";
  dockerfile.caseInsensitive = true;
  dockerfile.hashNeedsSpace = true;
  dockerfile.keywords = splitWords(
      "FROM RUN CMD LABEL MAINTAINER EXPOSE ENV ADD COPY ENTRYPOINT VOLUME USER "
      "WORKDIR ARG ONBUILD STOPSIGNAL HEALTHCHECK SHELL");
  dockerfile.builtins = splitWords(
      "apt-get apk yum pip npm yarn go cargo make cmake curl wget git bash sh");
  dockerfile.constants = splitWords("AS");
  dockerfile.lineComments = {"#"};
  dockerfile.strings = {"\"", "'"};
  putLanguage(out, order, dockerfile);

  LanguageSpec makefile = makeLanguage();
  makefile.id = "makefile";
  makefile.keywords = splitWords(
      "define endef ifeq ifneq ifdef ifndef else endif include -include "
      "sinclude export unexport override vpath");
  makefile.builtins = splitWords("all clean install test build");
  makefile.lineComments = {"#"};
  makefile.strings = {"\"", "'"};
  putLanguage(out, order, makefile);

  LanguageSpec cmake = makeLanguage();
  cmake.id = "cmake";
  cmake.caseInsensitive = true;
  cmake.keywords = splitWords(
      "cmake_minimum_required project add_executable add_library "
      "add_subdirectory target_link_libraries target_include_directories "
      "target_compile_definitions target_compile_options target_compile_features "
      "set unset option if elseif else endif foreach endforeach while endwhile "
      "function endfunction macro endmacro return include find_package "
      "find_library find_path find_program install configure_file message list "
      "string file math");
  cmake.builtins = splitWords(
      "CMAKE_CXX_STANDARD CMAKE_BUILD_TYPE CMAKE_SOURCE_DIR CMAKE_BINARY_DIR "
      "PROJECT_SOURCE_DIR PROJECT_BINARY_DIR");
  cmake.constants = splitWords("ON OFF TRUE FALSE YES NO");
  cmake.lineComments = {"#"};
  cmake.strings = {"\"", "'"};
  putLanguage(out, order, cmake);

  LanguageSpec graphql = makeLanguage();
  graphql.id = "graphql";
  graphql.keywords = splitWords(
      "query mutation subscription fragment on type interface union enum input "
      "scalar schema directive extend implements repeatable");
  graphql.types = splitWords("Int Float String Boolean ID");
  graphql.builtins = splitWords("skip include deprecated");
  graphql.constants = splitWords("true false null");
  graphql.lineComments = {"#"};
  graphql.strings = {"\"\"\"", "\""};
  putLanguage(out, order, graphql);

  LanguageSpec protobuf = makeLanguage();
  protobuf.id = "protobuf";
  protobuf.keywords = splitWords(
      "syntax package import option optional required repeated reserved to max "
      "returns rpc service message enum oneof map extend extensions weak public");
  protobuf.types = splitWords(
      "double float int32 int64 uint32 uint64 sint32 sint64 fixed32 fixed64 "
      "sfixed32 sfixed64 bool string bytes");
  protobuf.constants = splitWords("true false");
  protobuf.lineComments = {"//"};
  protobuf.blockComments = {{"/*", "*/"}};
  protobuf.strings = {"\"", "'"};
  putLanguage(out, order, protobuf);

  LanguageSpec nginx = makeLanguage();
  nginx.id = "nginx";
  nginx.hashNeedsSpace = true;
  nginx.keywords = splitWords(
      "http server location upstream events worker_processes worker_connections "
      "listen server_name root index proxy_pass return rewrite try_files "
      "error_page access_log error_log add_header expires ssl_certificate "
      "ssl_certificate_key fastcgi_pass include map");
  nginx.builtins = splitWords("if set geo split_clients limit_req_zone");
  nginx.constants = splitWords("on off");
  nginx.lineComments = {"#"};
  nginx.strings = {"\"", "'"};
  putLanguage(out, order, nginx);

  LanguageSpec assembly = makeLanguage();
  assembly.id = "assembly";
  assembly.caseInsensitive = true;
  assembly.keywords = splitWords(
      "mov lea push pop add sub mul imul div idiv inc dec cmp test and or xor not "
      "shl shr sar jmp je jne jz jnz jg jge jl jle ja jae jb jbe call ret leave "
      "enter nop int syscall hlt loop rep");
  assembly.types = splitWords(
      "rax rbx rcx rdx rsi rdi rbp rsp r8 r9 r10 r11 r12 r13 r14 r15 eax ebx "
      "ecx edx esi edi ebp esp r0 r1 x0");
  assembly.builtins = splitWords("section global extern db dw dd dq equ");
  assembly.lineComments = {";", "#"};
  assembly.blockComments = {{"/*", "*/"}};
  assembly.strings = {"\"", "'"};
  putLanguage(out, order, assembly);

  LanguageSpec solidity = makeLanguage();
  solidity.id = "solidity";
  solidity.keywords = splitWords(
      "pragma import contract interface library is abstract function modifier "
      "event error struct enum mapping memory storage calldata public private "
      "internal external pure view payable virtual override returns return if "
      "else for while do break continue new delete emit revert require assert "
      "try catch unchecked immutable constant constructor fallback receive using");
  solidity.types = splitWords(
      "address bool string bytes bytes32 uint uint8 uint16 uint32 uint64 uint128 "
      "uint256 int int8 int16 int32 int64 int128 int256");
  solidity.builtins = splitWords(
      "msg sender value data block timestamp number keccak256 abi "
      "encodeWithSelector now");
  solidity.constants = splitWords("true false");
  solidity.lineComments = {"//"};
  solidity.blockComments = {{"/*", "*/"}};
  solidity.strings = {"\"", "'"};
  putLanguage(out, order, solidity);

  LanguageSpec julia = makeLanguage();
  julia.id = "julia";
  julia.atDecorator = true;
  julia.keywords = splitWords(
      "abstract type mutable struct primitive where function macro quote begin "
      "end if elseif else for while in let local global const return break "
      "continue try catch finally throw module baremodule using import export as "
      "do isa");
  julia.types = splitWords(
      "Int Int64 Int32 Float64 Float32 Bool Char String Vector Matrix Array Dict "
      "Set Tuple Any Nothing");
  julia.builtins = splitWords(
      "println print push pop map filter reduce sum length size zeros ones range "
      "collect");
  julia.constants = splitWords("true false nothing missing");
  julia.lineComments = {"#"};
  julia.blockComments = {{"#=", "=#"}};
  julia.strings = {"\"\"\"", "\"", "'"};
  putLanguage(out, order, julia);
}

struct Token {
  std::size_t rawStart = 0;
  std::size_t rawEnd = 0;
  std::size_t dispStart = 0;
  std::size_t dispEnd = 0;
  TokenKind kind = TokenKind::plain;
};

struct TokenState {
  int mode = 0;
  int blockIndex = 0;
  std::string stringEnd;
};

// 只给当前可视区（加少量 overscan）用的行对象。素材复用同一个 Line，
// 字符串/向量 clear 后保留容量，滚出视口的行由后面的行回收覆盖。
struct Line {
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
  std::unordered_map<std::string, LanguageSpec> builtins;
  std::unordered_map<std::string, LanguageSpec> custom;
  std::vector<std::string> builtinOrder;
  LanguageSpec fallback;
  // 行索引只存每行起始字节偏移（8 字节/行），不复制行文本，也不为每行
  // 建映射表/高亮 token。真正的内容与布局只在 LineSlot 池里按需生成。
  mutable std::vector<std::size_t> lineStarts;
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
  void measureLineOffsets(Line& line) const;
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
                 TokenKind kind) const;
  bool scanString(const std::string& text, std::size_t contentStart,
                  const std::string& delim, const LanguageSpec& spec,
                  std::size_t* endPos, bool* closed) const;
  bool isLineCommentAt(const std::string& text, std::size_t pos,
                       const std::string& marker,
                       const LanguageSpec& spec) const;
  void tokenizeLine(Line& line, TokenState& state, const LanguageSpec& spec,
                    bool enabled) const;
  void tokenizeGeneric(Line& line, TokenState& state,
                       const LanguageSpec& spec) const;
  void tokenizeMarkup(Line& line, TokenState& state,
                      const LanguageSpec& spec) const;
  void tokenizeMarkdown(Line& line, const LanguageSpec& spec) const;
  const LanguageSpec& specFor(const std::string& lang) const;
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
  bool shiftGesture() const;
  void draw(Canvas& canvas);
  bool setHighlightImpl(const std::string& lang, const Value& rules);
  Value getHighlightImpl(const std::string& lang) const;
  bool resetHighlightImpl(const std::string& lang);
  Value highlightSpansImpl() const;
  Value languageNamesImpl() const;
};

CodeEditor::Impl::Impl(CodeEditor* editor) : owner(editor) {
  buildBuiltinLanguages(builtins, builtinOrder, &fallback);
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

int CodeEditor::Impl::barThickness() const { return std::max(2, px(4)); }

int CodeEditor::Impl::barHitZone() const { return std::max(8, px(10)); }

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
  const int tabs = std::max(1, owner->tabSize);
  line.docStart = start;
  line.hasNewline = hasNL;
  line.raw.clear();
  line.raw.assign(text, start, end - start);
  line.display.clear();
  line.displayToRaw.clear();
  line.displayToRaw.push_back(0);
  line.dispBoundaryBytes.clear();
  line.rawToDisp.assign(line.raw.size() + 1, 0);
  line.offsetsValid = false;
  line.offsets.clear();
  line.width = 0;
  line.tokens.clear();
  line.tokensValid = false;
  line.tokensStartState = TokenState{};
  line.tokensEndState = TokenState{};
  std::size_t col = 0;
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
  const int pixel = fontPx();
  const std::size_t chars = line.displayChars();
  std::vector<int> offs = native::runOffsets(line.display, pixel, false, true);
  if (offs.size() != chars + 1) {
    offs.clear();
    offs.reserve(chars + 1);
    offs.push_back(0);
    if (line.dispBoundaryBytes.size() == chars + 1) {
      for (std::size_t i = 1; i <= chars; ++i) {
        const std::string prefix =
            line.display.substr(0, line.dispBoundaryBytes[i]);
        offs.push_back(native::advanceText(prefix, pixel, false, true));
      }
    } else {
      offs.assign(chars + 1, 0);
    }
  }
  for (std::size_t i = 1; i < offs.size(); ++i) {
    if (offs[i] < offs[i - 1]) offs[i] = offs[i - 1];
  }
  line.offsets = std::move(offs);
  line.width = line.offsets.empty() ? 0 : line.offsets.back();
  line.offsetsValid = true;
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
  Line scratch;
  fillLine(scratch, bestIndex);
  maxLineWidth =
      native::advanceText(scratch.display, fontPx(), owner->bold, true);
}

TokenState CodeEditor::Impl::stateAtLine(std::size_t target) const {
  TokenState state;
  ensureLines();
  if (!owner->highlight || lineStarts.empty()) return state;
  const LanguageSpec& spec = specFor(owner->language);
  if (spec.kind == LangKind::plain) return state;
  if (target >= lineStarts.size()) target = lineStarts.size() - 1;
  std::size_t startLine = 0;
  auto it = tokenCheckpoints.upper_bound(target);
  if (it != tokenCheckpoints.begin()) {
    --it;
    startLine = it->first;
    state = it->second;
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
  return lineCount() * linePx() + topPad() * 2;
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
                                 std::size_t dEnd, TokenKind kind) const {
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
    if (last.kind == kind && last.dispEnd == sCp && last.rawEnd == rawS) {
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
  line.tokens.push_back(token);
}

bool CodeEditor::Impl::scanString(const std::string& text,
                                  std::size_t contentStart,
                                  const std::string& delim,
                                  const LanguageSpec& spec, std::size_t* endPos,
                                  bool* closed) const {
  std::size_t at = contentStart;
  while (at < text.size()) {
    if (spec.sqlDoubledQuote && delim == "'" && at + 1 < text.size() &&
        text[at] == '\'' && text[at + 1] == '\'') {
      at += 2;
      continue;
    }
    if (at + delim.size() <= text.size() &&
        text.compare(at, delim.size(), delim) == 0) {
      *endPos = at + delim.size();
      *closed = true;
      return true;
    }
    if (text[at] == '\\' && at + 1 < text.size()) {
      at = utf8Next(text, at + 1);
      continue;
    }
    at = utf8Next(text, at);
  }
  *endPos = text.size();
  *closed = false;
  return false;
}

bool CodeEditor::Impl::isLineCommentAt(const std::string& text,
                                       std::size_t pos,
                                       const std::string& marker,
                                       const LanguageSpec& spec) const {
  if (!matchAt(text, pos, marker, spec.caseInsensitive)) return false;
  if (marker == "#" && spec.hashNeedsSpace && pos > 0 &&
      !isSpaceByte(text[pos - 1])) {
    return false;
  }
  if (!marker.empty() && std::isalnum(static_cast<unsigned char>(marker[0]))) {
    if (pos > 0 && isWordChar(static_cast<unsigned char>(text[pos - 1]))) {
      return false;
    }
    const std::size_t after = pos + marker.size();
    if (after < text.size() &&
        isWordChar(static_cast<unsigned char>(text[after]))) {
      return false;
    }
  }
  return true;
}

void CodeEditor::Impl::tokenizeLine(Line& line, TokenState& state,
                                    const LanguageSpec& spec,
                                    bool enabled) const {
  if (!enabled || spec.kind == LangKind::plain) {
    pushToken(line, 0, line.display.size(), TokenKind::plain);
    return;
  }
  if (spec.kind == LangKind::markup) {
    tokenizeMarkup(line, state, spec);
    return;
  }
  if (spec.kind == LangKind::markdown) {
    tokenizeMarkdown(line, spec);
    return;
  }
  tokenizeGeneric(line, state, spec);
}

void CodeEditor::Impl::tokenizeGeneric(Line& line, TokenState& state,
                                       const LanguageSpec& spec) const {
  const std::string& s = line.display;
  const std::size_t n = s.size();
  if (n == 0) return;
  std::size_t pos = 0;

  if (state.mode == 1) {
    if (spec.blockComments.empty()) {
      state = TokenState{};
    } else {
      const int idx = std::min(
          state.blockIndex, static_cast<int>(spec.blockComments.size()) - 1);
      const std::string& close = spec.blockComments[idx].second;
      const std::size_t found = close.empty() ? std::string::npos
                                              : s.find(close, 0);
      if (found == std::string::npos) {
        pushToken(line, 0, n, TokenKind::comment);
        return;
      }
      const std::size_t end = found + close.size();
      pushToken(line, 0, end, TokenKind::comment);
      pos = end;
      state = TokenState{};
    }
  } else if (state.mode == 2) {
    std::size_t endPos = 0;
    bool closed = false;
    scanString(s, 0, state.stringEnd, spec, &endPos, &closed);
    pushToken(line, 0, endPos, TokenKind::string);
    if (!closed) return;
    pos = endPos;
    state = TokenState{};
  }

  if (spec.kind == LangKind::config) {
    const std::size_t p = nextNonspace(s, 0);
    if (p < n && (s[p] == '#' || s[p] == ';')) {
      pushToken(line, 0, n, TokenKind::comment);
      return;
    }
    if (p + 3 <= n && s.compare(p, 3, "---") == 0) {
      pushToken(line, 0, n, TokenKind::keyword);
      return;
    }
    if (p < n && s[p] == '[') {
      const std::size_t close = s.find(']', p + 1);
      if (close != std::string::npos) {
        if (p > 0) pushToken(line, 0, p, TokenKind::plain);
        pushToken(line, p, close + 1, TokenKind::keyword);
        pos = close + 1;
      }
    }
  }

  if (spec.preprocessor) {
    const std::size_t p = nextNonspace(s, 0);
    if (p < n && s[p] == '#') {
      pushToken(line, 0, n, TokenKind::preprocessor);
      return;
    }
  }

  std::size_t keyDelimPos = n;
  if (spec.kind == LangKind::config) {
    bool inQuote = false;
    char quote = 0;
    for (std::size_t i = 0; i < n; ++i) {
      const char ch = s[i];
      if (inQuote) {
        if (ch == '\\' && i + 1 < n) {
          ++i;
        } else if (ch == quote) {
          inQuote = false;
        }
      } else if (ch == '"' || ch == '\'') {
        inQuote = true;
        quote = ch;
      } else if (ch == ':' || ch == '=') {
        keyDelimPos = i;
        break;
      }
    }
  }

  while (pos < n) {
    const char ch = s[pos];
    if (isSpaceByte(ch)) {
      std::size_t p = pos;
      while (p < n && isSpaceByte(s[p])) ++p;
      pushToken(line, pos, p, TokenKind::plain);
      pos = p;
      continue;
    }

    bool blockMatched = false;
    for (std::size_t i = 0; i < spec.blockComments.size(); ++i) {
      const auto& pair = spec.blockComments[i];
      if (!matchAt(s, pos, pair.first, false)) continue;
      const std::size_t found = s.find(pair.second, pos + pair.first.size());
      if (found == std::string::npos) {
        pushToken(line, pos, n, TokenKind::comment);
        state.mode = 1;
        state.blockIndex = static_cast<int>(i);
        return;
      }
      const std::size_t end = found + pair.second.size();
      pushToken(line, pos, end, TokenKind::comment);
      pos = end;
      blockMatched = true;
      break;
    }
    if (blockMatched) continue;

    bool lineMatched = false;
    for (const std::string& marker : spec.lineComments) {
      if (!isLineCommentAt(s, pos, marker, spec)) continue;
      pushToken(line, pos, n, TokenKind::comment);
      pos = n;
      lineMatched = true;
      break;
    }
    if (lineMatched) continue;

    if (spec.kind == LangKind::css) {
      if (ch == '@' && pos + 1 < n &&
          isWordStart(static_cast<unsigned char>(s[pos + 1]))) {
        std::size_t p = pos + 1;
        while (p < n) {
          int cp = 0;
          std::size_t len = 0;
          decodeUtf8(s, p, &cp, &len);
          if (isWordChar(cp) || cp == '-') {
            p += len;
          } else {
            break;
          }
        }
        pushToken(line, pos, p, TokenKind::keyword);
        pos = p;
        continue;
      }
      if (ch == '#' && pos + 1 < n && hexValue(s[pos + 1]) >= 0) {
        std::size_t p = pos + 1;
        while (p < n && p < pos + 9 && hexValue(s[p]) >= 0) ++p;
        if (p - pos - 1 >= 3) {
          pushToken(line, pos, p, TokenKind::number);
          pos = p;
          continue;
        }
      }
    }

    bool stringMatched = false;
    for (const std::string& delim : spec.strings) {
      if (!matchAt(s, pos, delim, false)) continue;
      std::size_t endPos = 0;
      bool closed = false;
      scanString(s, pos + delim.size(), delim, spec, &endPos, &closed);
      TokenKind kind = TokenKind::string;
      if (spec.kind == LangKind::json) {
        const std::size_t after = nextNonspace(s, endPos);
        if (after < n && s[after] == ':') kind = TokenKind::property;
      } else if (spec.kind == LangKind::config && pos < keyDelimPos &&
                 endPos <= keyDelimPos) {
        kind = TokenKind::property;
      }
      pushToken(line, pos, endPos, kind);
      if (!closed && (delim.size() >= 3 ||
                      (delim == "`" && spec.multilineBacktick))) {
        state.mode = 2;
        state.stringEnd = delim;
        pos = n;
      } else {
        pos = endPos;
      }
      stringMatched = true;
      break;
    }
    if (stringMatched) continue;

    if (std::isdigit(static_cast<unsigned char>(ch)) ||
        (ch == '.' && pos + 1 < n &&
         std::isdigit(static_cast<unsigned char>(s[pos + 1])))) {
      std::size_t p = pos;
      bool prefixed = false;
      if (s[p] == '0' && p + 1 < n) {
        const char lower = static_cast<char>(
            std::tolower(static_cast<unsigned char>(s[p + 1])));
        if (lower == 'x' || lower == 'b' || lower == 'o') {
          p += 2;
          while (p < n && (std::isalnum(static_cast<unsigned char>(s[p])) ||
                           s[p] == '_')) {
            ++p;
          }
          prefixed = true;
        }
      }
      if (!prefixed) {
        while (p < n && (std::isdigit(static_cast<unsigned char>(s[p])) ||
                         s[p] == '_')) {
          ++p;
        }
        if (p + 1 < n && s[p] == '.' &&
            std::isdigit(static_cast<unsigned char>(s[p + 1]))) {
          ++p;
          while (p < n && (std::isdigit(static_cast<unsigned char>(s[p])) ||
                           s[p] == '_')) {
            ++p;
          }
        }
        if (p < n && (s[p] == 'e' || s[p] == 'E')) {
          std::size_t q = p + 1;
          if (q < n && (s[q] == '+' || s[q] == '-')) ++q;
          if (q < n && std::isdigit(static_cast<unsigned char>(s[q]))) {
            p = q;
            while (p < n &&
                   (std::isdigit(static_cast<unsigned char>(s[p])) ||
                    s[p] == '_')) {
              ++p;
            }
          }
        } else {
          while (p < n &&
                 std::isalpha(static_cast<unsigned char>(s[p]))) {
            ++p;
          }
        }
      }
      if (spec.kind == LangKind::css && p < n && s[p] == '%') ++p;
      pushToken(line, pos, p, TokenKind::number);
      pos = p;
      continue;
    }

    if (spec.dollarVariable && ch == '$' && pos + 1 < n &&
        isWordStart(static_cast<unsigned char>(s[pos + 1]))) {
      std::size_t p = pos + 1;
      while (p < n) {
        int cp = 0;
        std::size_t len = 0;
        decodeUtf8(s, p, &cp, &len);
        if (isWordChar(cp)) {
          p += len;
        } else {
          break;
        }
      }
      pushToken(line, pos, p, TokenKind::variable);
      pos = p;
      continue;
    }

    if (spec.atDecorator && ch == '@' && pos + 1 < n &&
        isWordStart(static_cast<unsigned char>(s[pos + 1]))) {
      std::size_t p = pos + 1;
      while (p < n) {
        int cp = 0;
        std::size_t len = 0;
        decodeUtf8(s, p, &cp, &len);
        if (isWordChar(cp)) {
          p += len;
        } else {
          break;
        }
      }
      pushToken(line, pos, p, TokenKind::decorator);
      pos = p;
      continue;
    }

    int cp = 0;
    std::size_t len = 0;
    decodeUtf8(s, pos, &cp, &len);
    if (len == 0) break;
    if (isWordStart(cp)) {
      std::size_t p = pos;
      while (p < n) {
        int innerCp = 0;
        std::size_t innerLen = 0;
        decodeUtf8(s, p, &innerCp, &innerLen);
        if (innerLen == 0) break;
        if (isWordChar(innerCp) ||
            ((spec.kind == LangKind::css ||
              spec.kind == LangKind::config) &&
             innerCp == '-')) {
          p += innerLen;
        } else {
          break;
        }
      }
      const std::string word = s.substr(pos, p - pos);
      const std::size_t after = nextNonspace(s, p);
      const std::size_t beforePos = prevNonspace(s, pos);
      const char before = beforePos > 0 ? s[beforePos - 1] : '\0';
      TokenKind kind = TokenKind::plain;
      const bool ci = spec.caseInsensitive;
      if (containsWord(spec.keywordSet, word, ci)) {
        kind = TokenKind::keyword;
      } else if (containsWord(spec.constantSet, word, ci)) {
        kind = TokenKind::constant;
      } else if (containsWord(spec.typeSet, word, ci)) {
        kind = TokenKind::type;
      } else if (containsWord(spec.builtinSet, word, ci)) {
        kind = TokenKind::builtin;
      } else if (spec.kind == LangKind::css && after < n &&
                 s[after] == ':') {
        kind = (before == '.' || before == ':' || before == '#')
                   ? TokenKind::plain
                   : TokenKind::property;
      } else if (spec.kind == LangKind::config && keyDelimPos < n &&
                 pos < keyDelimPos) {
        kind = TokenKind::property;
      } else if (after < n && s[after] == '(') {
        kind = TokenKind::function;
      } else if (before == '.') {
        kind = TokenKind::property;
      } else if (word.size() > 1 &&
                 std::isupper(static_cast<unsigned char>(word[0])) &&
                 std::islower(static_cast<unsigned char>(word[1]))) {
        kind = TokenKind::type;
      }
      pushToken(line, pos, p, kind);
      pos = p;
      continue;
    }

    if (spec.operators.find(ch) != std::string::npos) {
      std::size_t p = pos + 1;
      while (p < n && spec.operators.find(s[p]) != std::string::npos) ++p;
      pushToken(line, pos, p, TokenKind::op);
      pos = p;
      continue;
    }

    if (std::string("()[]{},;:.").find(ch) != std::string::npos) {
      pushToken(line, pos, pos + 1, TokenKind::punctuation);
      ++pos;
      continue;
    }

    pushToken(line, pos, pos + len, TokenKind::plain);
    pos += len;
  }
}

void CodeEditor::Impl::tokenizeMarkup(Line& line, TokenState& state,
                                      const LanguageSpec& spec) const {
  const std::string& s = line.display;
  const std::size_t n = s.size();
  if (n == 0) return;
  std::size_t pos = 0;

  auto findBlockOpen = [&](std::size_t from, int* index) -> std::size_t {
    for (std::size_t i = 0; i < spec.blockComments.size(); ++i) {
      const std::string& open = spec.blockComments[i].first;
      const std::size_t found = open.empty() ? std::string::npos
                                             : s.find(open, from);
      if (found != std::string::npos) {
        *index = static_cast<int>(i);
        return found;
      }
    }
    return std::string::npos;
  };

  if (state.mode == 1) {
    if (spec.blockComments.empty()) {
      state = TokenState{};
    } else {
      const int idx = std::min(
          state.blockIndex, static_cast<int>(spec.blockComments.size()) - 1);
      const std::string& close = spec.blockComments[idx].second;
      const std::size_t found = close.empty() ? std::string::npos
                                              : s.find(close, 0);
      if (found == std::string::npos) {
        pushToken(line, 0, n, TokenKind::comment);
        return;
      }
      const std::size_t end = found + close.size();
      pushToken(line, 0, end, TokenKind::comment);
      pos = end;
      state = TokenState{};
    }
  }

  auto isNameChar = [](char ch) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    return std::isalnum(byte) != 0 || ch == '-' || ch == '_' || ch == ':' ||
           ch == '.';
  };

  while (pos < n) {
    int blockIndex = -1;
    const std::size_t blockAt = findBlockOpen(pos, &blockIndex);
    if (blockAt != std::string::npos && blockAt == pos) {
      const auto& pair = spec.blockComments[static_cast<std::size_t>(blockIndex)];
      const std::size_t found =
          s.find(pair.second, pos + pair.first.size());
      if (found == std::string::npos) {
        pushToken(line, pos, n, TokenKind::comment);
        state.mode = 1;
        state.blockIndex = blockIndex;
        return;
      }
      const std::size_t end = found + pair.second.size();
      pushToken(line, pos, end, TokenKind::comment);
      pos = end;
      continue;
    }

    if (blockAt != std::string::npos && blockAt < n &&
        (s[pos] != '<' || blockAt < s.find('>', pos))) {
      pushToken(line, pos, blockAt, TokenKind::plain);
      pos = blockAt;
      continue;
    }

    if (s[pos] != '<') {
      std::size_t next = s.find('<', pos);
      if (blockAt != std::string::npos &&
          (next == std::string::npos || blockAt < next)) {
        next = blockAt;
      }
      if (next == std::string::npos) next = n;
      pushToken(line, pos, next, TokenKind::plain);
      pos = next;
      continue;
    }

    const std::size_t tagStart = pos;
    std::size_t p = pos + 1;
    if (p < n && (s[p] == '/' || s[p] == '!' || s[p] == '?')) ++p;
    while (p < n && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    const std::size_t nameStart = p;
    while (p < n && isNameChar(s[p])) ++p;
    if (p > nameStart) {
      pushToken(line, tagStart, nameStart, TokenKind::punctuation);
      pushToken(line, nameStart, p, TokenKind::tag);
    } else if (p < n && s[p] == '>') {
      pushToken(line, tagStart, p + 1, TokenKind::punctuation);
      pos = p + 1;
      continue;
    } else {
      pushToken(line, tagStart, p, TokenKind::tag);
    }
    pos = p;

    while (pos < n) {
      const char ch = s[pos];
      if (ch == '>') {
        pushToken(line, pos, pos + 1, TokenKind::punctuation);
        ++pos;
        break;
      }
      if (std::isspace(static_cast<unsigned char>(ch))) {
        std::size_t p2 = pos;
        while (p2 < n && std::isspace(static_cast<unsigned char>(s[p2]))) {
          ++p2;
        }
        pushToken(line, pos, p2, TokenKind::plain);
        pos = p2;
        continue;
      }
      if (ch == '/' || ch == '>') {
        pushToken(line, pos, pos + 1, TokenKind::punctuation);
        ++pos;
        continue;
      }
      if (ch == '=') {
        std::size_t p2 = pos + 1;
        while (p2 < n && s[p2] == '=') ++p2;
        pushToken(line, pos, p2, TokenKind::op);
        pos = p2;
        continue;
      }
      if (ch == '"' || ch == '\'') {
        const std::string delim(1, ch);
        std::size_t endPos = 0;
        bool closed = false;
        scanString(s, pos + 1, delim, spec, &endPos, &closed);
        pushToken(line, pos, endPos, TokenKind::string);
        pos = endPos;
        if (!closed) return;
        continue;
      }
      if (ch == '<') {
        break;
      }
      if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_' ||
          ch == ':') {
        std::size_t p2 = pos + 1;
        while (p2 < n && isNameChar(s[p2])) ++p2;
        pushToken(line, pos, p2, TokenKind::attribute);
        pos = p2;
        continue;
      }
      pushToken(line, pos, pos + 1, TokenKind::punctuation);
      ++pos;
    }
  }
}

void CodeEditor::Impl::tokenizeMarkdown(Line& line,
                                        const LanguageSpec& spec) const {
  (void)spec;
  const std::string& s = line.display;
  const std::size_t n = s.size();
  if (n == 0) return;

  std::size_t lead = 0;
  while (lead < n && lead < 3 && s[lead] == ' ') ++lead;
  if (lead < n && s[lead] == '#') {
    std::size_t marks = lead;
    while (marks < n && s[marks] == '#') ++marks;
    if (marks - lead <= 6 &&
        (marks == n || std::isspace(static_cast<unsigned char>(s[marks])))) {
      if (lead > 0) pushToken(line, 0, lead, TokenKind::plain);
      pushToken(line, lead, marks, TokenKind::keyword);
      if (marks < n) pushToken(line, marks, n, TokenKind::property);
      return;
    }
  }

  const std::size_t first = nextNonspace(s, 0);
  if (first < n && s[first] == '>') {
    pushToken(line, 0, first + 1, TokenKind::comment);
    if (first + 1 < n) pushToken(line, first + 1, n, TokenKind::comment);
    return;
  }
  if (first + 2 < n && s.compare(first, 3, "```") == 0) {
    pushToken(line, 0, n, TokenKind::comment);
    return;
  }
  if (first + 2 < n && s.compare(first, 3, "~~~") == 0) {
    pushToken(line, 0, n, TokenKind::comment);
    return;
  }
  if (first < n && (s[first] == '-' || s[first] == '*' || s[first] == '+') &&
      first + 1 < n && std::isspace(static_cast<unsigned char>(s[first + 1]))) {
    if (first > 0) pushToken(line, 0, first, TokenKind::plain);
    pushToken(line, first, first + 1, TokenKind::keyword);
  } else if (first < n && std::isdigit(static_cast<unsigned char>(s[first]))) {
    std::size_t p = first;
    while (p < n && std::isdigit(static_cast<unsigned char>(s[p]))) ++p;
    if (p < n && (s[p] == '.' || s[p] == ')') && p + 1 < n &&
        std::isspace(static_cast<unsigned char>(s[p + 1]))) {
      if (first > 0) pushToken(line, 0, first, TokenKind::plain);
      pushToken(line, first, p + 1, TokenKind::keyword);
    }
  }

  std::size_t pos = 0;
  while (pos < n) {
    if (s[pos] == '`') {
      std::size_t close = s.find('`', pos + 1);
      std::size_t end = close == std::string::npos ? n : close + 1;
      pushToken(line, pos, end, TokenKind::string);
      pos = end;
      continue;
    }
    if ((s[pos] == '*' && pos + 1 < n && s[pos + 1] == '*') ||
        (s[pos] == '_' && pos + 1 < n && s[pos + 1] == '_')) {
      pushToken(line, pos, pos + 2, TokenKind::punctuation);
      pos += 2;
      continue;
    }
    if (s[pos] == '[') {
      const std::size_t close = s.find(']', pos + 1);
      if (close != std::string::npos) {
        pushToken(line, pos, close + 1, TokenKind::string);
        pos = close + 1;
        continue;
      }
    }
    std::size_t next = pos + 1;
    while (next < n && s[next] != '`' && s[next] != '*' && s[next] != '_' &&
           s[next] != '[') {
      ++next;
    }
    pushToken(line, pos, next, TokenKind::plain);
    pos = next;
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
  int index = relativeY <= 0 ? 0 : relativeY / linePx();
  if (index < 0) index = 0;
  if (index >= static_cast<int>(lineStarts.size())) {
    index = static_cast<int>(lineStarts.size()) - 1;
  }
  const Line* resolved = lineAt(static_cast<std::size_t>(index));
  if (resolved == nullptr) return 0;
  const Line& line = *resolved;
  const int x = localX - textLeft() + scrollXValue;
  if (x <= 0 || line.offsets.empty()) return line.docStart;
  const std::vector<int>& offs = line.offsets;
  auto it = std::lower_bound(offs.begin(), offs.end(), x);
  std::size_t cp = 0;
  if (it == offs.end()) {
    cp = offs.size() - 1;
  } else if (it == offs.begin()) {
    cp = 0;
  } else {
    const std::size_t rightIndex = static_cast<std::size_t>(it - offs.begin());
    const int leftDelta = x - offs[rightIndex - 1];
    const int rightDelta = offs[rightIndex] - x;
    cp = leftDelta <= rightDelta ? rightIndex - 1 : rightIndex;
  }
  if (cp >= line.displayToRaw.size()) {
    cp = line.displayToRaw.empty() ? 0 : line.displayToRaw.size() - 1;
  }
  return line.docStart + line.displayToRaw[cp];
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
  const std::size_t cp =
      local < line.rawToDisp.size() ? line.rawToDisp[local] : 0;
  const int caretX =
      line.offsets.empty() ? 0
                           : line.offsets[std::min(cp, line.offsets.size() - 1)];
  const Rect abs = owner->absoluteBounds();
  const int x = abs.left + textLeft() + caretX - scrollXValue;
  const int y = abs.top + topPad() +
                static_cast<int>(index) * linePx() - scrollValue;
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
  scrollValue = std::max(0, std::min(scrollValue, maxScroll()));
  scrollXValue = std::max(0, std::min(scrollXValue, maxScrollX()));

  ensureLines();
  const std::size_t index = lineForOffset(caretPos);
  const Line* resolved = lineAt(index);
  if (resolved == nullptr) return;

  const int lineHeightPx = linePx();
  const int viewBottom =
      height - topPad() - (hScrollable() ? barThickness() : 0);
  int lineTop = topPad() + static_cast<int>(index) * lineHeightPx - scrollValue;
  int lineBottom = lineTop + lineHeightPx;
  if (lineTop < topPad()) {
    scrollValue = static_cast<int>(index) * lineHeightPx;
  } else if (lineBottom > viewBottom) {
    scrollValue = static_cast<int>(index + 1) * lineHeightPx -
                  (viewBottom - topPad());
  }
  scrollValue = std::max(0, std::min(scrollValue, maxScroll()));

  const Line& line = *resolved;
  const std::size_t local =
      std::min(caretPos - line.docStart, line.raw.size());
  const std::size_t cp =
      local < line.rawToDisp.size() ? line.rawToDisp[local] : 0;
  const int caretX =
      line.offsets.empty() ? 0
                           : line.offsets[std::min(cp, line.offsets.size() - 1)];
  const int viewLeft = textLeft();
  const int viewRight =
      width - rightPad() - (vScrollable() ? barThickness() : 0);
  const int room = std::max(1, viewRight - viewLeft);
  if (caretX - scrollXValue < 0) {
    scrollXValue = caretX;
  } else if (caretX - scrollXValue > room) {
    scrollXValue = caretX - room;
  }
  scrollXValue = std::max(0, std::min(scrollXValue, maxScrollX()));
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
    const std::size_t cp =
        local < current->rawToDisp.size() ? current->rawToDisp[local] : 0;
    desiredCol =
        current->offsets.empty()
            ? 0
            : current->offsets[std::min(cp, current->offsets.size() - 1)];
  }

  int stride = 1;
  if (page) {
    const int usable = owner->bounds().height() - topPad() * 2;
    stride = std::max(1, usable / linePx() - 1);
  }
  long long targetIndex =
      static_cast<long long>(index) + static_cast<long long>(direction) * stride;
  if (targetIndex < 0) targetIndex = 0;
  if (targetIndex >= static_cast<long long>(lineStarts.size())) {
    targetIndex = static_cast<long long>(lineStarts.size()) - 1;
  }
  const std::size_t targetLine = static_cast<std::size_t>(targetIndex);
  const Line* resolved = lineAt(targetLine);
  if (resolved == nullptr) return false;
  const Line& next = *resolved;
  std::size_t targetCp = 0;
  if (!next.offsets.empty()) {
    auto it =
        std::lower_bound(next.offsets.begin(), next.offsets.end(), desiredCol);
    if (it == next.offsets.end()) {
      targetCp = next.offsets.size() - 1;
    } else if (it == next.offsets.begin()) {
      targetCp = 0;
    } else {
      const std::size_t rightIndex =
          static_cast<std::size_t>(it - next.offsets.begin());
      const int leftDelta = desiredCol - next.offsets[rightIndex - 1];
      const int rightDelta = next.offsets[rightIndex] - desiredCol;
      targetCp = leftDelta <= rightDelta ? rightIndex - 1 : rightIndex;
    }
  }
  if (targetCp >= next.displayToRaw.size()) {
    targetCp =
        next.displayToRaw.empty() ? 0 : next.displayToRaw.size() - 1;
  }
  setCaret(next.docStart + next.displayToRaw[targetCp], extend, false);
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
  owner->invalidateSelf();
}

void CodeEditor::Impl::scrollXTo(int offset) {
  const int next = std::max(0, std::min(offset, maxScrollX()));
  if (next == scrollXValue) return;
  scrollXValue = next;
  updateImeCaret();
  owner->invalidateSelf();
}

bool CodeEditor::Impl::vScrollable() const { return maxScroll() > 0; }

bool CodeEditor::Impl::hScrollable() const { return maxScrollX() > 0; }

Rect CodeEditor::Impl::vTrackRect() const {
  const int width = owner->bounds().width();
  const int height = owner->bounds().height();
  const int bottom =
      height - topPad() - (hScrollable() ? barThickness() : 0);
  const int top = topPad();
  if (bottom <= top || width <= 0) {
    return vScrollable() ? Rect{width - barThickness(), 0, width, height}
                         : Rect{};
  }
  return Rect{width - barThickness(), top, width, bottom};
}

Rect CodeEditor::Impl::vThumbRect() const {
  if (!vScrollable()) return Rect{};
  const Rect track = vTrackRect();
  if (track.isEmpty()) return Rect{};
  const int content = std::max(1, contentHeight());
  int thumbHeight = static_cast<int>(
      (static_cast<long long>(track.height()) * owner->bounds().height() +
       content / 2) /
      content);
  thumbHeight = std::max(px(32), thumbHeight);
  thumbHeight = std::min(track.height(), thumbHeight);
  const int span = std::max(0, track.height() - thumbHeight);
  const int maxValue = maxScroll();
  const int top =
      track.top +
      (maxValue > 0
           ? static_cast<int>((static_cast<long long>(span) * scrollValue +
                               maxValue / 2) /
                              maxValue)
           : 0);
  return Rect{track.left, top, track.right, top + thumbHeight};
}

Rect CodeEditor::Impl::hTrackRect() const {
  const int width = owner->bounds().width();
  const int height = owner->bounds().height();
  const int left = std::min(width, textLeft());
  const int right = width - (vScrollable() ? barThickness() : 0);
  if (right <= left || height <= 0) {
    return hScrollable() ? Rect{0, height - barThickness(), width, height}
                         : Rect{};
  }
  return Rect{left, height - barThickness(), right, height};
}

Rect CodeEditor::Impl::hThumbRect() const {
  if (!hScrollable()) return Rect{};
  const Rect track = hTrackRect();
  if (track.isEmpty()) return Rect{};
  ensureMaxWidth();
  const int content = std::max(1, maxLineWidth + textLeft() + rightPad());
  int thumbWidth = static_cast<int>(
      (static_cast<long long>(track.width()) * track.width() + content / 2) /
      content);
  thumbWidth = std::max(px(32), thumbWidth);
  thumbWidth = std::min(track.width(), thumbWidth);
  const int span = std::max(0, track.width() - thumbWidth);
  const int maxValue = maxScrollX();
  const int left =
      track.left +
      (maxValue > 0
           ? static_cast<int>((static_cast<long long>(span) * scrollXValue +
                               maxValue / 2) /
                              maxValue)
           : 0);
  return Rect{left, track.top, left + thumbWidth, track.bottom};
}

int CodeEditor::Impl::scrollFromVThumb(int thumbTop) const {
  const Rect track = vTrackRect();
  const Rect thumb = vThumbRect();
  const int span = track.height() - thumb.height();
  if (span <= 0) return 0;
  int top = std::max(track.top, std::min(thumbTop, track.bottom - thumb.height()));
  const int ratio = top - track.top;
  return static_cast<int>((static_cast<long long>(ratio) * maxScroll() +
                           span / 2) /
                          span);
}

int CodeEditor::Impl::scrollFromHThumb(int thumbLeft) const {
  const Rect track = hTrackRect();
  const Rect thumb = hThumbRect();
  const int span = track.width() - thumb.width();
  if (span <= 0) return 0;
  int left =
      std::max(track.left, std::min(thumbLeft, track.right - thumb.width()));
  const int ratio = left - track.left;
  return static_cast<int>((static_cast<long long>(ratio) * maxScrollX() +
                           span / 2) /
                          span);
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

  int firstLine = std::max(0, (scrollValue - top) / lineHeightPx);
  if (firstLine > 0) --firstLine;
  int lastLine = std::min(totalLines - 1,
                          (scrollValue + height - top) / lineHeightPx + 1);
  if (lastLine < firstLine) lastLine = firstLine;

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
  for (std::size_t i = 0; i < kTokenKindCount; ++i) {
    if (spec.colors[i] != kNoColor) palette.tokens[i] = spec.colors[i];
  }

  // 分词只做可视行。跨行状态（块注释/多行字符串）从最近检查点起算；
  // 已经分好的行把结束状态留在行对象上，下一帧直接续上。
  if (owner->highlight && spec.kind != LangKind::plain) {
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

  const std::size_t activeLine =
      owner->focused ? lineForOffset(caretPos)
                     : static_cast<std::size_t>(totalLines);

  // VS Code 风格：聚焦时以极浅底色标出当前行，失焦时不打扰阅读。
  if (activeLine < static_cast<std::size_t>(totalLines)) {
    const int lineY =
        top + static_cast<int>(activeLine) * lineHeightPx - scrollValue;
    if (lineY + lineHeightPx > 0 && lineY < height) {
      canvas.fillRect(Rect{0, lineY, width, lineY + lineHeightPx},
                      palette.activeLine);
    }
  }

  std::size_t selBegin = 0;
  std::size_t selEnd = 0;
  const bool hasSelection = selectionRange(&selBegin, &selEnd);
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
        const std::size_t cp =
            local < line.rawToDisp.size() ? line.rawToDisp[local] : 0;
        x1 = line.offsets.empty()
                 ? 0
                 : line.offsets[std::min(cp, line.offsets.size() - 1)];
      }
      if (selEnd < lineEnd) {
        const std::size_t local = selEnd - lineStart;
        const std::size_t cp =
            local < line.rawToDisp.size() ? line.rawToDisp[local] : 0;
        x2 = line.offsets.empty()
                 ? 0
                 : line.offsets[std::min(cp, line.offsets.size() - 1)];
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
      const int y = top + i * lineHeightPx - scrollValue;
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
      const int y = top + i * lineHeightPx - scrollValue;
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
      const int y = top + i * lineHeightPx - scrollValue;
      if (y >= height || y + lineHeightPx <= 0) continue;
      Line* resolved = frame[static_cast<std::size_t>(i - firstLine)];
      if (resolved == nullptr) continue;
      const Line& line = *resolved;
      const std::size_t maxCp = line.displayChars();
      if (maxCp == 0) continue;

      auto drawRange = [&](std::size_t a, std::size_t b, Color color) {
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
        const int originX = textX + baseOffset - scrollXValue;
        if (originX > contentRight) return;
        const Rect box{originX, y,
                       originX + std::max(px(2), line.width - baseOffset +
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
            drawRange(a, b, palette.tokens[tokenIndex(token.kind)]);
          }
          if (b > cursor) cursor = b;
        }
        if (cursor < maxCp) {
          drawRange(cursor, maxCp,
                    palette.tokens[tokenIndex(TokenKind::plain)]);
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
          const std::size_t cp =
              local < line.rawToDisp.size() ? line.rawToDisp[local] : 0;
          const int caretX =
              line.offsets.empty()
                  ? 0
                  : line.offsets[std::min(cp, line.offsets.size() - 1)];
          const int x = textX + caretX - scrollXValue;
          const int y =
              top + static_cast<int>(index) * lineHeightPx - scrollValue;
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

  const int radius = std::max(1, barThickness() / 2);
  if (vbar) {
    const Rect track = vTrackRect();
    const Rect thumb = vThumbRect();
    if (!track.isEmpty()) canvas.fillRoundRect(track, radius, palette.scrollTrack);
    if (!thumb.isEmpty()) canvas.fillRoundRect(thumb, radius, palette.scrollThumb);
  }
  if (hbar) {
    const Rect track = hTrackRect();
    const Rect thumb = hThumbRect();
    if (!track.isEmpty()) canvas.fillRoundRect(track, radius, palette.scrollTrack);
    if (!thumb.isEmpty()) canvas.fillRoundRect(thumb, radius, palette.scrollThumb);
  }
}

bool CodeEditor::Impl::setHighlightImpl(const std::string& lang,
                                        const Value& rules) {
  if (!rules.isDict()) return false;
  std::string id = normalizeLanguageId(lang);
  if (id.empty()) id = "plaintext";

  const Value::List& keys = rules.dictKeys();
  const Value::List& values = rules.dictValues();
  auto findRule = [&](const std::string& name) -> const Value* {
    for (std::size_t i = 0; i < keys.size() && i < values.size(); ++i) {
      if (keys[i].toString() == name) return &values[i];
    }
    return nullptr;
  };
  auto stringsOf = [](const Value& value) {
    std::vector<std::string> out;
    if (value.type() == Value::Type::kString) {
      out.push_back(value.toString());
      return out;
    }
    if (!value.isSequence()) return out;
    for (const Value& item : value.asList()) out.push_back(item.toString());
    return out;
  };
  auto assignWords = [](std::vector<std::string>& dst,
                        const std::vector<std::string>& src, bool append) {
    if (!append) dst.clear();
    for (const std::string& word : src) {
      if (std::find(dst.begin(), dst.end(), word) == dst.end()) {
        dst.push_back(word);
      }
    }
  };
  auto commentsOf = [](const Value& value) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!value.isSequence()) return out;
    const Value::List& items = value.asList();
    bool nested = false;
    for (const Value& item : items) {
      if (item.isSequence()) {
        nested = true;
        break;
      }
    }
    if (nested) {
      for (const Value& item : items) {
        if (!item.isSequence()) continue;
        const Value::List& pair = item.asList();
        if (pair.size() >= 2) {
          out.push_back(std::make_pair(pair[0].toString(), pair[1].toString()));
        }
      }
    } else if (items.size() >= 2 && items.size() % 2 == 0) {
      for (std::size_t i = 0; i + 1 < items.size(); i += 2) {
        out.push_back(std::make_pair(items[i].toString(),
                                     items[i + 1].toString()));
      }
    }
    return out;
  };

  LanguageSpec spec;
  bool append = false;
  const Value* baseValue = findRule("base");
  if (baseValue != nullptr && !baseValue->isNone()) {
    const std::string baseId = normalizeLanguageId(baseValue->toString());
    spec = specFor(baseId);
    spec.id = id;
    spec.base = baseId;
    append = true;
  } else {
    auto existingCustom = custom.find(id);
    auto existingBuiltin = builtins.find(id);
    if (existingCustom != custom.end()) {
      spec = existingCustom->second;
    } else if (existingBuiltin != builtins.end()) {
      spec = existingBuiltin->second;
    } else {
      spec = fallback;
      spec.id = id;
      spec.base.clear();
    }
  }

  if (const Value* v = findRule("keywords")) {
    assignWords(spec.keywords, stringsOf(*v), append);
  }
  if (const Value* v = findRule("types")) {
    assignWords(spec.types, stringsOf(*v), append);
  }
  if (const Value* v = findRule("builtins")) {
    assignWords(spec.builtins, stringsOf(*v), append);
  }
  if (const Value* v = findRule("constants")) {
    assignWords(spec.constants, stringsOf(*v), append);
  }
  if (const Value* v = findRule("line_comment")) {
    assignWords(spec.lineComments, stringsOf(*v), append);
  } else if (const Value* v2 = findRule("line_comments")) {
    assignWords(spec.lineComments, stringsOf(*v2), append);
  }
  if (const Value* v = findRule("strings")) {
    assignWords(spec.strings, stringsOf(*v), append);
  }
  if (const Value* v = findRule("block_comment")) {
    const auto parsed = commentsOf(*v);
    if (!append) spec.blockComments.clear();
    for (const auto& pair : parsed) {
      if (std::find(spec.blockComments.begin(), spec.blockComments.end(),
                    pair) == spec.blockComments.end()) {
        spec.blockComments.push_back(pair);
      }
    }
  } else if (const Value* v2 = findRule("block_comments")) {
    const auto parsed = commentsOf(*v2);
    if (!append) spec.blockComments.clear();
    for (const auto& pair : parsed) {
      if (std::find(spec.blockComments.begin(), spec.blockComments.end(),
                    pair) == spec.blockComments.end()) {
        spec.blockComments.push_back(pair);
      }
    }
  }
  if (const Value* v = findRule("operators")) {
    if (v->isSequence()) {
      std::string joined;
      for (const Value& item : v->asList()) joined += item.toString();
      spec.operators = joined;
    } else {
      spec.operators = v->toString();
    }
  }
  if (const Value* v = findRule("case_insensitive")) {
    spec.caseInsensitive = v->toBool();
  }
  if (const Value* v = findRule("preprocessor")) {
    spec.preprocessor = v->toBool();
  }
  if (const Value* v = findRule("sql_doubled_quote")) {
    spec.sqlDoubledQuote = v->toBool();
  }
  if (const Value* v = findRule("hash_needs_space")) {
    spec.hashNeedsSpace = v->toBool();
  }
  if (const Value* v = findRule("dollar_variable")) {
    spec.dollarVariable = v->toBool();
  }
  if (const Value* v = findRule("at_decorator")) {
    spec.atDecorator = v->toBool();
  }
  if (const Value* v = findRule("multiline_backtick")) {
    spec.multilineBacktick = v->toBool();
  }
  if (const Value* v = findRule("colors")) {
    if (v->isDict()) {
      const Value::List& ckeys = v->dictKeys();
      const Value::List& cvalues = v->dictValues();
      for (std::size_t i = 0; i < ckeys.size() && i < cvalues.size(); ++i) {
        TokenKind kind = TokenKind::plain;
        if (!tokenKindFromName(ckeys[i].toString(), &kind)) continue;
        const Color color = colorFromValue(cvalues[i]);
        if (color != kNoColor) spec.colors[tokenIndex(kind)] = color;
      }
    }
  }
  finalizeSpec(spec);
  custom[id] = std::move(spec);
  markTokensDirty();
  owner->invalidateSelf();
  return true;
}

Value CodeEditor::Impl::getHighlightImpl(const std::string& lang) const {
  const std::string id = normalizeLanguageId(lang);
  const LanguageSpec* found = nullptr;
  auto customIt = custom.find(id);
  if (customIt != custom.end()) {
    found = &customIt->second;
  } else {
    auto builtinIt = builtins.find(id);
    if (builtinIt != builtins.end()) found = &builtinIt->second;
  }
  LanguageSpec temp;
  if (found == nullptr) {
    temp = fallback;
    temp.id = id.empty() ? "plaintext" : id;
    found = &temp;
  }
  const LanguageSpec& spec = *found;
  auto wordsValue = [](const std::vector<std::string>& words) {
    Value::List out;
    out.reserve(words.size());
    for (const std::string& word : words) out.push_back(Value(word));
    return Value::list(std::move(out));
  };

  Value::List keys;
  Value::List values;
  auto put = [&](const char* key, const Value& value) {
    keys.push_back(Value(key));
    values.push_back(value);
  };
  put("id", Value(spec.id.empty() ? id : spec.id));
  if (!spec.base.empty()) put("base", Value(spec.base));
  put("case_insensitive", Value(spec.caseInsensitive));
  put("keywords", wordsValue(spec.keywords));
  put("types", wordsValue(spec.types));
  put("builtins", wordsValue(spec.builtins));
  put("constants", wordsValue(spec.constants));
  put("line_comment", wordsValue(spec.lineComments));
  Value::List blocks;
  for (const auto& pair : spec.blockComments) {
    Value::List item;
    item.push_back(Value(pair.first));
    item.push_back(Value(pair.second));
    blocks.push_back(Value::list(std::move(item)));
  }
  put("block_comment", Value::list(std::move(blocks)));
  put("strings", wordsValue(spec.strings));
  put("operators", Value(spec.operators));
  put("preprocessor", Value(spec.preprocessor));
  put("sql_doubled_quote", Value(spec.sqlDoubledQuote));
  put("hash_needs_space", Value(spec.hashNeedsSpace));
  put("dollar_variable", Value(spec.dollarVariable));
  put("at_decorator", Value(spec.atDecorator));
  put("multiline_backtick", Value(spec.multilineBacktick));
  Value::List colorKeys;
  Value::List colorValues;
  for (std::size_t i = 0; i < kTokenKindCount; ++i) {
    if (spec.colors[i] == kNoColor) continue;
    colorKeys.push_back(Value(kTokenKindNames[i]));
    colorValues.push_back(Value(formatColor(spec.colors[i])));
  }
  put("colors", Value::dict(colorKeys, colorValues));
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
    const std::string next = normalizeNewlines(value.toString());
    if (next == text) return true;
    text = next;
    impl_->caretPos = 0;
    impl_->selectBegin = impl_->selectEnd = 0;
    impl_->lastAnchor = 0;
    impl_->desiredCol = -1;
    impl_->scrollValue = 0;
    impl_->scrollXValue = 0;
    impl_->selecting = false;
    impl_->drag = Impl::Drag::none;
    impl_->markTextDirty();
    invalidateSelf();
    return true;
  }
  if (name == "language") {
    std::string next = normalizeLanguageId(value.toString());
    if (next.empty()) next = "plaintext";
    if (next != language) {
      language = next;
      impl_->markTokensDirty();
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

  if (impl_->vScrollable()) {
    const Rect track = impl_->vTrackRect();
    if (!track.isEmpty() && lx >= bounds().width() - impl_->barHitZone() &&
        ly >= track.top && ly < track.bottom) {
      const Rect thumb = impl_->vThumbRect();
      impl_->selecting = false;
      pressed = true;
      impl_->drag = Impl::Drag::vThumb;
      if (!thumb.isEmpty() && ly >= thumb.top && ly < thumb.bottom) {
        impl_->dragGrab = ly - thumb.top;
      } else {
        const int target = impl_->scrollFromVThumb(ly - thumb.height() / 2);
        impl_->scrollToValue(target);
        impl_->dragGrab = thumb.height() / 2;
      }
      return true;
    }
  }
  if (impl_->hScrollable()) {
    const Rect track = impl_->hTrackRect();
    if (!track.isEmpty() && ly >= bounds().height() - impl_->barHitZone() &&
        lx >= track.left && lx < track.right) {
      const Rect thumb = impl_->hThumbRect();
      impl_->selecting = false;
      pressed = true;
      impl_->drag = Impl::Drag::hThumb;
      if (!thumb.isEmpty() && lx >= thumb.left && lx < thumb.right) {
        impl_->dragGrab = lx - thumb.left;
      } else {
        const int target = impl_->scrollFromHThumb(lx - thumb.width() / 2);
        impl_->scrollXTo(target);
        impl_->dragGrab = thumb.width() / 2;
      }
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
  (void)windowX;
  (void)windowY;
  const bool active = impl_->selecting || pressed ||
                      impl_->drag != Impl::Drag::none;
  if (!active) return false;
  impl_->selecting = false;
  pressed = false;
  impl_->drag = Impl::Drag::none;
  impl_->dragGrab = 0;
  impl_->updateImeCaret();
  invalidateSelf();
  return true;
}

void CodeEditor::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  const Rect abs = absoluteBounds();
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  if (impl_->drag == Impl::Drag::vThumb) {
    impl_->scrollToValue(impl_->scrollFromVThumb(ly - impl_->dragGrab));
    return;
  }
  if (impl_->drag == Impl::Drag::hThumb) {
    impl_->scrollXTo(impl_->scrollFromHThumb(lx - impl_->dragGrab));
    return;
  }
  if (!impl_->selecting) return;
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

bool CodeEditor::dispatchWheel(int windowX, int windowY, int delta) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  if (delta == 0) return true;
  const int step = impl_->linePx() * 3;
  long long amount = (static_cast<long long>(delta) * step) / 120;
  if (amount == 0) amount = delta > 0 ? 1 : -1;
  impl_->scrollToValue(impl_->scrollValue - static_cast<int>(amount));
  impl_->updateImeCaret();
  return true;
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

Value CodeEditor::highlightSpans() const { return impl_->highlightSpansImpl(); }

Value CodeEditor::languageNames() const { return impl_->languageNamesImpl(); }

}  // namespace ui
}  // namespace aipy
