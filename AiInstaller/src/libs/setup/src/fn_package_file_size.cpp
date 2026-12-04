// `setup.package_file_size(path)` —— 包内文件解压后的字节数；不在包里返回 -1。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"
#include "script_util.h"

namespace {

aipy::Value packageFileSizeImpl(const aipy::Value* args, int count) {
  const std::string relative = aipy::setup::script::argText(args, count, 0);
  if (relative.empty()) return aipy::Value(-1LL);

  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) return aipy::Value(-1LL);
  const aipy::setup::pkg::File* file = package.find(relative);
  if (file == nullptr) return aipy::Value(-1LL);
  return aipy::Value(static_cast<long long>(file->size));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_file_size, packageFileSizeImpl);
