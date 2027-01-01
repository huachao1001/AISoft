// 控件之间的共用工具。声明与「为什么只有这两个在这里」见 `view_kit.h`。
//
// 单独一个编译单元而不是分散到各控件文件：这两个函数都各有两个以上使用者，
// 而「复制一份」在改动时必然漏掉一处。它们都不是热循环（每次绘制一次），
// 所以跨 obj 的代价可以接受。
#include "core/view_kit.h"

#include "platform/native.h"

#include <algorithm>
#include <vector>

namespace aipy {
namespace ui {

namespace {

int scaledBy(int design, int dpi) {
  return static_cast<int>(static_cast<long long>(design) * (dpi > 0 ? dpi : 96) /
                          96);
}

}  // namespace

IconTextLayout placeIconText(int pixelIcon, int gap, int textWidth,
                             const Rect& content, int placement, int align,
                             int dpi) {
  IconTextLayout out;
  const int size = pixelIcon;
  const int spacing = scaledBy(gap, dpi);
  // `placement == 0` 是「只画图标」：文字被**整个忽略**，不是排到图标下面或
  // 右边。这条语义从 `role` 按钮来——`<Button role="minimize"/>` 里没有文字，
  // 但一个写了 `text` 又标了 `none` 的按钮也不该画出字来。早先由 `placeIcon`
  // 返回空矩形 + 调用方 `if (iconPlacement == 0) return;` 共同保证，现在集中
  // 在这里：一个地方决定「画不画文字」，调用方不必各记一遍。
  const int textW = placement == 0 ? 0 : textWidth;

  // 图标在上：竖排。图标占顶上一整条、文字从它下面 `gap` 处开始。
  //
  // 图标不放 `content` 正中间：竖排时它的位置由「文字在下面」决定，居中会
  // 让图标与文字之间凭空多出一半余量，那与横排那个缺陷是同一个形状。
  if (placement == 2) {
    out.icon = Rect{content.left + (content.width() - size) / 2, content.top,
                    content.left + (content.width() - size) / 2 + size,
                    content.top + size};
    out.text = Rect{content.left, out.icon.bottom + spacing, content.right,
                    content.bottom};
    return out;
  }

  // 横排（图标左 / 图标右 / 只有图标）：三者拼成**一段**，整段按 align 落位。
  //
  // `contentWidth` 只算真正要画的东西，所以 `gap` 就是图标与文字之间那段
  // 空白的全部来源。早先「图标贴左 + 文字在剩余区居中」会把居中余量塞进
  // 两者中间，那正是「图标与文字间距太大」的根因。
  const int totalWidth = size + (textW > 0 ? spacing + textW : 0);
  int left = content.left;
  if (align == 1 || placement == 0) {
    // 「只有图标」不看 align：那一段只有一个元素，居中是唯一合理的位置。
    // 早先它也是居中的（`placeIcon` 在 placement 0 时自己居中），这里不能
    // 因为顺手改成按 align 就把系统标题栏按钮的叉挪到角上。
    left = content.left + (content.width() - totalWidth) / 2;
  } else if (align == 2) {
    left = content.right - totalWidth;
  }
  if (left < content.left) left = content.left;

  if (placement == 3) {
    // 图标在右：文字先，图标后。文字框宽度固定为量出来的宽度，别的都不给——
    // 给多了它又会去居中，间距又变。
    out.text = Rect{left, content.top,
                    textW > 0 ? left + textW : left, content.bottom};
    const int iconLeft = textW > 0 ? out.text.right + spacing : left;
    const int iconTop = content.top + (content.height() - size) / 2;
    out.icon = Rect{iconLeft, iconTop, iconLeft + size, iconTop + size};
    return out;
  }

  // 图标在左（或只有图标）。
  const int iconTop = content.top + (content.height() - size) / 2;
  out.icon = Rect{left, iconTop, left + size, iconTop + size};
  if (textW > 0) {
    const int textLeft = out.icon.right + spacing;
    out.text = Rect{textLeft, content.top, textLeft + textW, content.bottom};
  }
  return out;
}

// 省略号截断：文本比可用宽度长时截到最后一个放得下的码点 + "…"。
std::string ellipsize(const std::string& utf8, int maxWidth, int pixelSize,
                      bool bold, bool tight, const std::string& family) {
  if (utf8.empty() || maxWidth <= 0) return std::string();

  // 用「整串」与「前缀 + 省略号」的实测宽度判断，而不是把分别量出的
  // 前缀宽与省略号宽相加：默认 MeasureString 在每段文字左右各带 em/6
  // 留白，两项相加会把留白算两遍，导致 TextView 提前一个汉字省略。
  auto widthOf = [&](const std::string& value) {
    if (tight) {
      return native::advanceTextStyled(value, pixelSize, bold, false, false,
                                       family);
    }
    return native::measureText(value, pixelSize, bold).width;
  };
  if (widthOf(utf8) <= maxWidth) return utf8;

  // 码点边界表：省略号保留尽量多的完整码点，按字节退会把汉字劈成两半。
  // 前缀 + 省略号的宽度随码点数单调不减，用二分而不是逐字回退——会话
  // 标题可能很长，逐字从尾部测量会退化成 O(n²)。
  static const char* kEllipsis = "\xE2\x80\xA6";
  std::vector<std::size_t> bounds;
  bounds.push_back(0);
  std::size_t at = 0;
  while (at < utf8.size()) {
    const unsigned char lead = static_cast<unsigned char>(utf8[at]);
    std::size_t step = 1;
    if ((lead & 0xE0) == 0xC0) {
      step = 2;
    } else if ((lead & 0xF0) == 0xE0) {
      step = 3;
    } else if ((lead & 0xF8) == 0xF0) {
      step = 4;
    }
    if (at + step > utf8.size()) step = 1;
    at += step;
    bounds.push_back(at);
  }
  const int count = static_cast<int>(bounds.size()) - 1;
  int lo = 0;
  int hi = count;
  int best = -1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const std::string candidate =
        utf8.substr(0, bounds[static_cast<std::size_t>(mid)]) + kEllipsis;
    if (widthOf(candidate) <= maxWidth) {
      best = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (best < 0) return std::string(kEllipsis);
  return utf8.substr(0, bounds[static_cast<std::size_t>(best)]) + kEllipsis;
}

}  // namespace ui
}  // namespace aipy
