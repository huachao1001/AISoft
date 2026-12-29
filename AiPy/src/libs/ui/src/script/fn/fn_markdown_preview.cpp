// `ui.markdown_preview(text="")` —— 只读 Markdown 富文本预览控件。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value markdownPreviewImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("markdown_preview");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("text", args[0]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, markdown_preview, markdownPreviewImpl);
