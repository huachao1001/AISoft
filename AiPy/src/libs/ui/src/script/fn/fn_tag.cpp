// `ui.tag(text="")` —— 胶囊标签。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value tagImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("tag");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, tag, tagImpl);
