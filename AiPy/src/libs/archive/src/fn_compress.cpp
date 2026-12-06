// `archive.compress(data)` —— 把 bytes 压成一个 XPRESS_HUFF 块，返回 bytes。
//
// ── 为什么输入必须是 bytes 而不是 str ──
//
// 压缩的是**字节**。`str` 在脚本里是 UTF-8 文本，压缩它之前要先编码，
// 而那一步在调用方看起来是无操作的——但解压回来得到的是 bytes 不是 str，
// 于是「压了又解」的两个端点类型不同。直接要求 bytes，两端就对称了。
//
// 失败返回 None（本库不抛异常，与 fs / os 一致）。原因见 diagnose 通道。
#include "aipy/archive/codec.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value compressImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("archive.compress: 缺少参数（bytes）");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("archive.compress: 参数必须是 bytes（文本请先编码）");
    return aipy::Value();
  }
  const std::string& raw = args[0].asString();

  std::vector<std::uint8_t> packed;
  if (!aipy::archive::compressBuffer(
          reinterpret_cast<const std::uint8_t*>(raw.data()), raw.size(),
          &packed)) {    aipy::diagnose("archive.compress: 压缩失败（这台机器支持 compressapi 吗）");
    return aipy::Value();
  }
  return aipy::Value::bytes(
      std::string(reinterpret_cast<const char*>(packed.data()), packed.size()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, compress, compressImpl);

