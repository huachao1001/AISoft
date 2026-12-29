// `ui.diff_view(before, after, language)` —— 修改前/修改后并排对比。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value diffViewImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("diff_view");
  if (!view) return aipy::Value();
  // 单个路径直接比较 HEAD 和工作区；无法读取时仍可查询 git_error。
  if (count == 1 && !args[0].isNone()) {
    view->setProperty("git_path", args[0]);
    return aipy::ui::wrapView(view);
  }
  if (count) {
    std::static_pointer_cast<aipy::ui::DiffView>(view)->setTexts(
        !args[0].isNone() ? args[0].toString() : "",
        count >= 2 && !args[1].isNone() ? args[1].toString() : "");
  }
  if (count >= 3 && !args[2].isNone()) {
    view->setProperty("language", args[2]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, diff_view, diffViewImpl);
