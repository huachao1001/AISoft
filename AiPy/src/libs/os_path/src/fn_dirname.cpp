// `os.path.dirname(path)` —— 取父目录。
//
// ── 与 CPython 对齐的两处细节 ──
//
// 1. 纯相对名没有父目录：`dirname("a.txt")` 返回 `""`（CPython 如此）。
//    返回 `"."` 看起来更「可用」，但那是 `os.path.dirname` 在别处的约定，
//    混进来会让「有没有父目录」这件事变得不可判定。
// 2. 根目录的父目录还是它自己：`dirname("C:\\")` → `"C:\\"`，
//    `dirname("/")` → `"/"`。否则从根往上点一屏就会得到空串，界面显示成
//    「当前位置：」（什么都没了）。
#include "aipy/pylib.h"

#include <string>

namespace {

bool IsSeparator(char c) { return c == '\\' || c == '/'; }

aipy::Value dirnameImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("");
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value("");

  // 先去掉尾部分隔符：`C:\a\b\` 的父目录是 `C:\a`，不是 `C:\a\b`。
  // 但全部都是分隔符时不能删光（`/` 与 `C:\` 就是由分隔符构成的）。
  size_t end = path.size();
  while (end > 1 && IsSeparator(path[end - 1])) {
    // `C:\` 的冒号之前还有内容，判据是「删到只剩盘符 + 一个分隔符」为止。
    if (end == 3 && path[1] == ':' && IsSeparator(path[2])) break;
    --end;
  }
  const std::string trimmed = path.substr(0, end);

  const size_t sep = trimmed.find_last_of("\\/");
  if (sep == std::string::npos) return aipy::Value("");

  // 只剩盘符时返回 `C:\`：`C:\` 自身是根，父目录就是根。
  if (sep == 2 && trimmed.size() >= 3 && trimmed[1] == ':') {
    return aipy::Value(trimmed.substr(0, 3));
  }
  // `\a` 的父目录是 `\`；`/a` 的父目录是 `/`。
  if (sep == 0) return aipy::Value(trimmed.substr(0, 1));

  return aipy::Value(trimmed.substr(0, sep));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", dirname, dirnameImpl);
