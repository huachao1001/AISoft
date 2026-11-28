// 颜色解析与格式化。
//
// ── 为什么脚本里写字符串而不是整数 ──
//
// `background = "#202020"` 能读，`background = 4279500832` 不能。界面代码里
// 颜色出现得极密集，可读性直接决定这些脚本以后还能不能改。
//
// ── 为什么解析失败返回 kNoColor 而不是黑色 ──
//
// 黑色看起来「像样式没生效」，而 kNoColor 表示「不画」。区别在于：前者会让
// 人去查主题，后者会让背景透出来——**一眼就能看出是颜色值写错了**。
#include "aipy/ui/ui.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace aipy {
namespace ui {
namespace {

int hexDigit(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

bool readHex(const std::string& text, std::size_t from, std::size_t count,
             unsigned* out) {
  if (from + count > text.size()) return false;
  unsigned value = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const int digit = hexDigit(text[from + i]);
    if (digit < 0) return false;
    value = value * 16u + static_cast<unsigned>(digit);
  }
  *out = value;
  return true;
}

bool isSpace(char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }

struct NamedColor {
  const char* name;
  Color value;
};

// 少量常用名。不做完整的 CSS 色表：那张有一百多个名字，而界面里真正用得上的
// 就这几个，多出来的名字只会让「transparent 到底是不是透明」这类问题变多。
const NamedColor kNames[] = {
    {"black", 0xFF000000},       {"white", 0xFFFFFFFF},
    {"transparent", 0x00000000}, {"red", 0xFFE53935},
    {"green", 0xFF43A047},       {"blue", 0xFF1E88E5},
    {"gray", 0xFF9E9E9E},        {"grey", 0xFF9E9E9E},
    {"dark", 0xFF202020},        {"light", 0xFFF5F5F5},
};

}  // namespace

Color parseColor(const std::string& raw) {
  // 去掉首尾空白：脚本里 `"#fff "` 这种拼出来的值很常见（尤其是格式化）。
  std::size_t begin = 0;
  std::size_t end = raw.size();
  while (begin < end && isSpace(raw[begin])) ++begin;
  while (end > begin && isSpace(raw[end - 1])) --end;
  const std::string text = raw.substr(begin, end - begin);
  if (text.empty()) return kNoColor;

  if (text[0] == '#') {
    unsigned value = 0;
    const std::size_t digits = text.size() - 1;
    // 支持 3 / 4 / 6 / 8 位。三位与四位是 CSS 简写，手写颜色时 "#333" 比
    // "#333333" 常见得多。
    if (digits == 3) {
      unsigned r = 0, g = 0, b = 0;
      if (!readHex(text, 1, 1, &r) || !readHex(text, 2, 1, &g) ||
          !readHex(text, 3, 1, &b)) {
        return kNoColor;
      }
      return 0xFF000000u | ((r * 17u) << 16) | ((g * 17u) << 8) | (b * 17u);
    }
    if (digits == 4) {
      unsigned a = 0, r = 0, g = 0, b = 0;
      if (!readHex(text, 1, 1, &a) || !readHex(text, 2, 1, &r) ||
          !readHex(text, 3, 1, &g) || !readHex(text, 4, 1, &b)) {
        return kNoColor;
      }
      return ((a * 17u) << 24) | ((r * 17u) << 16) | ((g * 17u) << 8) | (b * 17u);
    }
    if (digits == 6) {
      if (!readHex(text, 1, 6, &value)) return kNoColor;
      return 0xFF000000u | value;
    }
    if (digits == 8) {
      if (!readHex(text, 1, 8, &value)) return kNoColor;
      return value;
    }
    return kNoColor;
  }

  // "r,g,b" 或 "r,g,b,a"
  if (text.find(',') != std::string::npos) {
    unsigned parts[4] = {0, 0, 0, 255};
    int index = 0;
    std::size_t start = 0;
    for (;;) {
      const std::size_t comma = text.find(',', start);
      const std::string piece =
          comma == std::string::npos ? text.substr(start) : text.substr(start, comma - start);
      if (piece.empty() || index >= 4) return kNoColor;
      // 逐字符解析：strtoul 要 <cstdlib>，而这里最多三位数字。
      unsigned value = 0;
      for (char ch : piece) {
        if (ch < '0' || ch > '9') return kNoColor;
        value = value * 10u + static_cast<unsigned>(ch - '0');
        if (value > 255u) return kNoColor;
      }
      parts[index++] = value;
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
    if (index < 3) return kNoColor;
    return (parts[3] << 24) | (parts[0] << 16) | (parts[1] << 8) | parts[2];
  }

  for (const NamedColor& named : kNames) {
    if (text.size() != std::strlen(named.name)) continue;
    std::size_t i = 0;
    for (; i < text.size(); ++i) {
      if (std::tolower(static_cast<unsigned char>(text[i])) != named.name[i]) break;
    }
    if (i == text.size()) return named.value;
  }
  return kNoColor;
}

std::string formatColor(Color color) {
  // kNoColor 输出 "transparent" 而不是 "#00000000"：脚本判断「有没有设色」时
  // 更直观，而且它读回到 parseColor 能得到同一个值（往返一致）。
  if (color == kNoColor) return std::string("transparent");
  if ((color >> 24) == 0xFFu) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", (color >> 16) & 0xFF,
                  (color >> 8) & 0xFF, color & 0xFF);
    return std::string(buffer);
  }
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X%02X", (color >> 24) & 0xFF,
                (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
  return std::string(buffer);
}

Color colorFromValue(const Value& value) {
  switch (value.type()) {
    case Value::Type::kNone:
      return kNoColor;
    case Value::Type::kInt:
    case Value::Type::kBool: {
      // 整数原样当 ARGB。为什么不用「有没有 0x 前缀」判断：脚本里的整数就是
      // 整数，`0xFF202020` 在 Python 里是 4279500832，没有「十六进制」这回事。
      const long long raw = value.toInt();
      const Color out = static_cast<Color>(static_cast<std::uint32_t>(raw));
      // 只给了 RGB 三位（比如 0x202020）时补上不透明的 alpha——否则整块会
      // 变成全透明，而作者以为自己设了个深灰。
      if ((out & 0xFF000000u) == 0 && (out & 0x00FFFFFFu) != 0) {
        return out | 0xFF000000u;
      }
      return out;
    }
    default:
      return parseColor(value.toString());
  }
}

}  // namespace ui
}  // namespace aipy
