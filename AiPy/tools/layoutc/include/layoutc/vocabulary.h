// 布局 XML 的词汇表：标签 → 控件种类，属性 → 规范名 + 值类型。
//
// ── 为什么这张表在编译器里、不在运行期 ──
//
// 它回答的都是「编译期就能决定」的问题：
//
//   `TextView` 是哪个控件        → 字符串池里存 `label`
//   `textSize` 的真名是什么      → 字符串池里存 `font_size`
//   `bold="true"` 是布尔还是字符串 → 存 kBool + 1
//
// 运行期只需要「按标记读一个值，调 setProperty」。库因此一行都不认识
// `camelCase`、不认识 `TextView`、也没有「猜这个字符串像不像数字」这类逻辑。
//
// ── 为什么未知标签/属性必须报错 ──
//
// 静默跳过的症状是最差的一种：`backgroud="#fff"` 拼错了，打包成功、界面正常
// 出来、只是少了那块底色。人这时会去查绘制代码，而真正的问题是拼写。
// 所以两个都是硬错误，并且带上文件名与行号。
#pragma once

#include <string>

#include "layoutc/format.h"

namespace layoutc {

// 标签名 → 规范种类名（`createView` 认的那些）。
//
// 同时接受 Android 风格的大写名与本库自己的小写名，两者映射到同一个种类：
// `LinearLayout` 与 `group` 不是两种语义，只是一个名字的两种写法。
// 拼错（`Linearlayout`）不退回成普通 View——见文件头。
const char* kindOfTag(const std::string& tag);

// 全部认得的标签名，逗号分隔。「未知标签」的报错要把它们列出来：作者要找的
// 往往就是列表里那个拼对了的名字。
std::string tagNames();

// 一个属性的「规范名 + 值类型」。
struct AttributeSpec {
  const char* canonical;  // 真名：`font_size`，不是 `textSize`
  ValueType type;
};

// `name` 是 XML 里写的那个（可能是别名）。
//
// 返回 false = 不认识的属性。返回值而不是指针：表里的行是 `static const`，
// 用一个「指向内部结构」的指针会让调用方依赖那张表的布局——早先这里试过
// 两个字段的结构体去 reinterpret_cast 三字段的表，那只是凑巧能跑。
bool specOfAttribute(const std::string& name, AttributeSpec* out);

// 简写属性在编译期就展开成两条：`paddingHorizontal="12"` 等于左右各 12。
//
// 为什么放在编译期：它是「外部格式的糖」，运行期不该为了它让
// `View::setProperty` 多认两个名字。`out` 至少两个位置，返回展开的条数
// （1 或 2）。
int expandAttribute(const std::string& name, AttributeSpec* out);

// 全部认得的属性名，逗号分隔（用于「未知属性」的报错）。
std::string attributeNames();

}  // namespace layoutc
