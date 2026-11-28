// 字节码文件的读取：把构建期产物变成 `vm::Program`。
//
// 「怎么读自己的字节码」属于语言运行时，不属于宿主——就像 CPython 的
// marshal 在解释器里。放到宿主里会让「换个宿主就得重写加载器」，正是
// 拆 AiPy 出去要避免的事。
//
// 格式权威定义在 tools/pyuic/bytecode_pack.py 头部。这里没有对齐填充，
// 全部小端定长，读失败一律报错而不是猜——文件是构建期产物，读不通说明
// 打包与加载器版本不一致。
#pragma once

#include "aipy/vm.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace bytecode {

inline constexpr char kMagic[8] = {'A', 'I', 'P', 'Y', 'B', 'C', '0', '1'};
inline constexpr std::uint16_t kVersion = 12;

struct Result {
  vm::Program program;
  bool failed = false;
  std::string error;
};

// 从内存读。不持有 data：返回的 Program 里已有全部数据的副本。
Result load(const std::uint8_t* data, std::size_t size);

inline Result load(const std::vector<std::uint8_t>& data) {
  return load(data.data(), data.size());
}

// ── 追加在可执行文件尾部的字节码 ──
//
// 打包成 exe 的做法：把字节码直接追加到 launcher 的 PE 镜像后面，再写
// 16 字节尾部索引。Windows 加载器只认节表，尾部多余字节不影响启动，
// 所以不需要资源段、不需要内置解压、也不需要任何 C++ 编译器参与打包。
//
// 判据放在尾部而不是头部：头部是 PE 镜像的地盘，改它就得重写节表。
//
// 尾部 16 字节：magic "AIPYAPP1" + payload 长度 u64（小端）。
inline constexpr char kAttachedMagic[8] = {'A', 'I', 'P', 'Y', 'A', 'P', 'P', '1'};
inline constexpr std::size_t kAttachedTrailerSize = 16;

struct Attached {
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
};

// 在整份文件里找追加的字节码。找不到返回 false——调用方据此区分
// 「这个 exe 是打包产物」和「这个是裸 launcher」。
bool findAttached(const std::uint8_t* file, std::size_t size, Attached* out);

// 先找再读。没有内嵌脚本时报错而不是回落到空程序：静默跑一个空程序
// 会让用户以为脚本逻辑被优化掉了。
Result loadAttached(const std::uint8_t* file, std::size_t size);

// ── 追加在字节码之前的资源 ──
//
// 打包产物里除了脚本，还要带界面布局这类「应用自己的数据」。它们不参与
// 执行，只在运行时按名字取出来——所以不进字节码格式，而是挂在字节码
// **前面**：
//
//     [launcher][资源区][资源头 12 字节][字节码][16 字节尾部]
//
//     资源头 = "AIPYRES1" (8) + u32 资源区字节数
//     资源区 = u32 条目数 + (text 名字, text 内容) * 条目数   （text = u32 长度 + 字节）
//
// ── 为什么在字节码前面，而不是后面 ──
//
// 尾部那 16 字节是「字节码在哪」的唯一答案，而且已经被 `--unbundle`、Python
// 侧的 bundle oracle、以及已经发出去的产物依赖着。资源只能放在它**前面**，
// 那条索引才不用改一个字节。
//
// 定位因此是一步倒推：先读尾部拿到字节码起点，再读紧邻它前面的 12 字节
// 资源头。头里那个长度字段既是「资源区有多长」，也是完整性校验——数字
// 对不上就当没有资源，不猜。
//
// 为什么字节码读取端不必知道这件事：`load()` 按格式读完就停，从不检查
// 「是不是还有剩余」。这条性质是刻意的——让加载器对前后的追加数据免疫，
// 后面再加别的块就不用动它。
inline constexpr char kResourceMagic[8] = {'A', 'I', 'P', 'Y', 'R', 'E', 'S', '1'};

struct Resource {
  std::string name;
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
};

// 按名字取一个内嵌资源。找不到、或产物里根本没有资源区，返回 false。
//
// 返回的指针指进调用方给的 file 缓冲区，不拷贝——资源动辄几十 KB，而
// 调用方本来就持有整个映像。
bool findResource(const std::uint8_t* file, std::size_t size,
                  const std::string& name, Resource* out);

// 列出全部资源名（排错用：报「找不到 main」时把有哪些一并说出来，
// 比让作者去猜拼写快得多）。
std::vector<std::string> resourceNames(const std::uint8_t* file,
                                       std::size_t size);

}  // namespace bytecode
}  // namespace aipy
