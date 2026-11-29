// `ui.combo(items=[...])` —— 下拉框。
//
// 条目作为构造参数：一个下拉框造出来就该有可选项，否则它只是「一个空框」。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value comboImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("combo");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("items", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, combo, comboImpl);
