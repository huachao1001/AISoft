// `setup.package_files()` —— 安装包里待落盘的文件（相对路径，按清单顺序）。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"

namespace {

aipy::Value packageFilesImpl(const aipy::Value*, int) {
  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) return aipy::Value();

  aipy::Value::List items;
  for (const aipy::setup::pkg::File& file : package.files()) {
    if (!file.install) continue;
    items.push_back(aipy::Value(file.path));
  }
  return aipy::Value::list(std::move(items));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_files, packageFilesImpl);
