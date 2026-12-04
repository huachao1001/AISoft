// `os.dll` 的库级状态：最近一次失败原因。
//
// ── 为什么是「一个」原因，而不是每条返回值自带错误 ──
//
// 脚本侧一次只做一件事（加载 → 取函数 → 调用），失败后紧接着问一句
// 「为什么」是最自然的读法。把错误绑进每个返回值要么让每次调用都返回
// (值, 错误) 两元组（本语言没有这个习惯），要么让脚本去解析一段文本。
//
// ── 为什么不是 thread_local ──
//
// VM 是单线程执行的，脚本里发起的原生调用也都在那个线程上。做成
// thread_local 只会让人以为「并发调用是安全的」——而真正需要线程安全的
// 是底层库本身，那条不该由一个字符串缓冲来暗示。
#include "aipy/os_dll/dll.h"

#include <string>

namespace aipy {
namespace os_dll {
namespace {

std::string g_lastError;

}  // namespace

void SetLastError(const std::string& message) { g_lastError = message; }

const std::string& LastError() { return g_lastError; }

}  // namespace os_dll
}  // namespace aipy
