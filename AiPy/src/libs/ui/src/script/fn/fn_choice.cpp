// `ui.choice(title="")` —— 大图标选择卡（安装器的「修复 / 卸载」那种）。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value choiceImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("choice");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, choice, choiceImpl);
