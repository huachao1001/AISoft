// XML 布局：把 `assets/` 里的布局文本读成一棵 View 树。
//
// ── 这条路径的两端 ──
//
//     打包期  pcc 发现脚本旁边的 `assets/**.xml`，按「文件名去扩展名」命名，
//             编进 exe 的资源区（见 `include/aipy/bytecode.h`）。
//     运行期  `ui.load("main")` 取出那段字节，调这里的 `parseLayout`。
//
// 与 AiUI / PyUI 的差别是**解析发生在哪一侧**：它们在构建期把 XML 编成
// C++，这里在运行期解析。理由是铁律九——打包不许调 `cl.exe`。付出的是
// 微秒级的解析开销，换来的是「改布局不用碰 C++ 工具链」。
//
// ── 这个头为什么不在 ui.h 里 ──
//
// `ui.h` 是脚本可见的契约（View / Window / Painter）。XML 是本库内部的一种
// **输入格式**，将来可能有 JSON、可能有代码生成。把解析器的形状写进对外
// 头，等于让「换一种布局格式」变成破坏性变更。
//
// `buildNode` 公开是因为测试要直接喂一段 XML 字符串，不必真的打包一个 exe。
#pragma once

#include "aipy/ui/ui.h"

#include <string>

namespace aipy {
namespace ui {

// 解析一段 XML，产出根视图。失败时 `error` 带 `来源:行号: 说明`。
//
// 只认一个受限子集：元素、属性、自闭合、注释、`<?xml?>`、CDATA、文本节点。
// 没有命名空间与 DTD——为一个子集拖进完整解析器不划算，与 `json` 自己做
// 编解码是同一个判断。
bool parseLayout(const std::string& xml, const std::string& origin,
                 ViewPtr* root, std::string* error);

// 从打包产物里按名字取布局并解析。`name` 是资源名（不带扩展名）。
//
// 找不到时 `error` 会列出产物里**有哪些**资源：拼错名字的症状是「界面没
// 出来」，而「有 main，没有 mian」比一句 not found 快得多。
bool loadResourceLayout(const std::string& name, ViewPtr* root,
                        std::string* error);

// 列出产物里的资源名（排错与测试用）。
std::vector<std::string> layoutResourceNames();

std::string trim(const std::string& text);

}  // namespace ui
}  // namespace aipy
