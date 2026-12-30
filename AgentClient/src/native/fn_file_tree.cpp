#include "aipy/pylib.h"
#include "file_tree_view.h"

namespace {

aipy::Value fileTreeImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(std::make_shared<agentclient::FileTreeView>());
}

aipy::Value setTreeStatusesImpl(const aipy::Value* args, int count) {
  if (count != 2) return false;
  auto view = std::dynamic_pointer_cast<agentclient::FileTreeView>(
      aipy::ui::unwrapView(args[0]));
  if (!view) return false;
  view->setStatuses(args[1]);
  return true;
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, file_tree, fileTreeImpl);
AIPY_PYLIB_FUNCTION(agentui, set_tree_statuses, setTreeStatusesImpl);
