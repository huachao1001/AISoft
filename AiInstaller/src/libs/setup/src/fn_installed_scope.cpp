// `setup.installed_scope(display, dir, fallback_all_users)` —— 当初装的范围。
//
// 范围以卸载项登记的根键为准，不靠「当前是否提权」猜：卸载器的清单带
// requireAdministrator，它几乎总是提权状态，靠这个推断会永远清错根键。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value installedScopeImpl(const aipy::Value* args, int count) {
  const bool allUsers = aipy::setup::readInstalledScope(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argText(args, count, 1),
      aipy::setup::script::argBool(args, count, 2));
  return aipy::Value(allUsers);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, installed_scope, installedScopeImpl);
