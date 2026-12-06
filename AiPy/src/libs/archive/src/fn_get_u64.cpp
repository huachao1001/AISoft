// `archive.get_u64(data, offset)` —— 从 bytes 按小端读一个 64 位整数。
//
// ── 为什么 u32 与 u64 各占一个编译单元 ──
//
// 抽取粒度是 `.obj`。安装包的 Trailer 里两者都有，但「只读一个文件大小」
// 这类脚本可能只需要 u32；拆开之后它不会连带 u64 那份。两个函数的实现共用
// `bytes_le.h` 里那一份循环，所以拆文件不会出现「两份实现漂移」。
#include "aipy/pylib.h"
#include "bytes_le.h"

namespace {

aipy::Value getU64Impl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("archive.get_u64: 需要 (bytes, offset)");
    return aipy::Value();
  }
  std::uint64_t value = 0;
  if (!aipy::archive::readLittleEndian(args[0], args[1].toInt(), 8, &value)) {
    aipy::diagnose("archive.get_u64: 越界或参数类型不对");
    return aipy::Value();
  }
  // 返回值是 long long：64 位整数里最高位为 1 时它会变成负数，与 CPython
  // 的 `int.from_bytes(..., signed=False)` 不同。安装包里用到的偏移与长度
  // 都远小于 2^63，这条差异不影响实际语义，但不要拿它读无符号大数。
  return aipy::Value(static_cast<long long>(value));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, get_u64, getU64Impl);
