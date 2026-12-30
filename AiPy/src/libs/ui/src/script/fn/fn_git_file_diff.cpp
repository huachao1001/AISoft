// ui.git_file_diff(path, max_bytes) 只读取数据，可在线程中调用，无窗口依赖。
#include "aipy/pylib.h"
#include "platform/native.h"

namespace {

aipy::Value gitFileDiffImpl(const aipy::Value* args, int count) {
  if (count != 1 && count != 2 && count != 4) return {};
  // 可选的两个对象 ID 用于查看已暂存、未暂存的差异。末项 None 表示工作区。
  const std::string base = count == 4 ? args[2].toString() : "";
  const std::string next = count == 4 ? args[3].toString() : "";
  const auto limit = count >= 2 ? args[1].toInt() : 64LL * 1024 * 1024;
  if (limit <= 0) return {};
  std::string before, after, patch, error;
  if (!aipy::ui::native::gitFileDiff(args[0].toString(), &before, &after,
                                      &patch, &error, static_cast<std::size_t>(limit),
                                      count == 4 ? &base : nullptr,
                                      count == 4 && !args[3].isNone() ? &next : nullptr)) {
    return {};
  }
  // 不在线程之间传递重复的补丁正文。只保留区段坐标，舍弃函数名等原始字节。
  std::string ranges;
  for (std::size_t pos = 0; (pos = patch.find("\n@@ -", pos)) != std::string::npos;) {
    auto end = patch.find(" @@", pos + 5);
    if (end == std::string::npos) break;
    ranges.append(patch, pos, end + 3 - pos);
    pos = end + 3;
  }
  aipy::Value::List result;
  result.emplace_back(aipy::Value::bytes(std::move(before)));
  result.emplace_back(aipy::Value::bytes(std::move(after)));
  result.emplace_back(std::move(ranges));
  return aipy::Value::list(std::move(result));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, git_file_diff, gitFileDiffImpl);
