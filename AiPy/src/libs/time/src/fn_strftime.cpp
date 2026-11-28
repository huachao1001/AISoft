// `time.strftime(format)` —— 按格式串输出当前本地时间。
//
// 与 `localtime` 分开成两个编译单元，理由见 fn_localtime.cpp 头部。
#include "aipy/pylib.h"

#include "clock_helper.h"

#include <ctime>
#include <string>

namespace {

aipy::Value strftimeImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string format = args[0].toString();
  std::tm parts;
  if (!aipy::time_lib::nowLocal(&parts)) return aipy::Value(std::string());

  // 缓冲区先给 256：常见的格式串远小于它。不够时扩容重试，而不是截断——
  // 被截断的时间字符串看起来完全正常，那种错最难发现。
  std::size_t size = 256;
  for (;;) {
    std::string buffer(size, '\0');
    const std::size_t written =
        std::strftime(&buffer[0], size, format.c_str(), &parts);
    if (written > 0) {
      buffer.resize(written);
      return aipy::Value(buffer);
    }
    if (size > 64 * 1024) return aipy::Value(std::string());  // 格式串有毛病
    size *= 4;
  }
}

}  // namespace

AIPY_PYLIB_FUNCTION(time, strftime, strftimeImpl);
