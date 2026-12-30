#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value audioPlayerImpl(const aipy::Value* args, int count) {
  auto view = aipy::ui::createView("audio_player");
  if (!view) return aipy::Value();
  if (count > 0 && !args[0].isNone()) view->setProperty("source", args[0]);
  if (count > 1 && !args[1].isNone()) view->setProperty("title", args[1]);
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, audio_player, audioPlayerImpl);
