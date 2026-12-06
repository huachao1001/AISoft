// `setup.relaunch_elevated(extra_args)` —— 以管理员身份重启自己。
//
// 返回 true 表示已拉起新进程，调用方应当立即退出：新进程带 extra_args
// 直接继续，用户只需在 UAC 上点一次「是」。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value relaunchElevatedImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::relaunchElevated(
      aipy::setup::script::argText(args, count, 0)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, relaunch_elevated, relaunchElevatedImpl);
