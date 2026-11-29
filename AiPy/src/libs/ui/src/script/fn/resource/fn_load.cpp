// `ui.load(name)` —— 按名字解析打包进产物的 XML 布局。
//
// 返回根本视图，脚本接着写 `win.set_content(root)`。这就是「XML 编成资源、
// C++ 动态加载」在脚本侧的全部形状：一个函数调用，没有窗体设计器、没有
// 代码生成、也不需要知道资源在 exe 的哪个字节。
//
// 失败时抛出而不是返回 None：找不到布局是**打包配置错**（`assets/` 没放在
// 脚本旁边），而那种错的正确表现形式是当场炸，不是拿到一个空界面然后
// 「窗口能开、里面全白」——后者会让人去查绘制代码。
#include "aipy/pylib.h"
#include "aipy/ui/layout.h"

#include <string>

namespace {

aipy::Value loadImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::raiseException("TypeError", "ui.load 需要 1 个参数（布局名）");
    return aipy::Value();
  }
  const std::string name = args[0].toString();
  aipy::ui::ViewPtr root;
  std::string error;
  if (!aipy::ui::loadResourceLayout(name, &root, &error)) {
    // 用 RuntimeError 而不是 AttributeError/KeyError：这不是访问一个不存在
    // 的对象成员，而是「产物里缺一份数据」。
    aipy::raiseException("RuntimeError", error);
    return aipy::Value();
  }
  return aipy::ui::wrapView(root);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, load, loadImpl);
