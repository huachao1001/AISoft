// `ui.breadcrumb(segments=[...])` —— 面包屑路径。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value breadcrumbImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("breadcrumb");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("segments", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, breadcrumb, breadcrumbImpl);
