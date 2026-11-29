// 布局的二进制格式：读端。
//
// ── 运行期没有 XML ──
//
// 这条边界是刻意的：布局在构建期由 `layoutc` 编译成下面这种结构化字节，
// 运行期只做「读一条记录、建一个控件、把属性设上去」。库里因此没有：
//
//   * XML 解析器
//   * 标签别名表（`TextView` → `label`）
//   * 属性别名表（`textSize` → `font_size`）
//   * 「这个字符串像不像数字」的猜测
//   * 「哪些属性名是布尔」的硬编码清单
//
// 那些都是编译期的决定。留在运行期的那一份必然与编译器那份漂移，而漂移的
// 症状是「同一份 XML 在两种打包方式下表现不同」。
//
// 格式定义在 `tools/layoutc/include/layoutc/format.h`——那是唯一的真相源。
// 写端在 `tools/layoutc`（构建期），读端在这里（运行期）。两份实现是既有的
// 分工（`pcc` 与 `bytecode.cpp` 已经是这个关系），理由是 `tools/` 只依赖
// 标准库、链不进 `aipy.lib`。
//
// ── 读的时候一律先验边界 ──
//
// 产物是「作者的文件 + 编译器」，而编译器可能比运行期新。所以每读一步都
// 检查剩余长度与下标范围；越界时整棵树失败，返回一句「布局格式损坏」，
// 不按一个错误偏移继续解析——那样会得到「名字对、内容错」的树，最难查。
#pragma once

#include "aipy/ui/ui.h"

#include <cstdint>
#include <string>

namespace aipy {
namespace ui {

// 编译后布局的 magic。与 `layoutc::kLayoutMagic` 逐字相同。
inline constexpr char kLayoutMagic[8] = {'A', 'I', 'P', 'Y', 'L', 'A', 'Y', '1'};
inline constexpr std::uint32_t kLayoutNoIndex = 0xFFFFFFFFu;

// 编译后的布局内部是不是真有这个 magic。`ui.load()` 用它区分「格式不对」
// 与「名字不对」——两者要报不同的话，否则作者会去查资源名。
bool isCompiledLayout(const std::uint8_t* data, std::size_t size);

// 把一份编译后的布局读成 View 树。
//
// `origin` 只用于报错（`assets/main:12: ...` 那种形式在编译期就有，这里
// 报的是「产物里的第几个节点」——已经编译过，行号不再存在）。
bool parseCompiledLayout(const std::uint8_t* data, std::size_t size,
                         const std::string& origin, ViewPtr* root,
                         std::string* error);

}  // namespace ui
}  // namespace aipy
