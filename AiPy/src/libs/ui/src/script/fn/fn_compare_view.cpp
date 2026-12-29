// `ui.compare_view` 是 `ui.diff_view` 的别名。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value compareViewImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("diff_view");
  if (!view) return aipy::Value();
  if (count) {
    std::static_pointer_cast<aipy::ui::DiffView>(view)->setTexts(
        !args[0].isNone() ? args[0].toString() : "",
        count >= 2 && !args[1].isNone() ? args[1].toString() : "");
  }
  if (count >= 3 && !args[2].isNone()) {
    view->setProperty("language", args[2]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, compare_view, compareViewImpl);
