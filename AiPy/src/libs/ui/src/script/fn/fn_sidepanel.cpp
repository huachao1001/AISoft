// `ui.sidepanel()` —— 可折叠侧栏。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value sidePanelImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("sidepanel"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, sidepanel, sidePanelImpl);
