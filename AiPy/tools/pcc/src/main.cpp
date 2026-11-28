// pcc 的入口。
//
// ── 为什么是 wmain 而不是 main ──
//
// `main(int, char**)` 收到的命令行是 Windows 按**当前 ANSI 代码页**转过的
// 字节。用户在 GBK 控制台里敲 `pcc 中文脚本.py`，产出的是一串问号，路径
// 本身已经丢了——后面所有文件操作再怎么走宽字符 API 都找不回原始名字。
//
// 实测症状：`tests/check_compiler_parity.py` 的探针文件名带「字面量」，
// 356 条用例全部报「py compiled but cpp rejected」，看起来像编译器语义
// 分歧，实际是 pcc 连文件都没找到。
//
// 入口收 `wchar_t**` 就没这个问题：命令行是 UTF-16，转成内部统一用的
// UTF-8 之后，中文路径一路到底都是对的。
//
// 输出**不**改代码页：内部字符串本来就是 UTF-8，直接按字节写出去，管道
// 与重定向的消费者（测试脚本按 utf-8 读）拿到的就是正确的 UTF-8。反过来
// 去调 `SetConsoleOutputCP` 会连带影响同控制台的 link.exe 子进程输出，
// 那属于为了让提示语好看而引入一个新故障源。
#include <string>
#include <vector>

#include "pcc/backend/fsutil.h"
#include "pcc/shell/cli.h"

#ifdef _WIN32

int wmain(int argc, wchar_t** argv) {
  std::vector<std::string> args;
  args.reserve(static_cast<std::size_t>(argc));
  for (int i = 1; i < argc; ++i) args.push_back(pcc::wideToUtf8(argv[i]));
  return pcc::runCommandLine(args);
}

#else

int main(int argc, char** argv) {
  std::vector<std::string> args;
  args.reserve(static_cast<std::size_t>(argc));
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
  return pcc::runCommandLine(args);
}

#endif
