// `setup.copy_self_to(target)` —— 把安装器本体复制成卸载程序。
//
// 返回空串表示成功，非空是可读原因。与 embed_manifest 同一种约定：失败时
// 调用方要能把原因显示给用户，只回一个 False 会让「为什么没生成」无从查起。
//
// 副本会剪掉清单与载荷，但保留 AiPy 的资源区、字节码与尾部索引，所以它
// 仍是一个能独立运行的应用（图标也沿用安装包本体写入的资源）。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"
#include "script_util.h"

namespace {

aipy::Value copySelfToImpl(const aipy::Value* args, int count) {
  const std::string target = aipy::setup::script::argText(args, count, 0);
  if (target.empty()) return aipy::Value(std::string("目标路径为空"));

  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) {
    const std::string reason = error.empty() ? "这个程序没有打包数据" : error;
    aipy::diagnose(reason);
    return aipy::Value(reason);
  }
  const std::string result = package.copySelfTo(target);
  if (!result.empty()) aipy::diagnose(result);
  return aipy::Value(result);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, copy_self_to, copySelfToImpl);
