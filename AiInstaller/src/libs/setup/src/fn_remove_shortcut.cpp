// `setup.remove_shortcut(display, all_users)` —— 删开始菜单快捷方式。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value removeShortcutImpl(const aipy::Value* args, int count) {
  aipy::setup::removeShortcut(aipy::setup::script::argText(args, count, 0),
                              aipy::setup::script::argBool(args, count, 1));
  return aipy::Value();
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, remove_shortcut, removeShortcutImpl);
