// `ui.grid(items=[...], columns=3)` —— 网格视图。
//
// 与 `ui.list` 是同一条路：`createView("grid")` 造出 `GridView`，其余交给
// `setProperty`。两者唯一的差别在 `columns`——网格就是「一排装几项」的列表，
// 所以这里不需要任何回收或布局代码。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value gridImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("grid");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("items", args[0]);
  }
  // 第二个参数是列数（可省，默认 3）。放在这里而不是让脚本再赋一次
  // `columns`：网格最常见的写法就是「这三列」与「数据是什么」一起给。
  if (count >= 2) {
    view->setProperty("columns", args[1]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, grid, gridImpl);
