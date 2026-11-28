// `ui.button(text="")` —— 按钮。
//
// 文字作为构造参数：`ui.button("确定")` 是绝大多数调用点的形状。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value buttonImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("button");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, button, buttonImpl);
