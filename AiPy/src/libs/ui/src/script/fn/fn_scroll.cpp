// `ui.scroll(items=...)` —— 通用可滚动容器。子视图按自己的 x/y 摆放，
// 内容超出视口时出现滚动条。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value scrollImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("scroll"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, scroll, scrollImpl);
