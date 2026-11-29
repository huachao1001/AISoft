// `ui.radio_group()` —— 一组里同时只有一个选中。
//
// 容器而不是「一堆按钮 + 同步代码」：见 RadioGroup 的类注释。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value radioGroupImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("radio_group"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, radio_group, radioGroupImpl);
