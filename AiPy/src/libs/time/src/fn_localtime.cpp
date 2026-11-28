// `time.localtime()` —— 当前本地时间，返回列表。
//
// 与 Python 同义，但**返回列表而不是 struct_time**：AiPy 没有属性访问，
// 所以给的是 `[年, 月, 日, 时, 分, 秒, 星期]`，下标 0..6 依次对应。
//
// 星期用 0=周一 … 6=周日，与 `tm_wday` 一致（Python 的 `tm_wday` 也是这个
// 口径；`strftime` 的 `%w` 才是 0=周日，两者不同，这里保留 C 的口径）。
//
// 与 `strftime` 分开成两个编译单元：共用一个 `.obj` 时，只调其中一个会把
// 另一个也拉进产物（实测两处都是这样）。理由见 fn_isdir.cpp 头部。
#include "aipy/pylib.h"

#include "clock_helper.h"

namespace {

aipy::Value localtimeImpl(const aipy::Value*, int) {
  std::tm parts;
  if (!aipy::time_lib::nowLocal(&parts)) return aipy::Value();
  aipy::Value::List items;
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_year + 1900)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_mon + 1)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_mday)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_hour)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_min)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_sec)));
  items.push_back(aipy::Value(static_cast<long long>(parts.tm_wday)));
  return aipy::Value::list(std::move(items));
}

}  // namespace

AIPY_PYLIB_FUNCTION(time, localtime, localtimeImpl);
