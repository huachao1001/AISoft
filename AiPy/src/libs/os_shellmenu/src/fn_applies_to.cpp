// `os.shellmenu.applies_to(id, target="files")` —— 读回这一项的 AppliesTo。
//
// 返回空串表示「总是显示」（没有条件）。为什么需要读回：菜单是否按文件
// 类型分组是脚本层的决定，而注册表里写成什么样只有读回来才能验。只验
// 「装了 6 项」时，一个漏掉 `AppliesTo` 的实现照样全绿，而用户看到的是
// 「所有文件上都挂着解压项」。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value appliesToImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(
      aipy::os_shellmenu::appliesToOf(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", applies_to,
                          appliesToImpl);
