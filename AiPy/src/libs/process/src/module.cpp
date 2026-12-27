// `process` 模块注册：原生双向管道与异步事件。
//
// 与其它 pylib 一样，本文件只声明模块参与链接；对外函数在 fn_*.cpp 里登记。
// 进程 API 不经过 PowerShell 或临时文件：stdout/stderr 由读线程直接收集，事件
// 经隐藏窗口投递回创建进程的那条消息循环线程，只在 UI 线程调用脚本回调。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE(process);
