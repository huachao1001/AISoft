// 布局编译器：XML 文本 → 二进制布局（`AIPYLAY1`）。
//
// ── 为什么编译在构建期 ──
//
// 见 `format.h` 的文件头。一句话：XML 里那些「猜」的事（别名、数字与布尔、
// 简写展开）全是编译期就能定下来的，而它们猜错的症状最难查——因为打包
// 会成功、界面也会出来，只是某一块不对。
//
// ── 这个工具不带 XML 概念进产物 ──
//
// 它自己读 XML、自己产出结构化字节。运行期的 `ui` 库只认 `AIPYLAY1`，
// 一行 XML 解析代码都不留。
//
// ── 为什么自己写一个小小的 XML 读取器 ──
//
// 只需要一个受限子集：元素、属性、自闭合、注释、`<?xml?>`、CDATA、文本节点。
// 没有命名空间、没有 DTD、没有实体引用（只解五个预定义实体与数字引用）。
// 为一个子集拖进完整解析器，与 `json` 库自己做编解码是同一个判断。
//
// **不做容错解析**：格式错就报错并指出行号。那正是「在编译期发现问题」
// 的全部价值。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace layoutc {

// 编译一段 XML，产出 `AIPYLAY1` 字节。
//
// `origin` 只用于报错（`assets/main.xml:12: ...`）。失败时 `error` 带出处与
// 行号，`out` 不被改动。
//
// 返回 true 时 `out` 是一份可以直接放进资源区的完整布局。
bool compileLayout(const std::string& xml, const std::string& origin,
                   std::vector<std::uint8_t>* out, std::string* error);

}  // namespace layoutc
