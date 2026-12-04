// 把内嵌脚本跑起来——「打包成 exe」的执行端。
//
// ── 两种用法 ──
//
//   1. 裸 launcher：`aipy_app.exe some.bc`，跑指定的字节码
//   2. 打包后的应用：`app.exe`，跑**自己文件尾部**的字节码
//
// 第二种才是交付形态。打包不需要 C++ 编译器：`aipyic.py --exe` 把字节码
// 追加到这个 exe 的尾部再写一个索引，产物就能直接双击运行。用户机器上
// 既不需要 MSVC，也不需要 Python——需要的只有这个 exe 本身。
//
// ── 为什么先看参数，再退回内嵌 ──
//
// 保留「裸 launcher 带文件参数」这一条，是因为开发和排错时不想每次都
// 重新打包一遍（打一次要拷 400 KB）。正式产物不带参数，走内嵌路径。
#include "aipy/bytecode.h"
#include "aipy/vm.h"

#include "dpi_awareness.h"

#include <cstdio>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>

#include <windows.h>
#include <shellapi.h>
#endif

namespace {

// UTF-8 → UTF-16。`std::wstring(utf8.begin(), utf8.end())` 是**错的**：
// 它把每个字节当成一个 wchar_t，一个汉字（3 字节）会被拆成 3 个无意义
// 字符，弹窗里显示成日文一样的乱码。这个坑踩过。
std::wstring toWide(const std::string& utf8) {
#if defined(_WIN32)
  if (utf8.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                         static_cast<int>(utf8.size()),
                                         nullptr, 0);
  if (needed <= 0) return std::wstring();
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                      static_cast<int>(utf8.size()), &wide[0], needed);
  return wide;
#else
  (void)utf8;
  return std::wstring();
#endif
}

// 控制台归属：决定「这个进程是不是被双击起来的」。
//
// 实测三种情况（GetConsoleProcessList 的返回值）：
//
//   0  没有控制台          → GUI 子系统产物（双击图形程序）
//   1  独占一个控制台      → 双击控制台程序，控制台是系统为它新建的
//   2+ 与别的进程共用      → 从 cmd / PowerShell 里调用
//
// 这是唯一可靠的判据。`_isatty` 不行：双击时 stdout 也是 tty；看 argv[0]
// 更不行：从快捷方式启动时它可能是别的东西。
enum class ConsoleOwnership { None, Exclusive, Shared };

ConsoleOwnership consoleOwnership() {
#if defined(_WIN32)
  DWORD pids[2];
  const DWORD count = GetConsoleProcessList(pids, 2);
  if (count == 0) return ConsoleOwnership::None;
  if (count == 1) return ConsoleOwnership::Exclusive;
  return ConsoleOwnership::Shared;
#else
  return ConsoleOwnership::Shared;
#endif
}

// 错误一律走标准错误流，**不弹消息框**。
//
// ── 为什么连「双击启动」也不弹 ──
//
// 弹窗接管了用户的注意力，却只说了一句话；而它挡在进程前面，让「把输出
// 重定向到文件」「从脚本里调用」这些用法全部失效。一个只想记日志的自动化
// 流程会卡在一个没人点的对话框上。
//
// ── 输出去向交给调用方 ──
//
// 写 stderr 而不自己造一个出口，是为了让「重定向」「管道」「控制台」三条
// 路都按调用方的意思走。GUI 子系统产物默认没有绑定的标准流，这由
// `attachParentConsoleIfNeeded` 在启动时补上（见下）——它只在调用方**没有**
// 指定去处时才动手。
//
// 双击启动、又没有控制台可接时，CRT 会静默丢弃这次写入。这是「没有输出
// 目的地」，不是程序缺陷：需要留证据的场景应该把 stderr 重定向到文件。
//
// ── 为什么不用 OutputDebugString 当唯一出口 ──
//
// 它只在装了调试器（或 DebugView）时可见。作为「辅助」可以，作为「唯一」
// 等于把错误藏起来。
void report(const std::string& text) {
  std::fprintf(stderr, "%s\n", text.c_str());
  std::fflush(stderr);
#if defined(_WIN32)
  const std::wstring wide = toWide(text);
  if (!wide.empty()) OutputDebugStringW((wide + L"\n").c_str());
#endif
}

// 让 GUI 子系统的产物也能把输出写到启动它的那个控制台。
//
// ── 判据：先看标准流是不是已经有效 ──
//
// 调用方把 stderr 重定向到文件时，CRT 的 fd 2 指向那个文件，**必须原样
// 保留**——那里正是用户要看的地方。早先无条件 `_dup2` 到 `CONOUT$`，把
// 重定向整个覆盖掉了，症状是「重定向到文件后文件是空的」。
//
// 所以这里只在 fd 2 无效时才动手。Windows 上没有「快速判断句柄有效」的
// 公开 API，用 `_get_osfhandle` + `GetFileType` 就够了：`FILE_TYPE_UNKNOWN`
// 同时表示「无效句柄」与「真的未知设备」，而后者在本进程里不会出现。
//
// ── 没有控制台也没有重定向 ──
//
// 这就是双击启动的情形。`AttachConsole` 失败就返回：往一个不存在的句柄
// 写，CRT 会静默丢弃，脚本照样跑完——错误信息确实看不到，但那是「没有
// 输出目的地」，不是程序缺陷。要留证据得写日志文件，那是另一个决定。
void attachParentConsoleIfNeeded() {
#if defined(_WIN32)
  const intptr_t existing = _get_osfhandle(2);
  if (existing != -1) {
    const DWORD type = GetFileType(reinterpret_cast<HANDLE>(existing));
    if (type != FILE_TYPE_UNKNOWN && type != FILE_TYPE_CHAR) {
      // 重定向到了文件或管道：调用方指定了去处，不要覆盖。
      return;
    }
    if (type == FILE_TYPE_CHAR) {
      // 已经接到控制台（控制台子系统产物）：同样不用动。
      return;
    }
  }

  if (consoleOwnership() == ConsoleOwnership::None) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
  }

  // ── 为什么走 HANDLE → 文件描述符，而不是 freopen_s ──
  //
  // `freopen_s("CONOUT$")` 只替换「这个名字指向哪个 FILE」，而已有的 FILE
  // 结构仍带着旧的无效 fd。`_open_osfhandle` + `_dup2` 直接覆盖 1/2/0
  // 三个固定描述符号，才是真正把流向改过去。
  const HANDLE out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, 0, nullptr);
  if (out != INVALID_HANDLE_VALUE) {
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(out), _O_TEXT);
    if (fd >= 0) {
      _dup2(fd, 1);
      _dup2(fd, 2);
    }
  }

  const HANDLE in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_EXISTING, 0, nullptr);
  if (in != INVALID_HANDLE_VALUE) {
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(in), _O_TEXT);
    if (fd >= 0) _dup2(fd, 0);
  }
#endif
}

// 用 C 文件 API 而不是 `std::ifstream` + `istreambuf_iterator`。
//
// 这不是风格偏好：那套 iostream 代码会把 `basic_ifstream`、`codecvt`、
// `use_facet` 与整套格式化机器一起拖进产物，实测多出 66 KB（.text 里
// 一个叫 `i` 的模块）。launcher 只需要「读一个文件到内存」，用不到
// locale、用不到格式化。
std::vector<std::uint8_t> readWhole(const char* path) {
  std::FILE* file = std::fopen(path, "rb");
  if (file == nullptr) return {};

  std::vector<std::uint8_t> data;
  std::uint8_t chunk[16 * 1024];
  for (;;) {
    const std::size_t got = std::fread(chunk, 1, sizeof(chunk), file);
    if (got == 0) break;
    data.insert(data.end(), chunk, chunk + got);
  }
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  if (failed) return {};
  return data;
}

// 读自己。不能靠 argv[0]：Windows 上它可能是相对路径、可能没有扩展名，
// 而且从快捷方式启动时还可能是别的东西。`GetModuleFileNameW` 给的是
// 内核记录的真实映像路径，这是唯一可靠来源。
std::vector<std::uint8_t> readSelf(const char* argv0) {
#if defined(_WIN32)
  // Windows 上 argv[0] 可能是相对路径、可能没有扩展名、从快捷方式启动时
  // 还可能是别的东西。GetModuleFileNameW 给的是内核记录的真实映像路径，
  // 这是唯一可靠来源，所以这里刻意不用参数（见上面的定义）。
  (void)argv0;
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                            static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    // 返回值等于缓冲区大小说明路径被截断了，需要更大的缓冲区。
    if (static_cast<std::size_t>(length) < buffer.size()) {
      // 必须走 UTF-8 转换：直接按宽字节迭代器构造窄串在中文用户名、
      // 中文目录下会得到乱码路径，读文件直接失败。
      const int needed = WideCharToMultiByte(CP_UTF8, 0, buffer.data(),
                                             static_cast<int>(length), nullptr, 0,
                                             nullptr, nullptr);
      if (needed <= 0) return {};
      std::string narrow(static_cast<std::size_t>(needed), '\0');
      WideCharToMultiByte(CP_UTF8, 0, buffer.data(), static_cast<int>(length),
                          &narrow[0], needed, nullptr, nullptr);
      return readWhole(narrow.c_str());
    }
    buffer.resize(buffer.size() * 2);
  }
#else
  return readWhole(argv0);
#endif
}

int runProgram(const aipy::vm::Program& program, const char* name) {
  aipy::vm::Machine machine;
  const aipy::vm::Result result = machine.run(program);
  if (result.failed) {
    if (result.line > 0) {
      report(std::string(name) + ":" + std::to_string(result.line) + ": " + result.error);
    } else {
      report(std::string(name) + ": " + result.error);
    }
    return 1;
  }
  return 0;
}

// 把命令行交给脚本。`argv[0]` 必须是 exe 的真实映像路径（不是参数里那个），
// 因为脚本会拿它去写文件关联、给托盘取图标。
//
// Windows 上 `argv` 是 ANSI（当前代码页）：`GetCommandLineW` 拿到的才是
// 正确的 Unicode。中文路径在 `argv` 里会变成 `?`，所以优先用宽字符版本。
void publishCommandLine(int argc, char** argv) {
  std::vector<std::string> args;
#if defined(_WIN32)
  // GetCommandLineW + CommandLineToArgvW：这是唯一能正确解析带引号参数的
  // 官方途径，也保住了非 ANSI 字符。
  int wideCount = 0;
  LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
  if (wide != nullptr) {
    for (int i = 0; i < wideCount; ++i) {
      const int needed = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0,
                                             nullptr, nullptr);
      if (needed <= 0) {
        args.push_back(std::string());
        continue;
      }
      std::string narrow(static_cast<std::size_t>(needed - 1), '\0');
      WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, &narrow[0], needed, nullptr,
                          nullptr);
      args.push_back(narrow);
    }
    LocalFree(wide);
  }
#endif
  if (args.empty()) {
    for (int i = 0; i < argc; ++i) args.push_back(argv[i] != nullptr ? argv[i] : "");
  }
  aipy::vm::setCommandLine(std::move(args));
}

// 双击启动的控制台程序，跑完窗口会立刻消失——用户只看到一闪，什么也读不到。
//
// 只在**独占**控制台时等：从 cmd / PowerShell 里调用是共用控制台，等一次
// 回车会把批处理和脚本卡住，那是最讨厌的那类副作用。
void holdIfLaunchedByDoubleClick() {
  if (consoleOwnership() != ConsoleOwnership::Exclusive) return;
  std::fputs("\nPress Enter to exit...", stdout);
  std::fflush(stdout);
  // 读到 EOF 就直接返回：某些环境下 stdin 已经关了，不该在这死等。
  while (std::fgetc(stdin) != '\n' && !std::feof(stdin)) {
  }
}

// 让控制台按 UTF-8 解释输出。
//
// 双击时那个控制台是系统新建的，代码页是系统默认（中文 Windows 是 936），
// 而脚本的字符串在内存里是 UTF-8——不切代码页，中文输出全是乱码。
//
// 只改输出代码页，不改输入：输入代码页影响 `std::fgetc` 的字节含义，
// 改了会让「按回车」这类交互在非 UTF-8 键盘布局下行为不确定。
void useUtf8Console() {
#if defined(_WIN32)
  SetConsoleOutputCP(CP_UTF8);
#endif
}

}  // namespace

int main(int argc, char** argv) {
  // 必须是第一件事：感知等级只对**之后创建的窗口**生效，而脚本可能第一个
  // 动作就是 `ui.window()`。
  aipy::app::enableDpiAwareness();
  // GUI 子系统产物没有控制台，先尽力接上父进程那个，否则后面的报错
  // 与脚本的 print 都无处可去。
  attachParentConsoleIfNeeded();
  useUtf8Console();

  // 脚本的 `print` 走 log sink。语言层默认写 stderr 并加 `[aipy]` 前缀
  // （调试诊断的口径）；应用产物要和 `python script.py` 一样只看程序输出，
  // 所以这里换成写 stdout、不加前缀。
  //
  // 必须 flush：一旦脚本用了 threading.start，进程退出时后台线程还在跑，
  // stdout 的缓冲有可能来不及丢出去——症状是「程序有输出但重定向到文件
  // 是空的」。`python script.py` 是行缓冲，这里对齐它。
  aipy::setLogSink([](const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
  });
  // print(end=...) 要求结尾完全可控，所以另装一条不补换行的通道。
  aipy::setWriteSink([](const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
  });

  // ── 先看有没有内嵌字节码 ──
  //
  // 打包产物必须走这条，即使带着参数：双击关联的文件时系统传的是
  // `app.exe 文件路径`，那个路径**不是**字节码。旧逻辑「有参数就当 .bc 读」
  // 会让关联文件在打开时报「读不到」。
  const std::vector<std::uint8_t> self = readSelf(argv[0]);
  if (!self.empty()) {
    const aipy::bytecode::Result attached =
        aipy::bytecode::loadAttached(self.data(), self.size());
    if (!attached.failed) {
      publishCommandLine(argc, argv);
      const int status = runProgram(attached.program, "app");
      // 出错时也等：双击的程序报错后窗口立刻消失，等于什么也没说。
      holdIfLaunchedByDoubleClick();
      return status;
    }
    // 读不出来 → 这不是打包产物，退回裸 launcher 那条路。
  }

  // 裸 launcher：`aipy_app.exe some.bc`，方便开发期不重打包。
  if (argc >= 2) {
    const std::vector<std::uint8_t> data = readWhole(argv[1]);
    if (data.empty()) {
      report(std::string("读不到 ") + argv[1]);
      return 2;
    }
    const aipy::bytecode::Result loaded = aipy::bytecode::load(data);
    if (loaded.failed) {
      report(std::string(argv[1]) + ": " + loaded.error);
      return 1;
    }
    publishCommandLine(argc, argv);
    return runProgram(loaded.program, argv[1]);
  }

  report("读不到自己的映像文件");
  report("用法: aipy_app <script.bc>（或把它打包成 exe 后直接运行）");
  holdIfLaunchedByDoubleClick();
  return 2;
}
