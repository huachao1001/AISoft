// 安装包格式：清单 + 逐文件压缩块，插进 AiPy 产物里。
//
// ── 为什么插在资源区之前 ──
//
// AiPy 产物末尾 16 字节是字节码索引（`AIPYAPP1` + 字节码长度），资源区紧贴
// 在字节码前面（从字节码起点倒推 12 字节读资源头）。安装器数据插在这两处
// 之前时，字节码与索引一起后移、相对位置不变，读取端一行都不用改：
//
//   [launcher][清单][压缩块…][AISETUP1 40B][资源区][资源头][字节码][AIPYAPP1]
//
// ── 为什么每个文件单独压缩 ──
//
// 整包压成一个流的话，解压要么一次性占满内存（几百 MB 的包直接失败），
// 要么写一个流式解压器。逐文件压缩让每个块独立解压：任何时刻内存里只有
// 一个文件，进度也能精确到文件。代价是每块各有一份字典，压缩率略低——
// 对安装包这种「大文件少、小文件多」的形状，这点损失远小于内存风险。
//
// ── Trailer 字段（全部小端，共 40 字节）──
//
//   +0   magic "AISETUP1"（8）
//   +8   u32 格式版本
//   +12  u32 清单字节数
//   +16  u64 清单起点（文件绝对偏移，也就是数据区起点）
//   +24  u64 数据长度（清单 + 全部压缩块）
//   +32  u64 文件数（校验用）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace AiInstaller {

inline constexpr std::size_t kTrailerSize = 40;
inline constexpr char kPackageMagic[8] = {'A', 'I', 'S', 'E', 'T', 'U', 'P', '1'};
inline constexpr std::uint32_t kFormatVersion = 2;

// AiPy 尾部索引与资源头。定位规则见 aipy/bytecode.h，这里只复制定位所需的
// 常量——打包器不链接 AiPy 运行时。
inline constexpr std::size_t kAiPyTrailerSize = 16;
inline constexpr std::size_t kAiPyResourceHeaderSize = 12;
inline constexpr char kAiPyMagic[8] = {'A', 'I', 'P', 'Y', 'A', 'P', 'P', '1'};
inline constexpr char kAiPyResourceMagic[8] = {'A', 'I', 'P', 'Y', 'R', 'E', 'S', '1'};

// 小端读写。inline 在头里：安装器 pylib 与打包器各在自己那几个 obj 里用，
// 放进单独 .cpp 会让 pylib 链接时找不到符号。
inline std::uint32_t readU32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}
inline std::uint64_t readU64(const std::uint8_t* p) {
  std::uint64_t value = 0;
  for (int i = 7; i >= 0; --i) value = (value << 8) | p[i];
  return value;
}
inline void appendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xFF));
}
inline void appendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
  for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xFF));
}

// ── 压缩 ──
//
// Windows 自带的 compressapi（XPRESS_HUFF）。不用第三方库：安装器要能拷到
// 任何一台 Windows 上跑。打包器用它压缩，安装器 pylib 里有一份同样的实现
// （pylib 不能链接 `src/archive.cpp`，见 package.cpp 里的说明）。
bool compressBuffer(const std::uint8_t* data, std::size_t size,
                    std::vector<std::uint8_t>& out);
bool decompressBuffer(const std::uint8_t* packed, std::size_t packedSize,
                      std::size_t rawSize, std::vector<std::uint8_t>& out);

// ── AiPy 产物定位 ──

// 给定整份映像，算出安装器数据该插入（也是它右边界）的位置。
// 不是 AiPy 产物返回 false。打包器用。
bool findBundleStart(const std::vector<std::uint8_t>& image, std::uint64_t* out);

// ── 资源区改写 ──
//
// 清单指定的图标要在安装界面显示，而 `ui.icon()` 只从产物资源区取数据。
// 所以打包期把图标加进资源区。函数返回 false 表示这份映像没有资源区
// （裸 launcher），此时会把整份数据当成「零条资源」重建一个。
bool addResource(std::vector<std::uint8_t>& image, const std::string& name,
                 const std::vector<std::uint8_t>& data, std::string& error);

}  // namespace AiInstaller
