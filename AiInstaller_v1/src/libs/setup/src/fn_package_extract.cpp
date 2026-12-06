// `setup.package_extract(path, target)` —— 把包内文件解到目标路径。
//
// 父目录自动创建（清单允许子目录，如 config/ 下放 dll）。返回空串表示成功，
// 失败原因同时走诊断通道。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"
#include "script_util.h"

namespace {

aipy::Value packageExtractImpl(const aipy::Value* args, int count) {
  const std::string relative = aipy::setup::script::argText(args, count, 0);
  const std::string target = aipy::setup::script::argText(args, count, 1);
  if (relative.empty() || target.empty()) return aipy::Value(std::string("路径为空"));

  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) {
    const std::string reason = error.empty() ? "这个程序没有携带任何安装内容" : error;
    aipy::diagnose(reason);
    return aipy::Value(reason);
  }
  const aipy::setup::pkg::File* file = package.find(relative);
  if (file == nullptr) {
    const std::string reason = "安装包里没有文件：" + relative;
    aipy::diagnose(reason);
    return aipy::Value(reason);
  }
  const std::string result = package.extractFile(*file, target);
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_extract, packageExtractImpl);
