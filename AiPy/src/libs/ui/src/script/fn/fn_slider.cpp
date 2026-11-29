// `ui.slider(value=0.0)` —— 滑块。
//
// 与进度条同一种比例：0..1。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value sliderImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("slider");
  if (!view) return aipy::Value();
  if (count >= 1) view->setProperty("value", args[0]);
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, slider, sliderImpl);
