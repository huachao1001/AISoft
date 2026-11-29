// `ui.progress(value=0.0)` —— 进度条。
//
// `value` 是 0..1 而不是 0..100：整个库只有这一种「比例」写法（滑块也用
// 0..1），脚本不必记「这个控件要乘一百」。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value progressImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("progress");
  if (!view) return aipy::Value();
  if (count >= 1) {
    view->setProperty("value", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, progress, progressImpl);
