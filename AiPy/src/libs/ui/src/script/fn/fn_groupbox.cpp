// `ui.groupbox(title="")` —— 带标题的边框分组。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value groupBoxImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("groupbox");
  if (!view) return aipy::Value();
  if (count >= 1) view->setProperty("title", args[0]);
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, groupbox, groupBoxImpl);
