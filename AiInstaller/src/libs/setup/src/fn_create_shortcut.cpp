// `setup.create_shortcut(dir, exe, display, all_users)` —— 建开始菜单快捷方式。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value createShortcutImpl(const aipy::Value* args, int count) {
  const std::string result = aipy::setup::createShortcut(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argText(args, count, 1),
      aipy::setup::script::argText(args, count, 2),
      aipy::setup::script::argBool(args, count, 3));
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, create_shortcut, createShortcutImpl);
