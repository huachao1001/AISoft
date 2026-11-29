// 布局资源（`.layout`）的二进制格式。
//
// ── 为什么运行期不该有 XML ──
//
// 早先 `pcc` 把 `assets/*.xml` **原样**塞进产物，`ui.load()` 在运行期解析。
// 那让库背上了一整套 XML 概念：一个解析器、一张标签别名表（`TextView` →
// `label`）、一张属性别名表（`camelCase` → `font_size`）、一套「字符串还是
// 数字」的猜测规则（`width="120"` / `weight="1.5"` / `bold="true"`）。
//
// 这些全是**编译期就能决定**的事，而且它们错的时候症状最差：XML 里拼错一个
// 属性名，打包照样成功，运行起来才发现界面上少一块底色。把决定挪到编译期，
// 同一件事就变成「打包失败，并指出是哪一行哪个名字」。
//
// 所以运行期只剩下「读一串结构化的字节，建一棵 View 树」——没有文本、没有
// 别名、没有类型猜测。
//
// ── 格式 ──
//
//     [8]   magic "AIPYLAY1"
//     [4]   u32 字符串条数
//     [4]   u32 种类与属性值的**类型标记**版本（见 kFormatVersion）
//     [#]   字符串池：每条 u32 长度 + 字节（UTF-8，不含结尾零）
//     [4]   u32 节点数
//     [#]   节点记录，深度优先前序：
//             u32 kind        字符串池下标（规范名：group / label / …）
//             u32 text        文本下标，0xFFFFFFFF 表示没有
//             u32 attrCount
//             [ u32 name, u8 type, 值 ] * attrCount
//             u32 childCount
//
// ── 值为什么要带类型标记 ──
//
// 这是整套改动里最值钱的一处。`View::setProperty` 的契约是「数值就是数值」，
// 而 XML 里一切都是字符串。早先运行期要用 `looksNumeric()` 猜、要用一个
// 硬编码的布尔属性名清单把 `"false"` 翻成 False（否则非空字符串在 `toBool()`
// 里是 True）。那张清单是必然会漏的——漏一个的症状是「`visible="false"`
// 的控件仍然显示」。
//
// 现在类型在编译期就定了，运行期只是按标记读一个值出来。
//
// ── 为什么没有「孩子节点偏移表」 ──
//
// 深度优先 + childCount 足够：读一个节点之后紧接着读它的 childCount 个子树，
// 位置自洽。多一张偏移表就多一个会写错的地方，而省下的只是「顺序读」这件事
// ——那本来就是最便宜的部分。
//
// ── 与读取端的一致性 ──
//
// 写端在这里（构建期，`layoutc`），读端在
// `src/libs/ui/src/layout/parse.cpp`（运行期）。两份实现是既有的分工
// （`tools/pcc/include/pcc/backend/bundle.h` 与 `include/aipy/bytecode.h`
// 已经是这个关系），理由是 `tools/` 只依赖标准库、链不进 `aipy.lib`。
//
// 不一致的症状是「布局读出来是乱码或整棵树为空」。所以两边各自逐字写清格式，
// 并由 `aipy_lib_ui` 的往返用例钉住：一份 XML 编译后必须解析出与源文件等价
// 的树。
#pragma once

#include <cstdint>

namespace layoutc {

// 8 字节。读取端逐字比较，改格式就换这里——同一个 magic 配两种布局是最糟的
// 情况：读端不会报错，只会按错误的偏移解析出一棵看似正常的树。
inline constexpr char kLayoutMagic[8] = {'A', 'I', 'P', 'Y', 'L', 'A', 'Y', '1'};

// 值类型标记。读取端按同一张表解释，多一个类型就要两边同时改。
enum class ValueType : std::uint8_t {
  kString = 0,      // u32 字符串池下标
  kInt = 1,         // i64
  kFloat = 2,       // f64（IEEE 754 小端）
  kBool = 3,        // u8（0 / 1）
  kStringList = 4,  // u32 条数 + 每条 u32 下标
  // 「数字或关键字」：尺寸用的类型。
  //
  // `width="120"` 必须读回来是数字（脚本写 `w.width + 1`，字符串加不了），
  // 而 `width="match"` 必须保持字符串（`sizeValue` 认它）。所以它既不能
  // 定成 kInt 也不能定成 kString——早先把它当成 kString，症状是
  // `<Button width="46"/>` 之后 `width + 1` 得到 0，因为字符串无法参与加法。
  //
  // 存法：u8 标记（0 = 整数，1 = 关键字）+ 整数或字符串下标。
  kSize = 5,
};

// 文本下标用 0xFFFFFFFF 表示「没有文本」，而不是「空字符串」。
//
// 为什么区分：`<TextView/>` 与 `<TextView text=""/>` 在语义上不同——后者是
// 作者明确设过 text（可能盖掉别处给的默认值），前者没设。用一个哨兵保留
// 这个差别，代价是 4 个字节。
inline constexpr std::uint32_t kNoIndex = 0xFFFFFFFFu;

// 嵌套深度上限。写端与读端各自夹住：布局嵌套几十层已经是极限，
// 而递归读取遇到构造出来的深树会直接吃掉调用栈。
inline constexpr int kMaxDepth = 64;

}  // namespace layoutc
