// `os.rename(src, dst)` —— 改名 / 移动一个文件或目录。
//
// ── 为什么需要它 ──
//
// 「包内编辑」的改名要同时改磁盘上的镜像目录：条目表说 `renamed/` 而磁盘上
// 还是 `sub/` 时，导出会去找一个不存在的路径。没有 rename 就只能「复制一份
// 再删掉」，而那条路对目录要先递归、对大文件要双倍磁盘——在改名这个语境里
// 全是多余的风险。
//
// ── 与 CPython 的差异 ──
//
// CPython 的 `os.rename` 在目标已存在时覆盖（POSIX）或报错（Windows），
// `os.replace` 才是恒覆盖。这里用系统的 `MoveFileExW` **不覆盖**：改名到
// 一个已存在的名字几乎总是用户的失误，静默覆盖会毁掉另一个文件。
// 失败返回 False，原因见返回值约定（本库不抛异常）。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <cstdio>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

aipy::Value renameImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value(false);
  const std::string source = args[0].toString();
  const std::string target = args[1].toString();
  if (source.empty() || target.empty()) return aipy::Value(false);

#if defined(_WIN32)
  const aipy::fsutil::NativePath wideSource = aipy::fsutil::toNativePath(source);
  const aipy::fsutil::NativePath wideTarget = aipy::fsutil::toNativePath(target);
  if (wideSource.empty() || wideTarget.empty()) return aipy::Value(false);
  // 不加 MOVEFILE_REPLACE_EXISTING：目标存在时失败，由调用方决定怎么办。
  if (MoveFileExW(wideSource.c_str(), wideTarget.c_str(), 0) == 0) {
    aipy::diagnose(aipy::fsutil::describeError(source, "无法改名"));
    return aipy::Value(false);
  }
  return aipy::Value(true);
#else
  if (std::rename(source.c_str(), target.c_str()) != 0) {
    aipy::diagnose(aipy::fsutil::describeError(source, "无法改名"));
    return aipy::Value(false);
  }
  return aipy::Value(true);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, rename, renameImpl);
