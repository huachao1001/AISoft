// `os.path.basename(path)` —— 取最后一段名字。
//
// 与 `dirname` 正好互补：`dirname(p) + basename(p)` 应该能还原出 p（除了
// 尾部分隔符）。压缩对话框用它算默认包名，主窗口用它显示「当前在哪」。
//
// 尾部分隔符先去掉：`C:\a\` 的名字是 `a`，不是空串。CPython 的 basename
// 保留尾部斜杠会返回 `""`，那是为 `dirname` 的对称性服务；而这里所有调用点
// 都是「要一个名字」，返回空串只会让默认包名变成 `.7z`。
#include "aipy/pylib.h"

#include <string>

namespace {

bool IsSeparator(char c) { return c == '\\' || c == '/'; }

aipy::Value basenameImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("");
  const std::string path = args[0].toString();

  size_t end = path.size();
  while (end > 0 && IsSeparator(path[end - 1])) --end;
  if (end == 0) {
    // 整串都是分隔符：`/` 或 `\` 的名字就是它自己。
    return aipy::Value(path.empty() ? std::string() : path.substr(0, 1));
  }

  const size_t sep = path.find_last_of("\\/", end - 1);
  const size_t start = (sep == std::string::npos) ? 0 : sep + 1;
  return aipy::Value(path.substr(start, end - start));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", basename, basenameImpl);
