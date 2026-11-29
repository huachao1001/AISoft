// `ui.divider()` —— 一条 1px 分隔线。
//
// 方向跟着 `orientation` 走：横向的占满宽度，竖向的占满高度。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value dividerImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("divider"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, divider, dividerImpl);
