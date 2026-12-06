// `setup.remove_empty_dir(dir)` —— 删一个空目录；非空返回 False。
//
// 卸载按清单删完文件后，由内到外收回目录。判据是「真的空了」：用户自己
// 放进去的文件必须留着，所以这里只调 RemoveDirectoryW，不做递归删除。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value removeEmptyDirImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::removeEmptyDirectory(
      aipy::setup::script::argText(args, count, 0)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, remove_empty_dir, removeEmptyDirImpl);
