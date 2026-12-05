// `os.dll`：加载本机共享库，按名字取函数，并按**固定签名**调用它。
//
// ── 为什么叫 os.dll ──
//
// 它和 os.tray / os.fileassoc / os.shellmenu 同一族：都在跟操作系统打交道。
// 名字里的 dll 不影响跨平台——扩展名由本库按平台补（Windows `.dll`、
// Linux `.so`、macOS `.dylib`），脚本始终写 `os.dll.load("AiZipKernel")`。
//
// ── 为什么不做 ctypes 那样的通用 FFI ──
//
// 通用 FFI 要一套类型编码（argtypes / restype / 结构体布局）。写错一个参数
// 类型不会抛异常，而是**整个进程崩掉**——这与本项目「失败用返回值表示」
// 的库层约定正面冲突，脚本里也没有任何办法验证。
//
// 所以只支持一组够用且不会写错的签名，按类型字母串起来：
//
//   i  int / 指针 / 任意整数（统一按 64 位整数寄存器传）
//   w  宽字符串（wchar_t*，只进不出）
//   p  出参（脚本给一个 box，被调库往里写 8 字节）
//
// 例：`aizip_open(path, password, &outArchive)` 的签名是 "wwp"，返回 "i"。
//
// ── 返回值 ──
//
// 只有三种：整数（i / q）、宽字符串（w）、空（v）。宽字符串由**被调库**
// 持有，本库读到后立刻复制成 AiPy 字符串，不假设它活多久。
//
// ── 为什么没有浮点 ──
//
// 目标库（AiZipKernel 这类扁平 C ABI）的参数与返回全是整型、指针、宽字符
// 串。真需要时再加 'd' 分派：一条用不上的路径只会成为没人测过的崩溃点。
#pragma once

#include <string>
#include <vector>

namespace aipy {
namespace os_dll {

void* LoadLibraryFile(const std::string& utf8Name);

// 关闭库。句柄无效时返回 false。
bool CloseLibrary(void* handle);

// 取函数地址。失败返回 nullptr（原因见 LastError）。
void* FindSymbol(void* handle, const std::string& name);

// ── 库级错误 ──
//
// 脚本侧一次只做一件事（加载 → 取函数 → 调用），失败后紧接着问一句「为什么」
// 是最自然的读法。绑进每个返回值要么让每次调用都返回 (值, 错误) 两元组
// （本语言没有这个习惯），要么让脚本去解析一段文本。
void SetLastError(const std::string& message);
const std::string& LastError();

// ── 调用 ──
//
// 一个参数槽。kind 决定用哪个字段：
//   'i'  整数（含句柄、任何 ≤64 位整型）
//   'w'  宽字符串（UTF-8 → wchar_t*）
//   'p'  出参 box（box 编号 → 那块存储的地址）
//   'a'  宽字符串数组（UTF-8 列表 → wchar_t* const*）
//   'I'  整数数组（整数列表 → const int*）
struct Argument {
  char kind = 'i';
  long long integer = 0;
  void* pointer = nullptr;
  std::string text;
  std::vector<std::string> items;  // 'a' 用
  std::vector<long long> numbers;  // 'I' 用
};

struct CallResult {
  bool ok = false;
  long long integer = 0;  // 返回类型为 i / q 时有效（i 已按 32 位有符号归一）
  std::string text;       // 返回类型为 w 时有效
};

// signature 的每个字符对应一个实参，长度必须与 arguments.size() 相等。
// returnKind：'i' 按 C 的 int（32 位有符号）解读，'q' 按 64 位整数，
// 'w' 宽字符串，'v' 无返回值。被调方声明 `int f()` 时必须用 'i'——用 'q'
// 会把取消/失败返回的 -2、-1 读成 4294967294、4294967295。
// 失败时 result.ok 为 false，原因写进 LastError。
CallResult Call(void* address, char returnKind, const char* signature,
                std::vector<Argument>& arguments);

// ── 出参 box ──
//
// 脚本无法持有内存地址，所以「被调库写入一个句柄」这件事包成三步：
//   id = os.dll.new_box()     分配一块 8 字节存储
//   ... 把 id 作为 'p' 参数传进去 ...
//   os.dll.box_int(id)        读回那 8 字节（当作整数/句柄）
//   os.dll.free_box(id)       释放
// 分配与释放全在库内，脚本不会漏也不会重复释放。
int NewBox();
void* BoxStorage(int id);
void FreeBox(int id);

// 读回 box 里的 8 字节。box 不存在时返回 0。
long long BoxInt(int id);

// ── 命名互斥体 ──
//
// 单实例保护：`AcquireMutex("AiZip.Instance")` 返回 1 表示「我是第一个」，
// 0 表示「已经有一个在跑」。这是进程级同步，与具体能力无关，所以放这里
// 而不是某个应用自己的原生层。
//
// 句柄由库持有到进程退出：提前关闭会让下一个实例以为没人持有。
// 名字在系统范围内是全局的（不带 `Local\` / `Global\` 前缀时限定在当前
// 会话），跨会话的单实例需要脚本自己写前缀。
int AcquireMutex(const std::string& name);
// 显式释放。只在「确定之后不再需要保护」时调（比如收集窗口结束）。
bool ReleaseMutex(const std::string& name);

}  // namespace os_dll
}  // namespace aipy
