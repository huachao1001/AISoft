// 从资源加载图标：SVG 解析 + 位图解码。
//
// ── 为什么 SVG 要自己解析 ──
//
// 需要的是一个很小的子集：`<svg>` 的 viewBox，`<path d="...">`，以及无 `d`
// 的 `<rect>` / `<circle>` / `<line>` / `<polyline>` / `<polygon>`。那部分是
// 几百行字符串处理；而拖进一个完整 SVG 引擎要连带 CSS、渐变、滤镜、字体与
// `xlink:href`——几十万行，与 `json` 自己做编解码是同一个判断。
//
// 不支持的东西明确报错而不是静默忽略：一个不生效的 `fill="red"` 会让作者
// 以为「颜色设了但没变」，而报错能直接说「这个属性不支持」。
//
// ── 为什么位图不在这个文件解码 ──
//
// PNG/JPG 的解码是平台的事（WIC），所以它走 `native::loadImage`。这里只负责
// 「从资源区取出字节」与「按后缀选路」。
#include "icons/icon_internal.h"

#include "aipy/bytecode.h"

#include "platform/native.h"
#include "layout/resource_internal.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace aipy {
namespace ui {
namespace {

// ── 极简 SVG 读取器 ──
//
// 与 layout.cpp 的 XML 解析器**不复用**：那个产出的是「控件树」，带文本节点、
// 实体解码与属性别名；这里只有「标签 + 属性」，而最大的不同是 `d` 属性需要
// 一个专门的命令扫描器。共用会让两个格式互相拖累。
struct SvgTag {
  std::string name;
  std::vector<std::pair<std::string, std::string>> attributes;
};

std::string decodeEntities(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '&') {
      out.push_back(raw[i]);
      continue;
    }
    const std::size_t semicolon = raw.find(';', i);
    if (semicolon == std::string::npos || semicolon - i > 12) {
      out.push_back(raw[i]);
      continue;
    }
    const std::string entity = raw.substr(i + 1, semicolon - i - 1);
    if (entity == "lt") out.push_back('<');
    else if (entity == "gt") out.push_back('>');
    else if (entity == "amp") out.push_back('&');
    else if (entity == "quot") out.push_back('"');
    else if (entity == "apos") out.push_back('\'');
    else {
      out.push_back(raw[i]);
      continue;
    }
    i = semicolon;
  }
  return out;
}

// 扫描一个标签。返回 false 表示「没有更多标签」（正常结束）。
bool nextTag(const std::string& source, std::size_t* offset, SvgTag* tag) {
  for (;;) {
    const std::size_t open = source.find('<', *offset);
    if (open == std::string::npos) return false;
    if (source.compare(open, 4, "<!--") == 0) {
      const std::size_t end = source.find("-->", open);
      if (end == std::string::npos) return false;
      *offset = end + 3;
      continue;
    }
    if (source.compare(open, 2, "<?") == 0) {
      const std::size_t end = source.find("?>", open);
      if (end == std::string::npos) return false;
      *offset = end + 2;
      continue;
    }
    if (source.compare(open, 2, "<!") == 0) {
      const std::size_t end = source.find('>', open);
      if (end == std::string::npos) return false;
      *offset = end + 1;
      continue;
    }

    std::size_t at = open + 1;
    if (at < source.size() && source[at] == '/') {
      // 闭合标签：跳过，本解析器不需要嵌套结构。
      const std::size_t end = source.find('>', at);
      if (end == std::string::npos) return false;
      *offset = end + 1;
      continue;
    }

    const std::size_t nameStart = at;
    while (at < source.size() &&
           (std::isalnum(static_cast<unsigned char>(source[at])) ||
            source[at] == '-' || source[at] == '_' || source[at] == ':')) {
      ++at;
    }
    if (at == nameStart) return false;
    tag->name = source.substr(nameStart, at - nameStart);
    tag->attributes.clear();

    for (;;) {
      while (at < source.size() &&
             std::isspace(static_cast<unsigned char>(source[at]))) {
        ++at;
      }
      if (at >= source.size()) return false;
      if (source[at] == '/' || source[at] == '>') {
        *offset = at + 1;
        return true;
      }
      const std::size_t keyStart = at;
      while (at < source.size() && source[at] != '=' &&
             !std::isspace(static_cast<unsigned char>(source[at])) &&
             source[at] != '>' && source[at] != '/') {
        ++at;
      }
      const std::string key = source.substr(keyStart, at - keyStart);
      while (at < source.size() &&
             std::isspace(static_cast<unsigned char>(source[at]))) {
        ++at;
      }
      if (at >= source.size() || source[at] != '=') {
        *offset = at;
        return true;
      }
      ++at;
      while (at < source.size() &&
             std::isspace(static_cast<unsigned char>(source[at]))) {
        ++at;
      }
      if (at >= source.size() || (source[at] != '"' && source[at] != '\'')) {
        *offset = at;
        return true;
      }
      const char quote = source[at++];
      const std::size_t valueStart = at;
      while (at < source.size() && source[at] != quote) ++at;
      const std::string value =
          decodeEntities(source.substr(valueStart, at - valueStart));
      if (at < source.size()) ++at;
      if (!key.empty()) tag->attributes.emplace_back(key, value);
    }
  }
}

std::string attributeOf(const SvgTag& tag, const char* name) {
  for (const auto& entry : tag.attributes) {
    if (entry.first == name) return entry.second;
  }
  return std::string();
}

double numberOf(const std::string& text, double fallback) {
  if (text.empty()) return fallback;
  char* stop = nullptr;
  const double value = std::strtod(text.c_str(), &stop);
  if (stop == text.c_str()) return fallback;
  return value;
}

// ── `d` 属性扫描器 ──
//
// SVG 路径命令是紧凑的：`M10 10L20 20` 里数字之间可以没有分隔符，小数点也
// 可以连着（`.5.5` 是两个数）。所以这里不能按空格切，只能逐字符推进。
//
// 支持 `M L H V C S Q T A Z`（大小写）。不支持 `B`：那是 SVG 2 的扩展，
// 实际图标几乎不用。
class PathScanner {
 public:
  PathScanner(const std::string& text, const std::string& origin)
      : text_(text), origin_(origin) {}

  bool run(Path* path, std::string* error) {
    for (;;) {
      skipSeparators();
      if (offset_ >= text_.size()) break;
      const char ch = text_[offset_];
      // 遇到命令字母才更新当前命令；然后是「一串参数」（隐式重复）。
      if (std::isalpha(static_cast<unsigned char>(ch))) {
        command_ = ch;
        ++offset_;
      } else if (command_ == 0) {
        *error = origin_ + ": 路径以数字开头（缺起始命令）";
        return false;
      }
      if (!readOne(path, error)) return false;
    }
    return true;
  }

 private:
  void skipSeparators() {
    while (offset_ < text_.size() &&
           (std::isspace(static_cast<unsigned char>(text_[offset_])) ||
            text_[offset_] == ',')) {
      ++offset_;
    }
  }

  bool readNumber(float* out) {
    skipSeparators();
    const std::size_t start = offset_;
    if (offset_ < text_.size() &&
        (text_[offset_] == '-' || text_[offset_] == '+')) {
      ++offset_;
    }
    bool digit = false;
    while (offset_ < text_.size() &&
           std::isdigit(static_cast<unsigned char>(text_[offset_]))) {
      ++offset_;
      digit = true;
    }
    if (offset_ < text_.size() && text_[offset_] == '.') {
      ++offset_;
      while (offset_ < text_.size() &&
             std::isdigit(static_cast<unsigned char>(text_[offset_]))) {
        ++offset_;
        digit = true;
      }
    }
    if (!digit) {
      offset_ = start;
      return false;
    }
    // 指数（1e-3）
    if (offset_ < text_.size() &&
        (text_[offset_] == 'e' || text_[offset_] == 'E')) {
      std::size_t probe = offset_ + 1;
      if (probe < text_.size() && (text_[probe] == '-' || text_[probe] == '+')) {
        ++probe;
      }
      if (probe < text_.size() &&
          std::isdigit(static_cast<unsigned char>(text_[probe]))) {
        offset_ = probe;
        while (offset_ < text_.size() &&
               std::isdigit(static_cast<unsigned char>(text_[offset_]))) {
          ++offset_;
        }
      }
    }
    *out = static_cast<float>(
        std::strtod(text_.substr(start, offset_ - start).c_str(), nullptr));
    return true;
  }

  bool readPair(float* x, float* y) { return readNumber(x) && readNumber(y); }

  // 读一条命令的**一组**参数。`M` 之后的隐式坐标对要按 `L` 处理，
  // 所以在 `M` 里读完第一组后把命令改成 `L`。
  bool readOne(Path* path, std::string* error) {
    const bool relative = std::islower(static_cast<unsigned char>(command_)) != 0;
    const char upper =
        static_cast<char>(std::toupper(static_cast<unsigned char>(command_)));
    const float bx = relative ? currentX_ : 0.0f;
    const float by = relative ? currentY_ : 0.0f;

    float x = 0.0f, y = 0.0f;
    switch (upper) {
      case 'M':
        if (!readPair(&x, &y)) return bad(error);
        currentX_ = bx + x;
        currentY_ = by + y;
        path->moveTo(currentX_, currentY_);
        // 同一命令后续的坐标对按直线处理（规范如此）。
        command_ = relative ? 'l' : 'L';
        return true;

      case 'L':
        if (!readPair(&x, &y)) return bad(error);
        currentX_ = bx + x;
        currentY_ = by + y;
        path->lineTo(currentX_, currentY_);
        return true;

      case 'H':
        if (!readNumber(&x)) return bad(error);
        currentX_ = bx + x;
        path->lineTo(currentX_, currentY_);
        return true;

      case 'V':
        if (!readNumber(&y)) return bad(error);
        currentY_ = by + y;
        path->lineTo(currentX_, currentY_);
        return true;

      case 'C': {
        float c1x, c1y, c2x, c2y;
        if (!readPair(&c1x, &c1y) || !readPair(&c2x, &c2y) ||
            !readPair(&x, &y)) {
          return bad(error);
        }
        path->cubicTo(bx + c1x, by + c1y, bx + c2x, by + c2y, bx + x, by + y);
        lastControlX_ = bx + c2x;
        lastControlY_ = by + c2y;
        currentX_ = bx + x;
        currentY_ = by + y;
        return true;
      }

      case 'S': {
        // 反射上一个控制点。没有上一个 C/S 时用当前点。
        float c2x, c2y;
        if (!readPair(&c2x, &c2y) || !readPair(&x, &y)) return bad(error);
        const float c1x = 2.0f * currentX_ - lastControlX_;
        const float c1y = 2.0f * currentY_ - lastControlY_;
        path->cubicTo(c1x, c1y, bx + c2x, by + c2y, bx + x, by + y);
        lastControlX_ = bx + c2x;
        lastControlY_ = by + c2y;
        currentX_ = bx + x;
        currentY_ = by + y;
        return true;
      }

      case 'Q': {
        float cx, cy;
        if (!readPair(&cx, &cy) || !readPair(&x, &y)) return bad(error);
        path->quadTo(bx + cx, by + cy, bx + x, by + y);
        lastControlX_ = bx + cx;
        lastControlY_ = by + cy;
        currentX_ = bx + x;
        currentY_ = by + y;
        return true;
      }

      case 'T': {
        if (!readPair(&x, &y)) return bad(error);
        const float cx = 2.0f * currentX_ - lastControlX_;
        const float cy = 2.0f * currentY_ - lastControlY_;
        path->quadTo(cx, cy, bx + x, by + y);
        lastControlX_ = cx;
        lastControlY_ = cy;
        currentX_ = bx + x;
        currentY_ = by + y;
        return true;
      }

      case 'A':
        return arc(path, relative, error);

      case 'Z':
        // 闭合：后续若还有参数，规范说它们是错的，直接停下。
        path->close();
        command_ = 0;
        return true;

      default:
        *error = origin_ + ": 不认识的路径命令 '" +
                 std::string(1, command_) + "'";
        return false;
    }
  }

  // 椭圆弧 → 三次贝塞尔（SVG 规范附录 F.6）。
  bool arc(Path* path, bool relative, std::string* error) {
    float rx, ry, rotation, largeArc, sweep, x, y;
    if (!readNumber(&rx) || !readNumber(&ry) || !readNumber(&rotation) ||
        !readNumber(&largeArc) || !readNumber(&sweep) || !readNumber(&x) ||
        !readNumber(&y)) {
      return bad(error);
    }
    const float bx = relative ? currentX_ : 0.0f;
    const float by = relative ? currentY_ : 0.0f;
    const float x1 = bx + x;
    const float y1 = by + y;

    if (rx == 0.0f || ry == 0.0f) {
      // 规范：半径为零时退化成直线
      currentX_ = x1;
      currentY_ = y1;
      path->lineTo(x1, y1);
      return true;
    }

    const float x0 = currentX_;
    const float y0 = currentY_;
    constexpr float kPi = 3.14159265f;
    const float phi = rotation * kPi / 180.0f;
    const float cosPhi = std::cos(phi);
    const float sinPhi = std::sin(phi);

    const float dx2 = (x0 - x1) * 0.5f;
    const float dy2 = (y0 - y1) * 0.5f;
    const float x1p = cosPhi * dx2 + sinPhi * dy2;
    const float y1p = -sinPhi * dx2 + cosPhi * dy2;

    float rxAbs = std::fabs(rx);
    float ryAbs = std::fabs(ry);
    // 半径太小放不下时按规范放大
    const float lambda =
        (x1p * x1p) / (rxAbs * rxAbs) + (y1p * y1p) / (ryAbs * ryAbs);
    if (lambda > 1.0f) {
      const float scale = std::sqrt(lambda);
      rxAbs *= scale;
      ryAbs *= scale;
    }

    const float sign = (largeArc != sweep) ? 1.0f : -1.0f;
    float numerator = rxAbs * rxAbs * ryAbs * ryAbs -
                      rxAbs * rxAbs * y1p * y1p - ryAbs * ryAbs * x1p * x1p;
    if (numerator < 0.0f) numerator = 0.0f;
    const float denominator =
        rxAbs * rxAbs * y1p * y1p + ryAbs * ryAbs * x1p * x1p;
    const float coefficient =
        denominator == 0.0f ? 0.0f : sign * std::sqrt(numerator / denominator);
    const float cxp = coefficient * (rxAbs * y1p) / ryAbs;
    const float cyp = coefficient * (-ryAbs * x1p) / rxAbs;
    const float cx = cosPhi * cxp - sinPhi * cyp + (x0 + x1) * 0.5f;
    const float cy = sinPhi * cxp + cosPhi * cyp + (y0 + y1) * 0.5f;

    auto angleOf = [](float ux, float uy, float vx, float vy) {
      const float dot = ux * vx + uy * vy;
      const float len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
      if (len == 0.0f) return 0.0f;
      float cosine = dot / len;
      if (cosine > 1.0f) cosine = 1.0f;
      if (cosine < -1.0f) cosine = -1.0f;
      float angle = std::acos(cosine);
      if (ux * vy - uy * vx < 0.0f) angle = -angle;
      return angle;
    };

    const float ux = (x1p - cxp) / rxAbs;
    const float uy = (y1p - cyp) / ryAbs;
    const float vx = (-x1p - cxp) / rxAbs;
    const float vy = (-y1p - cyp) / ryAbs;
    const float start = angleOf(1.0f, 0.0f, ux, uy);
    float sweepAngle = angleOf(ux, uy, vx, vy);
    if (sweep == 0.0f && sweepAngle > 0.0f) sweepAngle -= 2.0f * kPi;
    if (sweep != 0.0f && sweepAngle < 0.0f) sweepAngle += 2.0f * kPi;

    const int steps = std::max(
        1, static_cast<int>(std::ceil(std::fabs(sweepAngle) / (kPi * 0.5f))));
    const float step = sweepAngle / static_cast<float>(steps);
    const float k = (4.0f / 3.0f) * std::tan(step / 4.0f);

    auto mapX = [&](float u, float v) {
      return cx + rxAbs * (u * cosPhi - v * sinPhi);
    };
    auto mapY = [&](float u, float v) {
      return cy + ryAbs * (u * sinPhi + v * cosPhi);
    };

    float angle = start;
    for (int i = 0; i < steps; ++i) {
      const float next = angle + step;
      const float c0 = std::cos(angle), s0 = std::sin(angle);
      const float c1 = std::cos(next), s1 = std::sin(next);
      const float p3x = mapX(c1, s1), p3y = mapY(c1, s1);
      const float h1x = mapX(c0 - k * s0, s0 + k * c0);
      const float h1y = mapY(c0 - k * s0, s0 + k * c0);
      const float h2x = mapX(c1 + k * s1, s1 - k * c1);
      const float h2y = mapY(c1 + k * s1, s1 - k * c1);
      if (i == 0) path->moveTo(mapX(c0, s0), mapY(c0, s0));
      path->cubicTo(h1x, h1y, h2x, h2y, p3x, p3y);
      angle = next;
    }
    currentX_ = x1;
    currentY_ = y1;
    // 弧的终点当「上一个控制点」没有意义，但不清掉会让后续 S/T 反射到别处。
    lastControlX_ = x1;
    lastControlY_ = y1;
    return true;
  }

  bool bad(std::string* error) {
    *error = origin_ + ": 命令 '" + std::string(1, command_) +
             "' 的参数不够或格式不对（偏移 " + std::to_string(offset_) + "）";
    return false;
  }

  const std::string& text_;
  std::string origin_;
  std::size_t offset_ = 0;
  char command_ = 0;
  float currentX_ = 0.0f;
  float currentY_ = 0.0f;
  float lastControlX_ = 0.0f;
  float lastControlY_ = 0.0f;
};

// 无 `d` 的基本形状 → 路径。
bool shapePath(const SvgTag& tag, Path* path, std::string* error,
               const std::string& origin) {
  if (tag.name == "rect") {
    const double x = numberOf(attributeOf(tag, "x"), 0.0);
    const double y = numberOf(attributeOf(tag, "y"), 0.0);
    const double w = numberOf(attributeOf(tag, "width"), 0.0);
    const double h = numberOf(attributeOf(tag, "height"), 0.0);
    if (w <= 0.0 || h <= 0.0) {
      *error = origin + ": <rect> 的 width/height 必须大于 0";
      return false;
    }
    path->moveTo(static_cast<float>(x), static_cast<float>(y));
    path->lineTo(static_cast<float>(x + w), static_cast<float>(y));
    path->lineTo(static_cast<float>(x + w), static_cast<float>(y + h));
    path->lineTo(static_cast<float>(x), static_cast<float>(y + h));
    path->close();
    return true;
  }
  if (tag.name == "circle") {
    const double cx = numberOf(attributeOf(tag, "cx"), 0.0);
    const double cy = numberOf(attributeOf(tag, "cy"), 0.0);
    const double r = numberOf(attributeOf(tag, "r"), 0.0);
    if (r <= 0.0) {
      *error = origin + ": <circle> 的 r 必须大于 0";
      return false;
    }
    // 四段三次贝塞尔近似整圆
    const double k = r * 0.5523;
    path->moveTo(static_cast<float>(cx + r), static_cast<float>(cy));
    path->cubicTo(static_cast<float>(cx + r), static_cast<float>(cy + k),
                  static_cast<float>(cx + k), static_cast<float>(cy + r),
                  static_cast<float>(cx), static_cast<float>(cy + r));
    path->cubicTo(static_cast<float>(cx - k), static_cast<float>(cy + r),
                  static_cast<float>(cx - r), static_cast<float>(cy + k),
                  static_cast<float>(cx - r), static_cast<float>(cy));
    path->cubicTo(static_cast<float>(cx - r), static_cast<float>(cy - k),
                  static_cast<float>(cx - k), static_cast<float>(cy - r),
                  static_cast<float>(cx), static_cast<float>(cy - r));
    path->cubicTo(static_cast<float>(cx + k), static_cast<float>(cy - r),
                  static_cast<float>(cx + r), static_cast<float>(cy - k),
                  static_cast<float>(cx + r), static_cast<float>(cy));
    path->close();
    return true;
  }
  if (tag.name == "line") {
    path->moveTo(static_cast<float>(numberOf(attributeOf(tag, "x1"), 0.0)),
                 static_cast<float>(numberOf(attributeOf(tag, "y1"), 0.0)));
    path->lineTo(static_cast<float>(numberOf(attributeOf(tag, "x2"), 0.0)),
                 static_cast<float>(numberOf(attributeOf(tag, "y2"), 0.0)));
    return true;
  }
  if (tag.name == "polyline" || tag.name == "polygon") {
    const std::string points = attributeOf(tag, "points");
    if (points.empty()) {
      *error = origin + ": <" + tag.name + "> 缺 points";
      return false;
    }
    std::size_t at = 0;
    bool first = true;
    for (;;) {
      while (at < points.size() &&
             (std::isspace(static_cast<unsigned char>(points[at])) ||
              points[at] == ',')) {
        ++at;
      }
      if (at >= points.size()) break;
      char* stop = nullptr;
      const double x = std::strtod(points.c_str() + at, &stop);
      if (stop == points.c_str() + at) {
        *error = origin + ": <" + tag.name + "> 的 points 不是数字";
        return false;
      }
      at = static_cast<std::size_t>(stop - points.c_str());
      while (at < points.size() &&
             (std::isspace(static_cast<unsigned char>(points[at])) ||
              points[at] == ',')) {
        ++at;
      }
      const double y = std::strtod(points.c_str() + at, &stop);
      if (stop == points.c_str() + at) {
        *error = origin + ": <" + tag.name + "> 的 points 不是成对的数字";
        return false;
      }
      at = static_cast<std::size_t>(stop - points.c_str());
      if (first) {
        path->moveTo(static_cast<float>(x), static_cast<float>(y));
        first = false;
      } else {
        path->lineTo(static_cast<float>(x), static_cast<float>(y));
      }
    }
    if (tag.name == "polygon") path->close();
    return true;
  }
  return false;
}

// 从 viewBox 或 width/height 取网格尺寸。默认 24——绝大多数图标 SVG 用它。
void gridOf(const SvgTag& tag, float* width, float* height) {
  const std::string viewBox = attributeOf(tag, "viewBox");
  if (!viewBox.empty()) {
    double parts[4] = {0, 0, 0, 0};
    int index = 0;
    std::size_t at = 0;
    while (at < viewBox.size() && index < 4) {
      while (at < viewBox.size() &&
             (std::isspace(static_cast<unsigned char>(viewBox[at])) ||
              viewBox[at] == ',')) {
        ++at;
      }
      if (at >= viewBox.size()) break;
      char* stop = nullptr;
      parts[index++] = std::strtod(viewBox.c_str() + at, &stop);
      if (stop == viewBox.c_str() + at) break;
      at = static_cast<std::size_t>(stop - viewBox.c_str());
    }
    if (index == 4 && parts[2] > 0.0 && parts[3] > 0.0) {
      *width = static_cast<float>(parts[2]);
      *height = static_cast<float>(parts[3]);
      return;
    }
  }
  const double w = numberOf(attributeOf(tag, "width"), 0.0);
  const double h = numberOf(attributeOf(tag, "height"), 0.0);
  if (w > 0.0 && h > 0.0) {
    *width = static_cast<float>(w);
    *height = static_cast<float>(h);
  }
}

// 认得的图片后缀。判断只看后缀、不看内容：`assets/` 里放一个 `nn` 文件时，
// 「没后缀」比「猜它是图片」安全——后者会把二进制喂给 SVG 解析器。
bool hasSuffix(const std::string& text, const char* suffix) {
  const std::size_t length = std::strlen(suffix);
  if (text.size() < length) return false;
  const std::size_t start = text.size() - length;
  for (std::size_t i = 0; i < length; ++i) {
    const char left =
        static_cast<char>(std::tolower(static_cast<unsigned char>(text[start + i])));
    if (left != suffix[i]) return false;
  }
  return true;
}

bool isSvgName(const std::string& name) { return hasSuffix(name, ".svg"); }

bool isBitmapName(const std::string& name) {
  return hasSuffix(name, ".png") || hasSuffix(name, ".jpg") ||
         hasSuffix(name, ".jpeg") || hasSuffix(name, ".bmp") ||
         hasSuffix(name, ".gif") || hasSuffix(name, ".ico");
}

// 资源名 = 打包时记的名字。`ui.icon("logo.png")` 里的后缀是**给作者看的**，
// 资源区里存的名字没有后缀（见 pcc 的 collectResources）。所以查两次：
// 先按原名，再按去后缀的名字。
bool findIconResource(const std::string& name, bytecode::Resource* out) {
  const std::uint8_t* image = nullptr;
  std::size_t size = 0;
  if (!selfImageBytes(&image, &size)) return false;
  if (bytecode::findResource(image, size, name, out)) return true;
  // 去后缀：`logo.png` → `logo`
  const std::size_t dot = name.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return false;
  return bytecode::findResource(image, size, name.substr(0, dot), out);
}

std::string resourceList() {
  const std::uint8_t* image = nullptr;
  std::size_t size = 0;
  if (!selfImageBytes(&image, &size)) return "（读不到映像）";
  const std::vector<std::string> names = bytecode::resourceNames(image, size);
  if (names.empty()) return "（一个都没有）";
  std::string out;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i != 0) out += ", ";
    out += names[i];
  }
  return out;
}

}  // namespace

IconPtr parseSvgIcon(const std::string& text, const std::string& origin,
                     std::string* error) {
  std::vector<Path> paths;
  std::vector<Path> fillPaths;
  float gridWidth = 24.0f;
  float gridHeight = 24.0f;
  bool sawSvg = false;
  // 是否出现不带显式 currentColor 填充的路径；用于区分旧式描边图标与
  // 根节点 fill="none"、路径显式 fill="currentColor" 的填充图标。
  bool anyImplicitPath = false;
  // 描边还是填充：SVG 的默认是填充（`fill` 省略时填充黑），而图标作者
  // 通常写 `fill="none" stroke="currentColor"`。这里记「是否出现过
  // fill="none"」，出现就按描边画。
  bool sawFillNone = false;
  // 显式声明了 stroke（不是 none）时也开启描边；若没有 fill="none"，
  // 就同时填充并用同一前景色描边（选中态图标保持与未选中态相同的轮廓）。
  bool sawStroke = false;
  auto inspectStroke = [&](const SvgTag& t) -> bool {
    const std::string stroke = attributeOf(t, "stroke");
    if (stroke.empty() || stroke == "none") return true;
    if (stroke != "currentColor") {
      *error = origin + ": <" + t.name +
               "> 的 stroke 不支持（颜色由控件前景色决定）";
      return false;
    }
    sawStroke = true;
    return true;
  };

  std::size_t offset = 0;
  SvgTag tag;
  while (nextTag(text, &offset, &tag)) {
    if (tag.name == "svg") {
      sawSvg = true;
      gridOf(tag, &gridWidth, &gridHeight);
      // 根元素上的 `fill="none"` 也要认，而且要认成**整体**的描边开关。
      //
      // 真实踩到的形态是 `logo.svg`：作者在 `<svg ... fill="none">` 上写一次，
      // 下面三条 `<path>` 都不再重复。早先只有 `<path>` 分支看 fill，于是这份
      // 图标被判成「填充」，画出来是一个实心黑块——而 SVG 文件本身完全正确。
      //
      // 这是最常见的一种写法（Feather / Lucide 全套图标都是这个形状），漏掉
      // 它等于「大多数现成 SVG 都画错」。
      const std::string fill = attributeOf(tag, "fill");
      if (fill == "none") sawFillNone = true;
      if (!fill.empty() && fill != "none" && fill != "currentColor") {
        *error = origin + ": <svg> 的 fill 不支持（颜色由控件前景色决定）";
        return IconPtr();
      }
      if (!inspectStroke(tag)) return IconPtr();
      continue;
    }

    if (tag.name == "g" || tag.name == "defs" || tag.name == "title" ||
        tag.name == "desc") {
      // 分组与元信息：SVG 里常见，但本解析器不做样式继承。带了具体颜色的
      // `fill` 明确报错——否则作者会以为「设了颜色但没变」。
      const std::string fill = attributeOf(tag, "fill");
      if (!fill.empty() && fill != "none" && fill != "currentColor") {
        *error = origin + ": <" + tag.name +
                 "> 的 fill 不支持（颜色由控件前景色决定）";
        return IconPtr();
      }
      if (!inspectStroke(tag)) return IconPtr();
      continue;
    }

    Path path;
    if (tag.name == "path") {
      const std::string d = attributeOf(tag, "d");
      if (d.empty()) {
        *error = origin + ": <path> 缺 d 属性";
        return IconPtr();
      }
      PathScanner scanner(d, origin + " <path>");
      if (!scanner.run(&path, error)) return IconPtr();
      const std::string elementFill = attributeOf(tag, "fill");
      if (elementFill == "none") {
        sawFillNone = true;
      } else if (!elementFill.empty() && elementFill != "currentColor") {
        *error = origin + ": <path> 的 fill 不支持（颜色由控件前景色决定）";
        return IconPtr();
      }
      if (elementFill == "currentColor") {
        fillPaths.push_back(path);
      } else {
        anyImplicitPath = true;
      }
    } else if (!shapePath(tag, &path, error, origin)) {
      // 不认识的标签（text / image / use / 滤镜…）明确报错。
      *error = origin + ": 不支持的 SVG 元素 <" + tag.name + ">";
      return IconPtr();
    } else {
      const std::string elementFill = attributeOf(tag, "fill");
      if (elementFill == "none") {
        sawFillNone = true;
      } else if (!elementFill.empty() && elementFill != "currentColor") {
        *error = origin + ": <" + tag.name +
                 "> 的 fill 不支持（颜色由控件前景色决定）";
        return IconPtr();
      }
      if (elementFill == "currentColor") {
        fillPaths.push_back(path);
      } else {
        anyImplicitPath = true;
      }
    }
    if (!inspectStroke(tag)) return IconPtr();
    if (!path.empty()) paths.push_back(std::move(path));
  }

  if (!sawSvg) {
    *error = origin + ": 不是一个 SVG（找不到 <svg> 元素）";
    return IconPtr();
  }
  if (paths.empty()) {
    *error = origin + ": SVG 里没有任何可画的路径";
    return IconPtr();
  }
  const bool paintStroke = sawStroke || (sawFillNone && anyImplicitPath);
  const bool paintFill = !sawFillNone;
  return Icon::fromVector(std::move(paths), gridWidth, gridHeight,
                          paintStroke, paintFill, std::move(fillPaths));
}

IconPtr loadIconResource(const std::string& name, std::string* error) {
  bytecode::Resource resource;
  if (!findIconResource(name, &resource)) {
    *error = "ui.icon: 产物里没有资源 '" + name + "'（有：" + resourceList() +
             "）";
    return IconPtr();
  }

  // SVG 是文本，位图是二进制。判据用**后缀**而不是内容嗅探：作者写
  // `logo.png` 就是想放一张位图，而内容嗅探会把一个写错的 SVG 当成二进制
  // 交给解码器，报出来的错是「解码失败」——离真正的问题有十万八千里。
  if (isBitmapName(name)) {
    std::shared_ptr<Image> image =
        native::loadImage(resource.data, resource.size);
    if (!image) {
      *error = "ui.icon: 解码 '" + name + "' 失败（不是有效的图片，或格式不支持）";
      return IconPtr();
    }
    return Icon::fromImage(std::move(image));
  }
  if (isSvgName(name)) {
    const std::string text(reinterpret_cast<const char*>(resource.data),
                           resource.size);
    return parseSvgIcon(text, "assets/" + name, error);
  }

  // 没后缀：按内容猜一次。资源名本来就不带后缀（打包时去掉了），所以
  // `ui.icon("logo")` 走到的就是这里——那时唯一能用的判据是开头几个字节：
  // `<` 是 SVG/XML，`\x89PNG` 是 PNG。
  if (resource.size > 0 && resource.data[0] == '<') {
    const std::string text(reinterpret_cast<const char*>(resource.data),
                           resource.size);
    return parseSvgIcon(text, "assets/" + name, error);
  }
  std::shared_ptr<Image> image =
      native::loadImage(resource.data, resource.size);
  if (!image) {
    *error = "ui.icon: 资源 '" + name +
             "' 既不是 SVG 也不是能解码的图片";
    return IconPtr();
  }
  return Icon::fromImage(std::move(image));
}

}  // namespace ui
}  // namespace aipy
