// `ui.password_box(text="")` —— 密码输入框（内容显示为圆点）。
//
// 单独一个工厂而不是 `ui.input(password=True)`：密码框在表单里总是一个
// 独立的字段，脚本写 `ui.password_box()` 比先造再设属性短，也更清楚。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value passwordBoxImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("input");
  if (!view) return aipy::Value();
  auto* field = dynamic_cast<aipy::ui::Input*>(view.get());
  if (field != nullptr) field->password = true;
  if (count >= 1) {
    view->text = args[0].toString();
    if (field != nullptr) field->setCaretToEnd();
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, password_box, passwordBoxImpl);
