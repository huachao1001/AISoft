// `archive.available()` —— 这台机器能不能压缩/解压。
//
// 存在的理由是给脚本一个**判断依据**：拿不到 cabinet.dll 的老系统上，
// `archive.compress` 只会返回 None，而脚本分不清「压缩失败了」与「这台
// 机器不支持」。安装器启动时问一句，就能给用户一句明确的话。
#include "aipy/archive/codec.h"
#include "aipy/pylib.h"

namespace {

aipy::Value availableImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::archive::available());
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive, available, availableImpl);

