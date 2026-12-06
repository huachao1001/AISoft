// `setup.remove_config(dir, host_exe, module, all_users)` —— 撤销配置模块。
//
// 加载不到模块时不算失败（文件常被别的进程占用），但原因会返回给调用方。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value removeConfigImpl(const aipy::Value* args, int count) {
  using aipy::setup::script::argBool;
  using aipy::setup::script::argText;
  const std::string result = aipy::setup::removeConfig(
      argText(args, count, 0), argText(args, count, 1), argText(args, count, 2),
      argBool(args, count, 3));
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, remove_config, removeConfigImpl);
