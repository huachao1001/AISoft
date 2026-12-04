// 文件系统类的共用工具：路径、编码与错误描述。
//
// ── 为什么独立成一个库 ──
//
// 路径转换、存在性判断、错误描述、换行归一被 `fs` / `os` / `os.path` /
// `os.tray` / `os.fileassoc` 共用。抽出来而不是各写一份：同一份代码被多个
// `.pylib` 各带一份、一起链进产物时 MSVC 的 COMDAT 折叠加会并成一个
// （实测零警告），所以共用代码不必塞进核心库——核心库保持零平台代码。
//
// ── 为什么叫 fsutil，而不叫 io ──
//
// **`io` 在 Python 里是一个标准库**，而且是脚本能 `import` 的那种。这一层
// 却完全不导出脚本可见的名字——它是 fs/os/os.path 背后的 C++ 工具。用同一个
// 名字会让人以为「`include/aipy/io.h` 就是将来 `io.pylib` 的起点」，而
// 事实是：真要加 `io.open` 的话，那应该是一个全新的 `src/libs/io/`，与本
// 文件没有继承关系。
//
// `fsutil` 把边界写进名字：它只服务文件系统类的那几个库，不碰网络、不碰
// 时间、不碰文本编解码之外的通用能力。
//
// ── 为什么源码在 src/ 而不在 src/libs/ ──
//
// `src/libs/` 下每个目录都是一个 pylib：有自己的 `module.cpp`，用
// `AIPY_PYLIB_MODULE` 声明模块名，导出若干 `模块.函数` 供脚本调用。
//
// 这里三样都没有——不导出任何脚本可见的名字，只是几个 C++ 工具函数。
// 放进 `src/libs/` 会让它看起来像一个能 `import` 的库。所以它在
// `src/fsutil.cpp` + `include/aipy/fsutil.h`，与 `utf8.cpp` / `strings.cpp`
// 同一层：属于本项目的代码，但不属于语言。
//
// ── 为什么文件读写不在这里 ──
//
// `readAll` / `writeAll` 只有 `fs.open` 用。混进来会让「只想判个文件在不在」
// 的产物带上整套读写缓冲——按需链接就失效了。所以它们在 `src/libs/fs/`。
//
// ── 实现放在一个文件里，靠 /Gy 而不是拆文件 ──
//
// 这些函数原先挤在一个 `.obj` 里且没开 `/Gy`，于是抽出任何一个都会把整份
// 带进产物：实测 `os.tray` 从 587,945 B 涨到 588,457 B（+512 B），多出来的
// 是它根本用不到的七条中文错误文案。
//
// `/Gy` 让每个函数成为独立 COMDAT 段，`/OPT:REF` 才能按函数丢弃——于是
// 「写在一个文件里」与「拆成八个文件」产出的 exe 一样大，而这个文件的八个
// 函数本就是一件事：「在脚本表示与平台表示之间换」。
//
// 这条也说明 `src/libs/*/src/fn_*.cpp` 那种拆法不是唯一解：拆文件的真正
// 理由不是 `/OPT:REF`，而是**抽取粒度是 `.obj`**——不开 `/Gy` 时一个 obj
// 里几个函数只能一起进出。共用层开了 `/Gy`，所以可以合成一个文件。
//
// ── 两个转换器里只有一个 inline ──
//
// `toNativeUtf8(const wchar_t*)` 在 `os.listdir` 的目录项循环里，每个文件调
// 一次。做成跨 obj 调用会失去内联（本项目关 `/GL`，没有跨单元内联）：实测
// `os/directories.exe` 因此多 512 B。所以它 `inline` 在头文件里。
//
// 另一个重载与 `toNativePath` 留在 `.cpp`：它们的调用者不在热路径上，全
// inline 反而让 `os.path` 与 `os` 各多 1024 B（每个使用者 obj 各生成一份）。
#pragma once

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace aipy {
namespace fsutil {

#if defined(_WIN32)
using NativePath = std::wstring;
#else
using NativePath = std::string;
#endif

// 把 UTF-8 路径转成平台原生的路径表示。
//
// Windows 上必须是宽字符：脚本里的路径是 UTF-8，而 ANSI 版 API 会按系统
// 代码页解释，中文用户名、中文目录下直接失败（读不到文件，报「不存在」）。
//
// 失败返回空容器——调用方据此给出「路径无法解析」而不是「文件不存在」。
NativePath toNativePath(const std::string& utf8);

// 反向：平台原生路径 → UTF-8。用于把系统 API 返回的名字交回脚本
// （`os.listdir` 的目录项、注册表里读出的值）。
//
// 与 `toNativePath` 一样必须走编码转换，不能按字节拷贝：中文文件名按字节
// 拷回来就是乱码。
std::string toNativeUtf8(const NativePath& native);

#if defined(_WIN32)
// 收 `const wchar_t*` 的重载，**inline 在头文件里**。
//
// 唯一的调用点是 `os.listdir` 的目录项循环（`WIN32_FIND_DATAW::cFileName`
// 是 `wchar_t[260]`），每个文件调一次。做成跨 obj 调用有两笔代价，实测都
// 是 512 B：一是不能内联（本项目关 `/GL`，没有跨单元内联），二是传
// `std::wstring` 要每个目录项构造一次临时对象。
//
// 只有它 inline，是因为另一个重载的调用者不在热路径上——全 inline 反而让
// `os.path` 与 `os` 各多 1024 B（每个使用者 obj 里各生成一份）。
//
// `-1` 表示「读到空结尾为止」；返回值含那个空字符，所以落成字符串时减一。
inline std::string toNativeUtf8(const wchar_t* text) {
  if (text == nullptr || text[0] == L'\0') return std::string();
  const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0,
                                         nullptr, nullptr);
  if (needed <= 1) return std::string();
  std::string narrow(static_cast<std::size_t>(needed - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, &narrow[0], needed, nullptr,
                      nullptr);
  return narrow;
}
#endif

// 文件/目录是否存在。isDirectory 可为空；非空时写入「是不是目录」。
// 存在但没有权限时返回 false，与 CPython 在多数情况下的表现一致。
bool pathExists(const std::string& path, bool* isDirectory);

// 转成绝对路径（相对路径按当前工作目录解析）。`path` 为空时返回当前工作目录
// ——与 CPython 的 `os.path.abspath("")` 一致，也比返回空串有用。
//
// ── 为什么需要它 ──
// `argv[0]` 由启动方式决定：从 cmd 里 `probe.exe` 启动时它是相对名，
// 双击才是绝对路径。而写注册表、算临时目录这类调用方全都假定「指向自己的
// 路径是绝对的」。这里统一补成绝对路径，让两边一致。
//
// 失败（系统拿不到当前目录）时原样返回——给一个空串比给一个看起来像绝对
// 路径的假值好。
std::string absolutePath(const std::string& path);

// 当前工作目录。空串表示问不到（进程没有当前目录，极少见）。
std::string currentDirectory();

// 一次错误描述的格式：`原因` 或 `路径: 原因`。
//
// 统一在这里拼，是为了让脚本看到的所有错误长得一样
// ——「打不开 a.txt: 系统找不到指定的文件」这种。
std::string describeError(const std::string& path, const std::string& reason);

// 系统错误码 → 可读原因。errno 那天没被设置时返回泛化描述。
std::string reasonOf(int code);

// 系统错误码 → CPython 的异常类名（"FileNotFoundError" / "PermissionError"
// / "FileExistsError" / "IsADirectoryError" / "OSError"）。
//
// 与 reasonOf 分开：文案给人看，类型给 `except` 用。脚本里
// `except FileNotFoundError:` 必须真的能接住，否则库层报的错和语言层
// 抛的错就成了两套体系。
const char* exceptionTypeOf(int code);

// 把文本里的 `\n` 换成本平台换行。
//
// 这与 CPython 一样是**盲目替换**：原本就写成 `\r\n` 的内容在 Windows 上
// 会变成 `\r\r\n`。看起来像 bug，但那是 CPython 的真实行为，对齐优先于
// 「看着更合理」。
std::string toPlatformNewlines(const std::string& text);

// universal newlines：`\r\n` 与单独的 `\r` 都归一成 `\n`。
std::string normalizeNewlines(const std::string& raw);

}  // namespace fsutil
}  // namespace aipy
