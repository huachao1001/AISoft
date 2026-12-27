// `ui.code_editor(text="", language="plaintext")` —— 多语言代码编辑器。
// `ui.rich_text` 是同义词：XML 里 `<RichText>` 与 `<CodeEditor>` 也互换。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value codeEditorImpl(const aipy::Value* args, int count) {
  aipy::ui::ViewPtr view = aipy::ui::createView("code_editor");
  if (!view) return aipy::Value();
  if (count >= 1 && !args[0].isNone()) {
    view->setProperty("text", args[0]);
  }
  if (count >= 2 && !args[1].isNone()) {
    view->setProperty("language", args[1]);
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, code_editor, codeEditorImpl);
AIPY_PYLIB_FUNCTION(ui, rich_text, codeEditorImpl);
