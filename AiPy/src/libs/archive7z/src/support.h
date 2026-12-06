// archive7z 的脚本层共用工具：宽字符串转换、错误串、句柄取用。
//
// ── 为什么不直接用 `aizip_error()` 的宽字符串 ──
//
// 内核层的字符串是 `const wchar_t*`（它面向的是 Windows API），而脚本层
// 的 `Value` 是 UTF-8。中间那一步转换只该有一处实现：转错一次的症状是
// 「中文路径能打开、错误提示却是乱码」，而那种错只在失败的路径上出现，
// 平时看不见。
#pragma once

#include "aipy/value.h"

#include <string>

namespace aipy {
namespace archive7z {

// UTF-8 → 宽字符。失败返回空串（非法字节序列在内核层等于「没这个名字」）。
std::wstring widen(const std::string& text);

// 宽字符 → UTF-8。nullptr 返回空串。
std::string narrow(const wchar_t* text);

// 内核最近一次失败的原因，转成脚本可读的 UTF-8。没有失败时是空串。
std::string lastError();

// 从脚本参数里取一个 `kObject` 承载的句柄。
//
// ── 为什么要判空而不是直接转 ──
//
// 脚本可能把 `None`、字符串、或者另一个函数返回的对象传进来。直接
// `static_cast` 会把一个 Value 的载荷地址当成句柄，随后解引用它——崩溃
// 位置离出错点几十层，看不出是「参数传错了」。
void* handleOf(const Value& value);

// 把内核句柄包成脚本对象。destroy 在引用计数归零时调用。
//
// 三个表（archive / extract / compress）各自有自己的方法表，所以调用方
// 传进来；`archive7z` 的句柄类型不止一种。
Value wrapHandle(void* handle, const MethodTable* table,
                 void (*destroy)(void* handle));

// 进度推进的共用循环。
//
// ── 为什么这一层不在 C++ 里循环到结束 ──
//
// 「在两次 step 之间刷新界面」是调用方的事：界面库要泵消息、要检查取消。
// 所以这一层只把**一次 step** 的四个出参翻译成脚本值，循环留给脚本。
// 早先在 C++ 里写「循环到底、每轮回调一次 on_progress」，回调必须跨语言
// 跳回脚本——本语言没有把函数值传进扩展调用的通道，那条路走不通。
enum class StepStatus { kRunning, kDone, kCanceled, kError };

// 调一次 step，把 (done, total, current) 打包成脚本可读的值。
// 返回值通过 outStatus 给出，进度通过 outProgress 给出（nullptr 表示不要）。
StepStatus stepOnce(int (*step)(void*, unsigned long long*,
                                unsigned long long*, const wchar_t**),
                    void* session, Value* outDone, Value* outTotal,
                    Value* outCurrent);

}  // namespace archive7z
}  // namespace aipy
