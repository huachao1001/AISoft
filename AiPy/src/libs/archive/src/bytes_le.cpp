// 小端定长整数与 bytes 的互转。
//
// ── 为什么没有「原地写入」 ──
//
// `bytes` 在 CPython 与这里都是**不可变**的（可变的叫 bytearray，本语言
// 没有）。所以「往 bytes 的某处写一个 u32」只能返回一份新的 bytes。想原地
// 改要先换成列表（每个元素是 0..255 的 int），改完再拼回——那是四份循环，
// 而调用方真正做的往往是「拼一个头」或「seek 到尾部写一段」，两件事都不是
// 「逐字节改一大块」。所以这里提供 `appendLittleEndian`，让拼包只有一条路。
#include "bytes_le.h"

namespace aipy {
namespace archive {

bool readLittleEndian(const Value& data, long long offset, int width,
                      std::uint64_t* out) {
  if (out == nullptr || width < 1 || width > 8) return false;
  if (!data.isBytes()) return false;
  if (offset < 0) return false;
  const std::string& raw = data.asString();
  const std::uint64_t start = static_cast<std::uint64_t>(offset);
  if (start + static_cast<std::uint64_t>(width) > raw.size()) return false;
  std::uint64_t value = 0;
  for (int i = 0; i < width; ++i) {
    const auto byte =
        static_cast<std::uint8_t>(raw[static_cast<std::size_t>(start) + i]);
    value |= static_cast<std::uint64_t>(byte) << (i * 8);
  }
  *out = value;
  return true;
}

void appendLittleEndian(std::string* out, int width, std::uint64_t value) {
  if (out == nullptr || width < 1 || width > 8) return;
  // 按位右移取低 width 字节：负数传进来时高位是补码的 1，截断后正是
  // 声明宽度下的正确表示（与 CPython 的 `(-1).to_bytes(4, "little")` 一致）。
  for (int i = 0; i < width; ++i) {
    out->push_back(static_cast<char>((value >> (i * 8)) & 0xFF));
  }
}

}  // namespace archive
}  // namespace aipy
