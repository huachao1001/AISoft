// `setup.default_install_dir(subdir)` —— 按策略挑盘并拼成默认安装目录。
//
// 子目录来自清单（不含盘符）：装到哪个盘是本机事实，写进清单换台机器就失效。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value defaultInstallDirImpl(const aipy::Value* args, int count) {
  return aipy::Value(aipy::setup::defaultInstallDir(
      aipy::setup::script::argText(args, count, 0)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, default_install_dir, defaultInstallDirImpl);
