// `ui.group()` —— 按主轴顺序排子视图的容器（LinearLayout）。
//
// 它与 `ui.view()` 的差别只有 `layoutChildren`：view 是 Frame（子视图叠在各自
// 位置），group 是 Linear（自动排队）。方向由 `orientation` 属性决定。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value groupImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("group"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, group, groupImpl);
