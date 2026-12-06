// `archive.decompress(data, raw_size)` —— 把一块解回原始 bytes。
//
// ── 为什么必须给 raw_size ──
//
// XPRESS_HUFF 的块里没有「解压后多大」这个字段：`Decompress` 要求调用方
// 先给一块足够大的输出缓冲。安装包把 `size` 写进清单，所以这个数字在
// 调用方手上——那也是唯一可靠来源。不猜、不试错：猜错时 Decompress 会
// 截断或失败，而截断是静默的数据损坏。
//
// 失败返回 None。
#include "aipy/archive/codec.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value decompressImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("archive.decompress: 需要 (bytes, raw_size)");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("archive.decompress: 第一个参数必须是 bytes");
    return aipy::Value();
  }
  const long long rawSize = args[1].toInt();
  if (rawSize < 0) {
    aipy::diagnose("archive.decompress: raw_size 不能为负");
    return aipy::Value();
  }
  const std::string& packed = args[0].asString();

  std::vector<std::uint8_t> raw;
  if (!aipy::archive::decompressBuffer(
          reinterpret_cast<const std::uint8_t*>(packed.data()), packed.size(),
          static_cast<std::size_t>(rawSize), &raw)) {
    aipy::diagnose("archive.decompress: 解压失败（数据被截断或 raw_size 不对）");
    return aipy::Value();
  }
  return aipy::Value::bytes(
      std::string(reinterpret_cast<const char*>(raw.data()), raw.size()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, decompress, decompressImpl);

