// `ui.compare_view` 是 `ui.diff_view` 的别名。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value compareViewImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("diff_view");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("before", args[0]);
  }
  if (count >= 2 && !args[1].isNone()) {
    view->setProperty("after", args[1]);
  }
  if (count >= 3 && !args[2].isNone()) {
    view->setProperty("language", args[2]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, compare_view, compareViewImpl);
