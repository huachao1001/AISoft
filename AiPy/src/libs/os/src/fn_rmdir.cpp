// `os.rmdir(path)` —— 删一个空目录；非空返回 False。
//
// 对齐 CPython 的 `os.rmdir`：只删空目录，不递归。
//
// ── 为什么不给 `rmtree` ──
//
// 卸载必须**只**收走安装器自己建的那些目录。用户的文档、配置、下载回来的
// 东西就放在同一个目录里，`rd /s` 会把它们一起删掉。而「只删空目录」这条
// 语义本身就保证了「里面还有东西就留着」——不需要调用方逐项判断哪些是
// 自己建的。
//
// 失败返回 False（目录非空、不存在、被占用都算失败）。本库不抛异常。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

aipy::Value rmdirImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value(false);

#if defined(_WIN32)
  const aipy::fsutil::NativePath wide = aipy::fsutil::toNativePath(path);
  if (wide.empty()) return aipy::Value(false);
  // 不递归：`RemoveDirectoryW` 对非空目录返回 ERROR_DIR_NOT_EMPTY，正是
  // 「用户自己放的东西必须留着」要的那个结果。
  if (::RemoveDirectoryW(wide.c_str()) == 0) return aipy::Value(false);
  return aipy::Value(true);
#else
  if (::rmdir(path.c_str()) != 0) return aipy::Value(false);
  return aipy::Value(true);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, rmdir, rmdirImpl);
