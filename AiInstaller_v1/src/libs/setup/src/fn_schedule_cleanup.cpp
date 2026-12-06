// `setup.schedule_cleanup(install_dir, created_dirs)` —— 安排卸载收尾。
//
// 进程删不掉正在运行的自己：写一个 .cmd 交给 cmd.exe，在本进程退出后删掉
// uninstall.exe，再按 created_dirs 由内到外收回空目录。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value scheduleCleanupImpl(const aipy::Value* args, int count) {
  const std::string installDir = aipy::setup::script::argText(args, count, 0);
  std::vector<std::string> createdDirs;
  if (count >= 2 && args[1].isSequence()) {
    for (const aipy::Value& item : args[1].asList()) {
      createdDirs.push_back(item.toString());
    }
  }
  return aipy::Value(aipy::setup::scheduleSelfCleanup(installDir, createdDirs));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, schedule_cleanup, scheduleCleanupImpl);
