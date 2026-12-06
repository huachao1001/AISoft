// 小端定长整数与 bytes 的互转。
//
// ── 为什么是一个头而不是几个 fn_*.cpp 各写一遍 ──
//
// 安装包要读的整数有 u32 与 u64 两种、要写的也有两种，方向与宽度组合起来
// 是四份几乎相同的循环。抄四份的代价不是几十行，而是「改一处漏一处」：
// 越界判断写错时症状是「读到别的字段」，而四个函数看起来都对。
//
// ── 为什么没有「原地写入」 ──
//
// `bytes` 在 CPython 与这里都是**不可变**的（可变的叫 bytearray，本语言
// 没有）。所以「往 bytes 的某处写一个 u32」只能拼一份新的 bytes。拼包恰好
// 就是「按顺序 append 若干个整数」，所以这里提供的是 `appendLittleEndian`。
#pragma once

#include "aipy/value.h"

#include <cstdint>
#include <string>

namespace aipy {
namespace archive {

// 从 data 的 offset 处按小端读 width(1..8) 字节。
// 非 bytes、offset 为负、越界都返回 false。
bool readLittleEndian(const Value& data, long long offset, int width,
                      std::uint64_t* out);

// 把 value 的低 width(1..8) 字节按小端追加到 out 末尾（拼包用）。
void appendLittleEndian(std::string* out, int width, std::uint64_t value);

}  // namespace archive
}  // namespace aipy
