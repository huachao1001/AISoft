// `ui.statusbar()` —— 底部状态栏（容器 + 一条顶部分隔线）。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value statusBarImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("statusbar"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, statusbar, statusBarImpl);
