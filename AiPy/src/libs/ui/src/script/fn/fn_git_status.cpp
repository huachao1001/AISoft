// ui.git_status(directory) 返回 [XY, 相对路径] 列表。非仓库或读取失败返回 None。
#include "aipy/pylib.h"
#include "platform/native.h"

namespace {

aipy::Value gitStatusImpl(const aipy::Value* args, int count) {
  std::string prefix, records;
  if (count != 1 || !aipy::ui::native::gitStatus(args[0].toString(), &prefix, &records)) {
    return {};
  }
  aipy::Value::List rows;
  for (std::size_t pos = 0; pos < records.size();) {
    const auto end = records.find('\0', pos);
    if (end == std::string::npos || end < pos + 4 || records[pos + 2] != ' ') return {};
    const auto xy = records.substr(pos, 2);
    const auto path = records.substr(pos + 3, end - pos - 3);
    pos = end + 1;
    // -z 格式的重命名或复制记录在新路径后另附一个以 NUL 结尾的旧路径。
    if (xy.find_first_of("RC") != std::string::npos) {
      const auto oldEnd = records.find('\0', pos);
      if (oldEnd == std::string::npos) return {};
      pos = oldEnd + 1;
    }
    if (path.size() <= prefix.size() || path.compare(0, prefix.size(), prefix) != 0) continue;
    rows.emplace_back(aipy::Value::list({aipy::Value(xy), aipy::Value(path.substr(prefix.size()))}));
  }
  return aipy::Value::list(std::move(rows));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, git_status, gitStatusImpl);
