// `archive` 的内部接口：XPRESS_HUFF 的块级压缩 / 解压。
//
// ── 为什么是 Windows 自带的 compressapi ──
//
// 安装包要能拷到任何一台 Windows 上跑，不能要求用户装 7-Zip 或 zlib。
// compressapi 从 Windows 8 起随系统提供（`cabinet.dll`），与「一个 exe
// 就能用」一致。
//
// ── 为什么逐块而不是整包一个流 ──
//
// 安装包里有几个大的 dll。整包解压要把全部内容同时放进内存（一个 2 GB
// 的包就要 2 GB 峰值），逐块解压的峰值只有「一块」的大小。代价是每块
// 各有一份字典，压缩率略低——对「大文件少、小文件多」的安装包，这点损失
// 远小于内存风险。
//
// ── 为什么压缩/解压与「字节读写」分成两个编译单元 ──
//
// 抽取粒度是 `.obj`：只做压缩的脚本不该把「校验目标文件是否一致」那段
// 比较代码拖进产物。两个文件各管一件事。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace archive {

// 把一个缓冲区压成 XPRESS_HUFF 块。成功返回 true。
//
// 空输入也会产出一个合法的块（1 字节），让「零字节文件」走同一条解码路径
// ——否则调用方要为自己的块格式加一个特例。
bool compressBuffer(const std::uint8_t* data, std::size_t size,
                    std::vector<std::uint8_t>* out);

// 把一块解成 rawSize 字节。packedSize 与 rawSize 不一致时返回 false。
bool decompressBuffer(const std::uint8_t* packed, std::size_t packedSize,
                      std::size_t rawSize, std::vector<std::uint8_t>* out);

// 压缩算法是否可用（老系统上 cabinet.dll 可能缺失）。脚本侧用它给出
// 一句「这台机器不支持」而不是一个空 bytes。
bool available();

}  // namespace archive
}  // namespace aipy
