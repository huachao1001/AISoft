// 图标加载的内部入口：把「名字 → Icon」这一步拆成两半。
//
// ── 为什么单开一个头，而不是把它塞进 ui.h ──
//
// `Icon::fromResource` 依赖**资源的格式**（`aipy/bytecode.h`）与**平台的
// 解码器**（WIC/GDI+ 解 PNG）。而 `Icon` 的语义（画什么、怎么缩放、缺字体
// 怎么办）与那两件都无关——那是 `icon.cpp` 的事。
//
// 分成两个编译单元的理由与 `layout.cpp` / `resource.cpp` 相同：两种失败
// 模式必须能分开报。「拼错图标名」与「PNG 没打进产物」是不同的人在不同
// 时刻犯的错，混在一个函数里就没法给出不同的提示。
#pragma once

#include "aipy/ui/ui.h"

#include <string>

namespace aipy {
namespace ui {

// 按资源名造图标。`name` 是资源名（`assets/` 相对路径去扩展名）。
// 失败时 `error` 说明是哪一种失败：没有这个资源 / 后缀不认识 / 解码失败。
IconPtr loadIconResource(const std::string& name, std::string* error);

// 从一段 SVG 文本造图标（资源里的 `.svg` 走这里，测试也直接喂字符串）。
// 失败时说清是「没有 <svg> 元素」还是「哪个命令不认识」。
IconPtr parseSvgIcon(const std::string& text, const std::string& origin,
                     std::string* error);

}  // namespace ui
}  // namespace aipy
