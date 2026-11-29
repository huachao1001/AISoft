// `ui.tree(items=[...])` —— 缩进表示层级的树，可展开 / 折叠。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value treeImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("tree");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("items", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, tree, treeImpl);
