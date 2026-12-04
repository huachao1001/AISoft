// `setup.unregister_uninstall(display)` —— 撤销卸载项（两个根键都清）。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value unregisterUninstallImpl(const aipy::Value* args, int count) {
  aipy::setup::unregisterUninstallEntry(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argBool(args, count, 1));
  return aipy::Value();
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, unregister_uninstall, unregisterUninstallImpl);
