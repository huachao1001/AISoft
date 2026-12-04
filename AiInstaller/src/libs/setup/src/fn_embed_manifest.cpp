// `setup.embed_manifest(exe_path, manifest)` —— 把清单写进卸载程序末尾。
//
// 载荷为空：卸载程序是一个「本体 + 清单」的合法安装包，`package_manifest()`
// 读到的就是当初装了什么。返回空串表示成功。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"
#include "script_util.h"

namespace {

aipy::Value embedManifestImpl(const aipy::Value* args, int count) {
  const std::string exe = aipy::setup::script::argText(args, count, 0);
  const std::string manifest = aipy::setup::script::argText(args, count, 1);
  if (exe.empty()) return aipy::Value(std::string("卸载程序路径为空"));

  const std::string result = aipy::setup::pkg::embedManifestIn(exe, manifest);
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, embed_manifest, embedManifestImpl);
