// `ui.buttonbar()` —— 横向排一组按钮。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value buttonBarImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("buttonbar"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, buttonbar, buttonBarImpl);
