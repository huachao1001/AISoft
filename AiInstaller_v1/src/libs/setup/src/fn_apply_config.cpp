// `setup.apply_config(dir, host_exe, module, all_users, inline)` —— 让配置模块生效。
//
// 应用的右键菜单、文件关联这类系统集成由配置 dll 提供，按 config_abi.h 的
// 标准 ABI 导出。返回空串表示成功，非空是可读原因。
//
// `inline` 要求模块在安装器进程内完成（见 AISETUP_CONFIG_INLINE）：静默安装
// 必须传 true，否则模块若选择「启动主程序去注册」就会留下一个关不掉的 GUI。
#include "aipy/pylib.h"
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value applyConfigImpl(const aipy::Value* args, int count) {
  using aipy::setup::script::argBool;
  using aipy::setup::script::argText;
  const std::string result = aipy::setup::applyConfig(
      argText(args, count, 0), argText(args, count, 1), argText(args, count, 2),
      argBool(args, count, 3), argBool(args, count, 4));
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, apply_config, applyConfigImpl);
