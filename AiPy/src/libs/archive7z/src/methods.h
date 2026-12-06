// archive7z 的脚本层接口（内部）。
//
// ── 为什么方法表放在这里而不是每个 fn_*.cpp 里 ──
//
// 脚本看到三种句柄：打开的包、解压会话、压缩会话。每种各有一张方法表，
// 而「这个句柄上能调哪些方法」是**这个库的契约**——它应当在一处能一眼
// 读完，而不是散在 33 个文件里。
#pragma once

#include "aipy/value.h"

namespace aipy {
namespace archive7z {

// 已打开的压缩包：`count()` / `entry(i)` / `extract(...)` / `close()`；
// 另有 `format_name` / `single_top_dir` 两个只读属性。
const MethodTable* archiveMethods();

// 一次解压会话：`step()` / `cancel()` / `set_overwrite(p)` / `skipped()` /
// `wrong_password()` / `end()`。
const MethodTable* extractMethods();

// 一次压缩会话：`step()` / `cancel()` / `set_level(n)` / `set_solid(b)` /
// `set_format(name)` / `set_volume(bytes)` / `end()`。
const MethodTable* compressMethods();

}  // namespace archive7z
}  // namespace aipy
