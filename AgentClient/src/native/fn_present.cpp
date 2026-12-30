#include "aipy/pylib.h"
#include "chat_preview.h"

namespace {

aipy::Value presentImpl(const aipy::Value* args, int count) {
  if (count != 5 || (!args[1].isNone() && !args[1].isList()) ||
      !args[2].isDict() || !args[3].isDict()) return false;
  auto view = std::dynamic_pointer_cast<agentclient::ChatPreview>(aipy::ui::unwrapView(args[0]));
  if (!view) return false;
  view->present(args[1], args[2], args[3], args[4]);
  return true;
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, present, presentImpl);
