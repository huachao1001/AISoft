// `os.dll.mutex_release(name)` —— 释放一个本进程持有的命名互斥体。
//
// 返回 True 表示真的释放了，False 表示这个名字不是本进程持有的。
//
// ── 什么时候该主动释放 ──
//
// 原版 AiZip 的做法：收集窗口（等系统把同批进程拉起来的那 150ms）一结束就
// 释放锁。理由是「对话框开着时再右键，新进程能独立成为收集者」——锁持有
// 到进程退出会让第二个操作白等一次收集超时。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value mutexReleaseImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("mutex_release: missing name");
    return aipy::Value(false);
  }
  return aipy::Value(aipy::os_dll::ReleaseMutex(args[0].toString()));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", mutex_release, mutexReleaseImpl);
