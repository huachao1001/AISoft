// `setup.exit_process(code, message)` —— 写诊断并以指定退出码结束进程。
//
// 静默安装/卸载失败时用它：无人值守部署等不到人点消息框，而进程活着就永远
// 不超时，调用方只能靠退出码判断成败。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value exitProcessImpl(const aipy::Value* args, int count) {
  const int code =
      static_cast<int>(aipy::setup::script::argInt(args, count, 0));
  aipy::setup::exitProcess(code, aipy::setup::script::argText(args, count, 1));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, exit_process, exitProcessImpl);
