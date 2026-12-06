// `setup.replace_on_reboot(staged, target)` —— 重启时用 staged 替换 target。
//
// 覆盖正在运行的 exe 会失败；写一份 `.new` 并登记重启替换，比让整个安装
// 失败好。本次安装不算失败，下次开机文件就是新的。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value replaceOnRebootImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::replaceFileOnReboot(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argText(args, count, 1)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, replace_on_reboot, replaceOnRebootImpl);
