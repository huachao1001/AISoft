// `archive.get_u32(data, offset)` / `get_u64` —— 从 bytes 按小端读一个整数。
//
// ── 为什么放在库里而不是脚本里 ──
//
// 安装包的 Trailer、AiPy 尾部索引、PE 头全是小端定长整数。脚本里手写
// 「取 4 个字节、按位拼」要逐字节取下标：`data[i]` 在 bytes 上返回 int，
// 写法对了但**极容易把宽度与符号搞混**，而这类错误只在某个文件恰好有高位
// 字节时出现。一次函数调用换掉整类 bug。
//
// 越界返回 None（不返回 0：0 是一个合法值，混起来分不清「读到 0」与
// 「越界」）。共用实现在 `bytes_le.h`，与 `set_u32` / `set_u64` 同一份。
#include "aipy/pylib.h"
#include "bytes_le.h"

namespace {

aipy::Value getU32Impl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("archive.get_u32: 需要 (bytes, offset)");
    return aipy::Value();
  }
  std::uint64_t value = 0;
  if (!aipy::archive::readLittleEndian(args[0], args[1].toInt(), 4, &value)) {
    aipy::diagnose("archive.get_u32: 越界或参数类型不对");
    return aipy::Value();
  }
  return aipy::Value(static_cast<long long>(value));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, get_u32, getU32Impl);
