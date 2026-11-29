// 控件之间的共用工具。声明与「为什么只有这两个在这里」见 `view_kit.h`。
//
// 单独一个编译单元而不是分散到各控件文件：这两个函数都各有两个以上使用者，
// 而「复制一份」在改动时必然漏掉一处。它们都不是热循环（每次绘制一次），
// 所以跨 obj 的代价可以接受。
#include "core/view_kit.h"

#include "platform/native.h"

#include <algorithm>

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
// ── 为什么不能靠后端裁 ──
//
// GDI+ 的 `StringTrimmingEllipsisCharacter` 要配合「固定矩形 + 允许裁」才有
// 效果，而那套参数会连「只差一像素」的字也吞掉。这里自己算：宽度可预测，
// 且与 `measureText` 同一把尺子。
std::string ellipsize(const std::string& utf8, int maxWidth, int pixelSize,
                      bool bold) {
  if (utf8.empty() || maxWidth <= 0) return std::string();
  if (native::measureText(utf8, pixelSize, bold).width <= maxWidth) return utf8;

  // 从尾部逐个码点往前退，直到「剩余 + 省略号」放得下。
  static const char* kEllipsis = "\xE2\x80\xA6";
  const int reserve = native::measureText(kEllipsis, pixelSize, bold).width;
  std::size_t keep = utf8.size();
  while (keep > 0) {
    // 退一个完整码点：按字节退会把汉字劈成两半，画出来是方块。
    std::size_t at = keep - 1;
    while (at > 0 && (static_cast<unsigned char>(utf8[at]) & 0xC0) == 0x80) --at;
    const std::string prefix = utf8.substr(0, at);
    if (native::measureText(prefix, pixelSize, bold).width + reserve <= maxWidth) {
      return prefix + kEllipsis;
    }
    keep = at;
  }
  return std::string(kEllipsis);
}

}  // namespace ui
}  // namespace aipy
