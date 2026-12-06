// `archive7z.version()` —— 内核版本串。
//
// 存在的理由是给产物一个自检依据：装的是不是预期的那份内核。DLL 时代
// 这句话是「加载到的 dll 版本对不对」，静态链接之后它变成「这次构建
// 用的是哪份 7-Zip」——两者都值得能问一句。
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "support.h"

namespace {

aipy::Value versionImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::archive7z::narrow(aizip_version()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, version, versionImpl);
