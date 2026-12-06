// `setup.package_has_payload()` —— 包里有没有待安装的文件。
//
// 卸载副本是「本体 + 清单、载荷为空」的合法包，用这条区分「双击进来的是
// 安装程序还是卸载程序」。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"

namespace {

aipy::Value packageHasPayloadImpl(const aipy::Value*, int) {
  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) return aipy::Value(false);
  return aipy::Value(package.hasPayload());
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_has_payload, packageHasPayloadImpl);
