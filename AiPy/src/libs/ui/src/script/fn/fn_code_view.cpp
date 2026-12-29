// ui.code_view(text, language="plaintext", mode="editor", after="")
// mode 为 git 时首参是工作区路径；diff 时首参和 after 为要对比的两份文本。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value codeViewImpl(const aipy::Value* args, int count) {
  const std::string mode = count > 2 ? args[2].toString() : "editor";
  const bool diff = mode == "git" || mode == "diff";
  auto view = aipy::ui::createView(diff ? "diff_view" : "code_view");
  if (!diff && !view->setProperty("mode", aipy::Value(mode))) return aipy::Value();
  if (count > 0 && !args[0].isNone()) {
    view->setProperty(mode == "git" ? "git_path" : diff ? "before" : "text", args[0]);
  }
  if (mode == "diff" && count > 3) view->setProperty("after", args[3]);
  if (count > 1 && !args[1].isNone()) {
    view->setProperty("language", args[1]);
  } else if (mode == "editor") {
    view->setProperty("language", aipy::Value("plaintext"));
  }
  return aipy::ui::wrapView(view);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, code_view, codeViewImpl);
