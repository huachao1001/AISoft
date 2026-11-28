// `os.path.isfile(path)` —— 是否普通文件。
//
// 与 `isdir` 分开成两个编译单元，理由见 fn_isdir.cpp 头部。
#include "aipy/pylib.h"

#include "stat_helper.h"

namespace {

aipy::Value isfileImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::os_path::pathTypeMatches(args, count, false));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", isfile, isfileImpl);
