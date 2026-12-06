// `setup.missing_directories(dir)` —— 目标路径上哪几级目录现在还不存在。
//
// 安装时记下，写进卸载项的 InstallCreatedDirs；卸载按记录由内到外收回父目录。
// 绝不按目录名猜系统目录：每一级都是安装器实际创建的。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value missingDirectoriesImpl(const aipy::Value* args, int count) {
  const std::string dir = aipy::setup::script::argText(args, count, 0);
  aipy::Value::List items;
  if (!dir.empty()) {
    for (const std::string& item : aipy::setup::missingDirectories(dir)) {
      items.push_back(aipy::Value(item));
    }
  }
  return aipy::Value::list(std::move(items));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, missing_directories, missingDirectoriesImpl);
