// `time.localtime()` 与 `time.strftime()` 共用的「取当前本地时间」。
//
// 放头里而不是共用的 `.cpp`：注册必须一文件一个（按需链接的粒度是 `.obj`），
// 共用逻辑没有这个限制。
#pragma once

#include <ctime>

namespace aipy {
namespace time_lib {

// 取当前本地时间。失败返回 false（几乎只会在极端时钟错误时发生）。
inline bool nowLocal(std::tm* out) {
  const std::time_t stamp = std::time(nullptr);
#if defined(_WIN32)
  // localtime_s 的参数顺序与 POSIX 的 localtime_r 相反，这是 Windows CRT
  // 的历史遗留；用错会静默写坏内存。
  return localtime_s(out, &stamp) == 0;
#else
  return localtime_r(&stamp, out) != nullptr;
#endif
}

}  // namespace time_lib
}  // namespace aipy
