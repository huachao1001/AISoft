// `setup.show_message(title, message, error)` —— 一个系统消息框。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value showMessageImpl(const aipy::Value* args, int count) {
  aipy::setup::showMessage(aipy::setup::script::argText(args, count, 0),
                           aipy::setup::script::argText(args, count, 1),
                           aipy::setup::script::argBool(args, count, 2));
  return aipy::Value();
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, show_message, showMessageImpl);
