// `os.shellmenu.has(id, target="files")` —— 这一项装没装。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value hasImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(
      aipy::os_shellmenu::hasEntry(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", has, hasImpl);
