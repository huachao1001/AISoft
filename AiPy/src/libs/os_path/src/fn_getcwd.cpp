// `os.path.getcwd()` —— 当前工作目录。
//
// ── 为什么叫 getcwd 而不是 cwd ──
//
// CPython 里 `os.getcwd()` 是函数（`os.path` 下没有这个），而这里是
// 路径相关的平台查询，放在 `os.path` 下与其余几个凑成一组，调用点都在
// 「算一个路径」的位置上。名字保留 `get` 前缀，与 CPython 的读法一致。
//
// ── 为什么不是命令行的启动位置 ──
//
// 双击 exe 启动时 Windows 把工作目录设成 exe 所在目录，那是「程序装在哪」，
// 不是「用户想在哪」。所以主窗口不拿它当初始位置（改用 `expanduser("~")`），
// 但 `pcc --exe` 打出来的产物在命令行里跑时，这里就是用户敲命令的那个目录
// ——两种场景各取所需，库只如实回答「进程当前在哪」。
//
// ── 为什么不自己调 GetCurrentDirectoryW ──
//
// `os.path.abspath("")` 也要这个值，而两处各写一份「问长度 → 分配 → 再问」
// 等于把同一个平台细节复制两遍。放 `fsutil` 里，两个入口都调它。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value getcwdImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::fsutil::currentDirectory());
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", getcwd, getcwdImpl);
