// `ui.tabview()` —— 顶上一排页签，底下只显示选中的那一页。
//
// 不收回调参数：页是子视图，页签文字取它自己的 `text`，切换回调走
// `on_change`（参数是新下标）。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value tabViewImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("tabview"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, tabview, tabViewImpl);
