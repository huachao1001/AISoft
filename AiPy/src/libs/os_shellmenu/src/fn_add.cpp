// `os.shellmenu.add(id, label, command, target="files", applies_to="", icon="")`
// —— 加一项。
//
// 返回空串表示成功；失败时返回可读原因（脚本可以直接 print 出来）。
//
// 为什么不抛异常：`shellmenu` 是 AiPy 的扩展库，CPython 里没有可对齐的
// 异常类型。返回错误描述让调用方决定「记一条日志继续」还是「当成致命错误」
// ——与 `os.fileassoc` 同一条约定。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value addImpl(const aipy::Value* args, int count) {
  if (count < 3) return aipy::Value("add expects (id, label, command)");
  const std::string target = count >= 4 ? args[3].toString() : "files";
  const std::string appliesTo = count >= 5 ? args[4].toString() : std::string();
  const std::string icon = count >= 6 ? args[5].toString() : std::string();
  return aipy::Value(aipy::os_shellmenu::addEntry(
      args[0].toString(), args[1].toString(), args[2].toString(), target,
      appliesTo, icon));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", add, addImpl);
