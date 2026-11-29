// `ui.input(text="")` —— 单行输入框。
//
// 初始文字同样走构造参数：预填一个默认值（"hello"）是最常见的用法。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value inputImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("input");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  // 预填了文字时光标放在末尾，否则接下来打字会插到最前面。
  if (auto* field = dynamic_cast<aipy::ui::Input*>(view.get()))
    field->setCaretToEnd();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, input, inputImpl);
