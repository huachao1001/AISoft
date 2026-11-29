// 布局资源：从产物里取一份已编译的布局，建出一棵 View 树。
//
// ── 这个头为什么不在 ui.h 里 ──
//
// `ui.h` 是脚本可见的契约（View / Window / Painter）。布局是本库内部的一种
// **输入格式**——现在是 `layoutc` 的二进制格式，将来可能换。把读取器的形状
// 写进对外头，等于让「换一种布局格式」变成破坏性变更。
//
// ── 目录为什么叫 `layout/` 而不是 `xml/` ──
//
// 早先这里是 `src/libs/ui/src/xml/`：一个 XML 解析器加资源读取，运行期解析
// 文本。现在 XML 只在构建期存在（`tools/layoutc`），运行期只剩「读结构化
// 字节」与「从产物里取资源」。名字跟着事实走——它装的是布局，不是 XML。
#pragma once

#include "aipy/ui/ui.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace ui {

// 布局格式的定义与读取见 `layout/format.h`（`parseCompiledLayout` 在那里
// 声明，测试直接用它喂字节，不必真打包一个 exe）。
//
// `ui.load()` 真正做的事：从自己的映像里按名字取出已编译的布局，交给解析器。
//
// 找不到时 `error` 会列出产物里**有哪些**资源：拼错名字的症状是「界面没
// 出来」，而「有 main，没有 mian」比一句 not found 快得多。
bool loadResourceLayout(const std::string& name, ViewPtr* root,
                        std::string* error);

// 列出产物里的资源名（排错与测试用）。
std::vector<std::string> layoutResourceNames();

}  // namespace ui
}  // namespace aipy
