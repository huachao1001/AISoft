// `ui.image()` —— 把位图 / 矢量图标等比画进自己。
//
// 图片内容走 `icon` 属性（`img.icon = ui.icon("logo.png")`）：与按钮、标签
// 同一个属性名，因为对使用者来说那都是「一个可以画出来的东西」。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value imageImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("image"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, image, imageImpl);
