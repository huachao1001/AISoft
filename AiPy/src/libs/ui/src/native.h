// 平台层接口：window.cpp 与 objects.cpp 只通过这里碰操作系统。
//
// ── 为什么单开一个头，而不是在 .cpp 里写 extern ──
//
// 函数体内写 `extern void f();` 能编过，但编译器看不到它是「一个约定」——
// 少写一个参数、改一个返回类型，只在链接期炸，而报错是「无法解析的外部符号
// ?f@@...」，读不出哪个声明错了。放在头里就统一校验。
//
// ── 命名 ──
//
// 全是 `动词 + 名词`，且只出现在 src/ 内部——脚本看不到这些名字，它们不是
// pylib 的导出面。
#pragma once

#include "aipy/ui/ui.h"

namespace aipy {
namespace ui {
namespace native {

// 进程级运行时（GDI+）。createWindow 会自己调一次，重复调用是幂等的；
// 进程退出时由 atexit 收尾，所以库不必关心计数。
bool ensureRuntime();

bool createWindow(Window* window);
int runLoop(void* handle);
void closeWindow(void* handle);

void clientSize(void* handle, int* width, int* height, int* dpi);
void setTitle(void* handle, const std::string& utf8Title);
void invalidate(void* handle);

// 窗口动作
void toggleMaximize(void* handle);
void minimize(void* handle);

// 定时器：id 由 Window 分配（单调递增），到点由平台层调 window->timerFired(id)。
void setTimer(void* handle, unsigned id, int milliseconds);
void killTimer(void* handle, unsigned id);

// 文本度量
Size measureText(const std::string& utf8, int pixelSize, bool bold);
int lineHeight(int pixelSize, bool bold);

}  // namespace native
}  // namespace ui
}  // namespace aipy
