// `setup.register_uninstall(display, version, publisher, dir, command, args, all_users)`
// —— 登记卸载项。返回空串表示成功。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value registerUninstallImpl(const aipy::Value* args, int count) {
  using aipy::setup::script::argText;
  const std::string result = aipy::setup::registerUninstallEntry(
      argText(args, count, 0), argText(args, count, 1), argText(args, count, 2),
      argText(args, count, 3), argText(args, count, 4), argText(args, count, 5),
      aipy::setup::script::argBool(args, count, 6));
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, register_uninstall, registerUninstallImpl);
