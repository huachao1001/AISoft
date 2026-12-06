// `setup.launch(exe, args, work_dir)` —— 拉起就走，不等待。
//
// 装完「立即打开」用它：安装器随后退出，被启动的程序得自己活着。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value launchImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::launchDetached(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argText(args, count, 1),
      aipy::setup::script::argText(args, count, 2)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, launch, launchImpl);
