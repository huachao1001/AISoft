// `setup.delete_on_reboot(path)` —— 重启时删除。
//
// 删不掉的自身（正在运行）用这个登记，而不是让卸载带着错误结束。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value deleteOnRebootImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::deleteFileOnReboot(
      aipy::setup::script::argText(args, count, 0)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, delete_on_reboot, deleteOnRebootImpl);
