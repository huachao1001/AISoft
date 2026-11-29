// 把字节码接到 launcher 尾部，产出可直接运行的 exe。
//
// ── 为什么是「追加」而不是资源段 ──
//
// Windows 加载器只按节表映射镜像，尾部多余字节不参与加载。所以打包就是
// 「复制 launcher + 写[资源区] + 写字节码 + 写 16 字节索引」，零外部工具。
// 资源段要 rc.exe 并改 PE 节表；C++ 数组字面量要每次重新编译——那两条都
// 要求用户装一套 MSVC，与「只装链接器」的约束冲突。
//
// ── 格式 ──
//
//     [launcher 原始字节]
//     [资源区]                （可省略；见下）
//     [资源头 12 字节]        magic "AIPYRES1" + u32 资源区字节数
//     [字节码]
//     [尾部 16 字节]          magic "AIPYAPP1" + u64 字节码长度
//
// 索引放尾部：头部是 PE 头与节表的地盘。
//
// ── 为什么资源在字节码**前面** ──
//
// 尾部那 16 字节是「字节码在哪」的唯一答案，`--unbundle` 与 Python 侧的
// bundle oracle 都按它定位。资源区只能插在它和 launcher 之间，那两条路径
// 才不用改——`--unbundle` 取出来的仍然是一份完整、可执行的字节码。
//
// 不在资源头里也记字节码长度：尾部已经记了，写两遍就必然有一天不一致。
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pcc {

constexpr char kBundleMagic[8] = {'A', 'I', 'P', 'Y', 'A', 'P', 'P', '1'};
constexpr std::uint64_t kTrailerSize = 16;
constexpr char kResourceMagic[8] = {'A', 'I', 'P', 'Y', 'R', 'E', 'S', '1'};
constexpr std::uint64_t kResourceHeaderSize = 12;

// 读尾部索引。没有索引（裸 launcher）或长度越界时返回 false。
// length 是字节码长度。
bool readTrailer(const std::string& path, std::uint64_t* length);

// 把 bytecode 追加到 launcher 后面写到 output。成功返回产物大小。
//
// `resources` 是「名字 → 内容」的清单，可以留空（那时产物与旧格式逐字节
// 相同）。名字就是脚本里写的那个（`main`、`titlebar`），不带扩展名——
// 与 AiUI / PyUI 的「布局名 = XML 文件名去扩展名」是同一条约定。
bool bundleExecutable(
    const std::string& launcher, const std::string& bytecode,
    const std::string& output, std::uint64_t* size, std::string* error,
    const std::vector<std::pair<std::string, std::string>>& resources = {});

// 从打包产物里取出字节码写到 output。返回取出的字节数。
bool extractBytecode(const std::string& path, const std::string& output,
                     std::uint64_t* size, std::string* error);

// 列出产物里的资源名与大小。
//
// ── 为什么读这一侧要在这里再实现一遍 ──
//
// 写包在 `pcc`（构建机），读包在 `src/bytecode.cpp`（运行时）。两份实现
// 是既有的分工——`pack.cpp` 与 `bytecode.cpp` 已经是这个关系——理由是
// `pcc` 只依赖标准库（铁律五），链不进 `aipy.lib`。
//
// 两份不一致时的症状：`--resources` 能列出名字而运行时找不到。所以这个
// 函数只为「看产物里有什么」服务，判据仍由运行时的 `load()` 持有。
bool readResources(const std::string& path,
                   std::vector<std::pair<std::string, std::uint32_t>>* out);

// 取出一份资源的**内容**（拷进 out）。
//
// 为什么 `readResources` 不够：判断「产物里是编译后的布局还是 XML 原文」
// 只能看字节本身，而名字与大小对两种形态都成立。`pcc --resources --head`
// 与测试都走这里。
bool readResourceContent(const std::string& path, const std::string& name,
                         std::vector<std::uint8_t>* out);

}  // namespace pcc
