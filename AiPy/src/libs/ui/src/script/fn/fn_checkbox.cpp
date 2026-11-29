// `ui.checkbox(text="")` —— 勾选框。
//
// 文字作为构造参数，与 `ui.label` / `ui.button` 同形。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value checkboxImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("checkbox");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, checkbox, checkboxImpl);
