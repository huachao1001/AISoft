// `setup.run(exe, args, work_dir)` —— 等命令返回，给出退出码。
//
// 裸文件名按 PATH 解析：CreateProcessW 的 lpApplicationName 不查 PATH。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value runImpl(const aipy::Value* args, int count) {
  const int code = aipy::setup::runAndWait(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argText(args, count, 1),
      aipy::setup::script::argText(args, count, 2));
  return aipy::Value(static_cast<long long>(code));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, run, runImpl);
