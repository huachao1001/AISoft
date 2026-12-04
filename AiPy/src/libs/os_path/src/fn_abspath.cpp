// `os.path.abspath(path)` —— 相对路径按当前工作目录解析成绝对路径。
//
// ── 与 CPython 一致的部分 ──
//
// CPython 的 `abspath` 会做两步：接上 cwd、再规范化 `.` / `..`。这里的
// `fsutil::absolutePath` 调的是 `GetFullPathNameW`，它一次把两步做完，
// 结果与 CPython 在 Windows 上的输出逐字符相同。
//
// ── 为什么它不该和 `join(cwd, path)` 等价 ──
//
// `join` 不做规范化：`join("C:/a/b", "../c")` 得到 `C:/a/b/../c`，那是一条
// 能被打开、但显示出来是坏的路径；而 `abspath` 必须得到 `C:/a/c`。两者
// 用途不同，所以是两个函数。
//
// ── 为什么需要它 ──
//
// 脚本要拼「基于当前目录的路径」时，`getcwd() + path` 在路径已经带 `..`
// 时会把两种分隔符混在一起；更常见的是「算一个相对 exe 的位置再比较」，
// 那时两边必须是同一种形态（都绝对、都规范化），否则字符串比较永远不等。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value abspathImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("");
  // `absolutePath("")` 会返回 cwd，与 CPython 的 `abspath("")` 一致。
  return aipy::Value(aipy::fsutil::absolutePath(args[0].toString()));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", abspath, abspathImpl);
