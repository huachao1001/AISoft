// `os.shellmenu.icon(id, target="files")` —— 读回这一项的图标值。
//
// 返回空串表示这一项没有图标（或这一项不存在）。安装脚本用它判断「图标是
// 不是该补上」：菜单项的文字与命令行都正确、只差图标时，只看那两项的实现
// 会把整项跳过，用户升级之后仍然没有图标。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

namespace {

aipy::Value iconImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(aipy::os_shellmenu::iconOf(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", icon, iconImpl);
