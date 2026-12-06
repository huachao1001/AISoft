// `os.exit(code, message)` —— 结束进程，可选地先写一句诊断。
//
// `message` 非空时写到 stderr，然后以 `code` 退出。
//
// ── 为什么需要它 ──
//
// 本语言没有 `sys.exit`（`sys` 只提供 `argv` / `executable`）。而**静默安装
// 必须有一个退出码**：无人值守部署等不到人点按钮，它靠退出码判断成败。
//
// ── 为什么诊断走 stderr 而不是消息框 ──
//
// 模态框要等一个永远不会来的点击，部署脚本会**无限期挂住**——进程还活着，
// 连超时都不触发。退出码才是唯一的信号。
//
// ── 为什么 stderr 而不是 stdout ──
//
// 部署脚本常常重定向 stdout 收集程序的正常输出，错误混进去会把它弄脏。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

aipy::Value exitImpl(const aipy::Value* args, int count) {
  const int code = count >= 1 ? static_cast<int>(args[0].toInt()) : 0;
  const std::string message = count >= 2 ? args[1].toString() : std::string();
  if (message != "") {
    // stderr 在 Windows 上默认是 ANSI 代码页，中文会乱码。先转成系统代码页
    // ——这里的读者是部署脚本的日志，不是控制台窗口。
    std::fprintf(stderr, "%s\n", message.c_str());
    std::fflush(stderr);
  }
  std::exit(code);
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, exit, exitImpl);
