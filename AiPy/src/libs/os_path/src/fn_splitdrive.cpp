// `os.path.splitdrive(path)` —— 拆出盘符，返回 `[盘符, 余下]`。
//
// 面包屑的第一段是盘符（`C:`），点它要跳到 `C:\`，所以必须能把盘符和
// 后面的路径分开。
//
// ── 为什么返回列表而不是两段字符串 ──
//
// AiPy 没有元组解包，也没有多返回值。列表是唯一能一次带出两个东西的形状，
// 调用方写 `parts = os.path.splitdrive(p)` 再取 `parts[0]` / `parts[1]`。
//
// ── 只有盘符和「盘符 + 分隔符」两种 ──
//
// `C:foo` 这种「C 盘当前目录下的 foo」在 Windows 上合法但界面里从不会出现，
// 而且它没有确定的绝对位置。所以只把 `C:` 与 `C:\` / `C:/` 认成盘符前缀，
// 其余一律当作「没有盘符」——返回 `["", path]`，调用方拼路径时就不会莫名
// 丢掉一段。
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value splitdriveImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value::list({aipy::Value(""), aipy::Value("")});
  const std::string path = args[0].toString();

  // `\\server\share\...` 是 UNC 路径：真正的「盘符」是那两段。
  // 面包屑只认盘符的话，UNC 会显示成「当前位置：（空）」。
  if (path.size() >= 2 && path[0] == '\\' && path[1] == '\\') {
    const size_t shareEnd = path.find_first_of("\\/", 2);
    if (shareEnd != std::string::npos) {
      const size_t nextEnd = path.find_first_of("\\/", shareEnd + 1);
      const size_t end = (nextEnd == std::string::npos) ? path.size() : nextEnd;
      return aipy::Value::list(
          {aipy::Value(path.substr(0, end)), aipy::Value(path.substr(end))});
    }
    return aipy::Value::list({aipy::Value(path), aipy::Value("")});
  }

  // `C:` 后面必须跟分隔符（或什么都没有）才算盘符：
  // 只认 `C:` 会把 `C:foo` 拆成 `C:` + `foo`，而那不是同一个位置。
  const bool hasDrive = path.size() >= 2 && path[1] == ':';
  if (!hasDrive) {
    return aipy::Value::list({aipy::Value(""), aipy::Value(path)});
  }
  return aipy::Value::list(
      {aipy::Value(path.substr(0, 2)), aipy::Value(path.substr(2))});
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", splitdrive, splitdriveImpl);
