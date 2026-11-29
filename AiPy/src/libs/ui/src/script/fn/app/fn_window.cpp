// `ui.window(title="AiPy")` —— 一个原生窗口。
//
// 只造对象，不建窗口：尺寸、事件、内容都要先配好，`win.show()` 才真的创建。
// 这样 `win.width = 800` 的作用是「初始宽度」，与「改一个已经存在的窗口」
// 不会混淆。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value windowImpl(const aipy::Value* args, int count) {
  std::shared_ptr<aipy::ui::Window> window = aipy::ui::createWindow();
  if (!window) return aipy::Value();
  if (count >= 1) window->title = args[0].toString();
  return aipy::ui::wrapWindow(window);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, window, windowImpl);
