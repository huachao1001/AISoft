// `os.path.isdir(path)` —— 是否目录。
//
// 对齐 CPython：路径不存在、或类型不匹配，都返回 False（不报错）。
//
// ── 为什么不与 isfile 共用一个 .cpp ──
//
// 两者确实只差一个 bool，共用一个文件看起来更「不容易不一致」。但静态库的
// 抽取粒度是 `.obj`：`/INCLUDE:aipy_os_path_fn_isdir` 会把同一个 obj 里
// `isfile` 的实现一起拉进产物。实测就是这样——只调 `isdir` 的产物注册节里
// 有两个函数。
//
// 「两个函数加起来不到 200 字节」不是理由：这是**约定**，不是体积优化。一旦
// 允许「小函数可以合并」，判断标准就变主观，而退化不会报错——只有读注册节
// 才看得出来。共用的部分抽到 stat_helper.h，两个 fn_*.cpp 各自只留一个函数。
#include "aipy/pylib.h"

#include "stat_helper.h"

namespace {

aipy::Value isdirImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::os_path::pathTypeMatches(args, count, true));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", isdir, isdirImpl);
