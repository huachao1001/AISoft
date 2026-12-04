// 打包时给产物写图标与版本信息。
//
// ── 为什么要自己写 `.res`，而不是调 `rc.exe` ──
//
// 铁律九：打包不许引入编译器。`rc.exe` 是另一套工具（在 Windows SDK 里，
// 不在「只有链接器」的假定内），而它的输出格式（`.res`）是一个**简单且
// 稳定**的二进制结构：一棵资源目录树 + 若干条原始数据。写它只需要几十行，
// 而依赖 `rc.exe` 意味着「拿到 dist 的人必须装 Windows SDK」。
//
// 链接器完全接受 `.res` 作为输入（和 `.obj` 一样放在命令行上），所以这条
// 路径不需要碰 PE 节表——那才是真正麻烦的部分（改节表要重算校验和、要
// 保证 `.rsrc` 节的对齐与目录结构，写错的表现是产物直接无法加载）。
//
// ── 两种资源 ──
//
//   RT_ICON / RT_GROUP_ICON   任务栏、资源管理器、Alt+Tab 里显示的那个图标
//   RT_VERSION                属性对话框里的「文件说明 / 版本 / 产品名」
//
// 图标是最容易被忽略的一个：没有它，每个 AiPy 产物在任务栏上都是同一个
// 通用 exe 图标，用户根本分不清哪个是哪个程序。
//
// ── `.res` 格式：条目 + 各类型段 ──
//
//   [空 32 字节头]
//   [条目表]  每条 8 字节：{ u32 数据大小, u32 数据偏移 }
//            两个都非零 → 这是数据条目
//            大小 0、偏移非零 → 这是一个「类型段」标记
//   [各类型段] 每段：{ u32 类型, u32 条目数, 然后条目数 × 8 字节 {大小, 偏移} }
//   [数据]
//
// 偏移全部相对文件起始。这是 Windows 自 3.1 起的格式，没有变过。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pcc {

// 写一份 `.res`，只含图标（可选）与版本信息。
//
// `iconPath` 为空表示不写图标；`version` 为空表示不写版本信息。
// 产物为空（两样都没有）时返回 false 且不建文件——调用方据此跳过这个输入。
//
// ── 为什么内部要拆开图标组 ──
//
// Windows 的图标资源是两层：`RT_ICON` 存每张尺寸的位图，`RT_GROUP_ICON`
// 存「这个图标由哪几张、按什么顺序组成」。exe 里那个 `.ico` 文件本身就是
// 一个组（含 1..n 张），所以要把它的目录项与位图分开写。
bool writeResourceScript(const std::string& path, const std::string& iconPath,
                         const std::string& version,
                         const std::string& description, std::string* error);

}  // namespace pcc
