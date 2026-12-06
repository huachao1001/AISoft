// `archive.pack_u64(value)` —— 把一个整数编成 8 字节小端 bytes。
//
// 单独一个编译单元的理由与 `pack_u32` / `get_u64` 相同：按需链接的粒度是
// `.obj`，只编 32 位字段的脚本不该把 64 位那份带进产物。
#include "aipy/pylib.h"
#include "bytes_le.h"

namespace {

aipy::Value packU64Impl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("archive.pack_u64: 需要 (value)");
    return aipy::Value();
  }
  std::string out;
  aipy::archive::appendLittleEndian(
      &out, 8, static_cast<std::uint64_t>(args[0].toInt()));
  return aipy::Value::bytes(std::move(out));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, pack_u64, packU64Impl);
