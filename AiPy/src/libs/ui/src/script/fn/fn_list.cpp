// `ui.list(items=[...])` —— 一列文本行。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value listImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("list");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("items", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, list, listImpl);
