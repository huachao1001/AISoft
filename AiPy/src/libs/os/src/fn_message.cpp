// `os.message(title, text, error)` —— 弹一个系统消息框。
//
// `error` 为真时用错误图标，否则用信息图标。本库不抛异常。
//
// ── 为什么不是 `ui` 的窗口 ──
//
// 这条正好用在**界面还没建或已经拆掉**的时刻：静默安装失败、清单读不出来、
// 提权被拒。那时没有窗口循环可用，而 `ui` 的模态框需要一个活着的消息循环。
//
// `MessageBoxW` 自带模态循环，不依赖调用方的任何状态。
//
// ── 静默模式不许调它 ──
//
// 无人值守部署等不到人点「确定」，弹一个模态框会让部署脚本**无限期挂住**
// ——进程还活着，连超时都不触发。静默路径必须靠退出码报成败。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

aipy::Value messageImpl(const aipy::Value* args, int count) {
  const std::string title = count >= 1 ? args[0].toString() : std::string();
  const std::string text = count >= 2 ? args[1].toString() : std::string();
  const bool error = count >= 3 ? args[2].toBool() : false;

#if defined(_WIN32)
  ::MessageBoxW(nullptr, aipy::fsutil::toNativePath(text).c_str(),
                aipy::fsutil::toNativePath(title).c_str(),
                MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
#else
  (void)error;
#endif
  return aipy::Value();
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, message, messageImpl);
