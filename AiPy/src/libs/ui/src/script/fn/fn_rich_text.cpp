// `ui.rich_text(text="", language="markdown")` —— 只读、无行号的展示控件。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value richTextImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("code_editor");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("text", args[0]);
  }
  if (count >= 2 && !args[1].isNone()) {
    view->setProperty("language", args[1]);
  } else {
    view->setProperty("language", aipy::Value("markdown"));
  }
  // 富文本展示控件默认只读、无行号；需要编辑可显式改回。
  view->setProperty("read_only", aipy::Value(true));
  view->setProperty("line_numbers", aipy::Value(false));
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, rich_text, richTextImpl);
