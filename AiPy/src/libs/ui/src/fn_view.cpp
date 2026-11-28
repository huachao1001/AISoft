// `ui.view()` —— 一个空的叠放容器（Frame）。
//
// 一个函数一个编译单元：按需链接的粒度是 `.obj`，同处一个 obj 就一起被抽。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value viewImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("view"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, view, viewImpl);
