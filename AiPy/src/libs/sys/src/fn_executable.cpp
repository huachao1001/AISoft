// `sys.executable()` —— 当前 exe 的绝对路径。
//
// 与 CPython 的 `sys.executable` 同义。关联文件、托盘图标、镜像目录这类能力
// 都要写「指向自己的绝对路径」，脚本自己拼 `argv[0]` 不可靠：它可能是相对
// 路径、也可能没有扩展名。
//
// ── 为什么必须在这里补成绝对路径 ──
//
// `argv[0]` 由启动方式决定：从 cmd 里 `probe.exe` 启动时它是相对名，双击才是
// 绝对路径。早先这里直接返回 `argv[0]`，于是同一个脚本在两种启动方式下
// `sys.executable()` 给出两种结果——而调用方（写注册表、算镜像目录）全部
// 假定它是绝对的。
//
// 症状实测过一次：镜像目录算出空串（`parent_dir("probe.exe")` 是空），
// 于是「包内编辑」整个不可用。而那条路径在测试里恰好是 cwd 下的相对名，
// 用的时候也是从 cwd 打开文件，所以测试当时是绿的。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"
#include "aipy/vm.h"

#include <string>
#include <vector>

namespace {

aipy::Value executableImpl(const aipy::Value*, int) {
  const std::vector<std::string>& args = aipy::vm::commandLine();
  if (args.empty()) return aipy::Value(std::string());
  return aipy::Value(aipy::fsutil::absolutePath(args.front()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(sys, executable, executableImpl);
