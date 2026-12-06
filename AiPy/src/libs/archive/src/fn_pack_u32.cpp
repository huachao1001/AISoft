// `archive.pack_u32(value)` —— 把一个整数编成 4 字节小端 bytes。
//
// ── 为什么是「生成一段 bytes」而不是「写进某个 bytes」 ──
//
// 与 `get_u32` 对称，也与 bytes 的不可变性一致：调用方拿到这 4 个字节之后
// 既可以 `f.seek(off); f.write(...)` 原地改一条尾部，也可以把它拼进一段新
// 的头部。两种用法都不需要一份「可变缓冲」。
//
// 负数按其补码的低 4 字节编码（与 CPython 的 `(-1).to_bytes(4, "little",
// signed=True)` 相同）。安装包的字段都是非负的，这条只是别让越界值静默变 0。
#include "aipy/pylib.h"
#include "bytes_le.h"

namespace {

aipy::Value packU32Impl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("archive.pack_u32: 需要 (value)");
    return aipy::Value();
  }
  std::string out;
  aipy::archive::appendLittleEndian(
      &out, 4, static_cast<std::uint64_t>(args[0].toInt()));
  return aipy::Value::bytes(std::move(out));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, pack_u32, packU32Impl);
