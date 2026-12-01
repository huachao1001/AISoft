// `os.shellmenu.remove(id, target="files")` —— 删一项（幂等）。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value removeImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("remove expects (id)");
  const std::string target = count >= 2 ? args[1].toString() : "files";
  return aipy::Value(
      aipy::os_shellmenu::removeEntry(args[0].toString(), target));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", remove, removeImpl);
