// `setup.package_manifest()` —— 安装包里清单的原始文本。
//
// 没打包时返回 None：调用方据此区分「这不是安装包」。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"

namespace {

aipy::Value packageManifestImpl(const aipy::Value*, int) {
  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) {
    if (!error.empty()) aipy::diagnose(error);
    return aipy::Value();
  }
  return aipy::Value(package.manifestText());
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_manifest, packageManifestImpl);
