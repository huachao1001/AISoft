// `os.shellmenu.command(id, target="files")` —— 读回这一项的命令行模板。
//
// 返回空串表示这一项不存在。它的用途是「只重写真的变了的那几项」：
// `has` 只回答键在不在，而 exe 挪了位置之后键还在、命令行里的路径却过期了。
// 有了命令行就能比对，启动时不必全量重写几十次注册表。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value commandImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(
      aipy::os_shellmenu::commandOf(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", command, commandImpl);
