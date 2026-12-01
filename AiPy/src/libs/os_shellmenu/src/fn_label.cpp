// `os.shellmenu.label(id, target="files")` —— 读回菜单文字。
//
// 返回空串表示这一项不存在。判据是「装上之后能读回自己写的那句话」——
// 只验 `has` 的话，一个把 label 写成空串的实现也能通过（键存在就行）。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value labelImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(
      aipy::os_shellmenu::labelOf(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", label, labelImpl);
