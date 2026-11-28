// `isdir` / `isfile` 共用的判定：一次 stat，两种解读。
//
// 放在头里而不是一个共用 `.cpp`：函数的注册必须一文件一个（按需链接的粒度
// 是 `.obj`），而**共用逻辑**没有这个限制——它只要编进各自那个 obj 就行。
//
// 用 `inline` + 具名命名空间，不用匿名命名空间：头里的匿名命名空间会让每个
// 包含它的编译单元各得一份内部链接副本，/W4 下还会报「头文件里定义未使用
// 的静态函数」。
#pragma once

#include "aipy/fsutil.h"

#include <string>

namespace aipy {
namespace os_path {

// 是否存在且类型匹配。`pathExists` 一次拿到「存在」与「是目录」，所以判
// 文件/目录都不必再 stat 一次。
inline bool pathTypeMatches(const Value* args, int count, bool wantDirectory) {
  if (count < 1) return false;
  bool isDirectory = false;
  if (!fsutil::pathExists(args[0].toString(), &isDirectory)) return false;
  return isDirectory == wantDirectory;
}

}  // namespace os_path
}  // namespace aipy
