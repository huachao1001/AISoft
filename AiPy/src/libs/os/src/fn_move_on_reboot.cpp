// `os.move_on_reboot(src, dst)` —— 下次重启时移动（或替换）一个文件。
//
// `dst` 为空表示「重启时删掉 src」。返回 True 表示已登记。本库不抛异常。
//
// ── 为什么必须有这条路 ──
//
// 正在运行的程序改不掉自己的 exe：文件被映像占用，`MoveFileExW` 直接失败。
// 安装器覆盖旧版本文件时也会撞上同样的事（旧版还在跑）。系统提供的
// `MOVEFILE_DELAY_UNTIL_REBOOT` 是唯一不靠「先杀进程」的解法——它把操作
// 排进 `PendingFileRenameOperations`，下次启动时由内核在任何人打开它之前做。
//
// ── 为什么两个动作合成一个函数 ──
//
// 「重启时删」与「重启时替换」在 Win32 里是同一个调用，只差 `dst` 是不是
// 空。分开成两个函数会让调用方在「覆盖失败」那条路上写两遍同样的判断。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

aipy::Value moveOnRebootImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
  const std::string source = args[0].toString();
  const std::string target = count >= 2 ? args[1].toString() : std::string();
  if (source.empty()) return aipy::Value(false);

#if defined(_WIN32)
  const aipy::fsutil::NativePath wideSource = aipy::fsutil::toNativePath(source);
  if (wideSource.empty()) return aipy::Value(false);
  if (target.empty()) {
    // 重启时删除：dst 传 nullptr 是 MoveFileExW 的约定。
    return aipy::Value(::MoveFileExW(wideSource.c_str(), nullptr,
                                     MOVEFILE_DELAY_UNTIL_REBOOT) != 0);
  }
  const aipy::fsutil::NativePath wideTarget = aipy::fsutil::toNativePath(target);
  if (wideTarget.empty()) return aipy::Value(false);
  return aipy::Value(::MoveFileExW(wideSource.c_str(), wideTarget.c_str(),
                                   MOVEFILE_REPLACE_EXISTING |
                                       MOVEFILE_DELAY_UNTIL_REBOOT) != 0);
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, move_on_reboot, moveOnRebootImpl);
