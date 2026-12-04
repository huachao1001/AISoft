// 脚本侧的公共小工具：取参数、包列表、读 manifest 段。
//
// 只被 fn_*.cpp 用，不进公共头：脚本作者不该看到 C++ 侧的取参约定。
#pragma once

#include "aipy/setup/setup.h"
#include "aipy/value.h"

#include <string>
#include <vector>

namespace aipy {
namespace setup {
namespace script {

// 参数按位置取。越界返回空串，由调用方自己判空——本语言没有默认参数，
// 库里统一用「缺参返回可预期值」表达失败。
inline std::string argText(const aipy::Value* args, int count, int index) {
  return index < count ? args[index].toString() : std::string();
}
inline bool argBool(const aipy::Value* args, int count, int index) {
  return index < count ? args[index].toBool() : false;
}
inline long long argInt(const aipy::Value* args, int count, int index) {
  return index < count ? args[index].toInt() : 0;
}

// 字符串列表 → Value 列表。
inline aipy::Value makeList(const std::vector<std::string>& items) {
  aipy::Value::List values;
  values.reserve(items.size());
  for (const std::string& item : items) values.push_back(aipy::Value(item));
  return aipy::Value::list(std::move(values));
}

// manifest 段里读一个键。清单是 `[section]` + `key=value` 的 INI 文本。
// 找不到返回 fallback。比较时键名大小写不敏感（清单来自打包器，格式固定）。
std::string manifestValue(const std::string& text, const std::string& section,
                          const std::string& key, const std::string& fallback);

}  // namespace script
}  // namespace setup
}  // namespace aipy
