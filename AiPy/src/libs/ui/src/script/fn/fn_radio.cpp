// `ui.radio(text="")` —— 单选钮。
//
// 单独一个工厂而不是让脚本写 `ui.checkbox(radio=True)`：XML 里两者是不同
// 标签，脚本侧跟着一致才不会出现「同一个控件两种造法」。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value radioImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("radio");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  if (auto* option = dynamic_cast<aipy::ui::OptionView*>(view.get())) {
    option->radio = true;
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, radio, radioImpl);
