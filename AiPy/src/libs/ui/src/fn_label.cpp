// `ui.label(text="")` —— 纯文本。
//
// 文字作为构造参数：99% 的标签一造出来就有文字，省掉一次 `v.text = ...`。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value labelImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("label");
  if (!view) return aipy::Value();
  if (count >= 1) view->text = args[0].toString();
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, label, labelImpl);
