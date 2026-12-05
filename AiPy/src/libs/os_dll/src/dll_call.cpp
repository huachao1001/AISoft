// 按签名调用一个 C 函数。
//
// ── 为什么不用 libffi ──
//
// libffi 是约 20 万行的外部依赖，而这里只需要「最多 8 个整数/指针参数」这
// 一种形状。用 C++ 模板把参数个数在编译期展开，ABI 由编译器自己生成——比
// 自己拼寄存器安全得多，也省掉一个依赖。
//
// ── 为什么没有浮点 ──
//
// 本库只服务于「扁平 C ABI」的原生库（如 AiZipKernel），它们的参数与返回
// 全是整型、指针、宽字符串。真需要浮点时再加 'd' 分派，那之前不预留——
// 一条用不上的路径只会成为没人测过的崩溃点。
//
// ── 为什么整数槽能同时装 int 与指针 ──
//
// x64 的整数与指针都走同一组通用寄存器，实参宽度由**被调方**的形参类型
// 决定。所以统一按 64 位整数传：被调方读低 32 位就是 int，读整个寄存器
// 就是指针。这也是 Windows x64 与 SysV x64 都成立的原因，本文件因此不需要
// 任何平台判断。
#include "aipy/os_dll/dll.h"

#include "aipy/fsutil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace os_dll {
namespace {

// 统一的函数指针形状：返回 64 位整数，参数全是 64 位整数。
// 'v'（无返回值）与 'w'（宽字符串）也用这个形状调，区别只在怎么解读结果：
//   - 'v'：忽略返回值
//   - 'w'：返回值当作 wchar_t* 复制成字符串
//   - 'i' / 'q'：返回值当作整数
using RawFn0 = long long (*)();
using RawFn1 = long long (*)(long long);
using RawFn2 = long long (*)(long long, long long);
using RawFn3 = long long (*)(long long, long long, long long);
using RawFn4 = long long (*)(long long, long long, long long, long long);
using RawFn5 = long long (*)(long long, long long, long long, long long, long long);
using RawFn6 = long long (*)(long long, long long, long long, long long, long long,
                             long long);
using RawFn7 = long long (*)(long long, long long, long long, long long, long long,
                             long long, long long);
using RawFn8 = long long (*)(long long, long long, long long, long long, long long,
                             long long, long long, long long);

// 签名只允许这些字符；解析前先校验，避免脚本传错时按错误布局调用。
bool ValidSignature(const char* sig) {
  for (int i = 0; sig[i] != '\0'; ++i) {
    const char c = sig[i];
    if (c != 'i' && c != 'w' && c != 'p' && c != 'a' && c != 'I') {
      SetLastError(std::string("call: unsupported argument type '") + c + "' in signature");
      return false;
    }
  }
  return true;
}

}  // namespace

CallResult Call(void* address, char returnKind, const char* signature,
                std::vector<Argument>& arguments) {
  CallResult result;
  if (address == nullptr) {
    SetLastError("call: function address is null");
    return result;
  }
  if (!ValidSignature(signature)) return result;

  const int count = static_cast<int>(arguments.size());
  if (count > 8) {
    SetLastError("call: too many arguments (max 8)");
    return result;
  }
  // 签名长度必须与实参个数一致：不一致说明脚本传的参数与它声明的签名对不上，
  // 继续调用就是拿错误布局去撞机器码。
  int declared = 0;
  while (signature[declared] != '\0') ++declared;
  if (declared != count) {
    SetLastError("call: signature declares " + std::to_string(declared) +
                 " arguments but " + std::to_string(count) + " were given");
    return result;
  }


  // 宽字符串参数要转成 wchar_t*，且必须活到调用返回，所以先把所有转换结果
  // 放进一个池里；池的析构（函数返回时）才释放。
  // 'a'（字符串数组）也要一份自己的缓冲：指针数组本身，以及它指向的每个
  // 字符串。两层都必须活过调用。
  std::vector<std::wstring> widePool;
  std::vector<std::vector<std::wstring>> arrayPool;
  std::vector<std::vector<long long>> arrayPointers;
  widePool.reserve(static_cast<size_t>(count));
  for (const Argument& argument : arguments) {
    if (argument.kind == 'w') {
      widePool.push_back(fsutil::toNativePath(argument.text));
    } else if (argument.kind == 'a') {
      std::vector<std::wstring> converted;
      converted.reserve(argument.items.size());
      for (const std::string& item : argument.items) {
        converted.push_back(fsutil::toNativePath(item));
      }
      arrayPool.push_back(std::move(converted));
    }
  }

  // 数组参数要在字符串落位之后才建表：元素地址还不稳定时不能取指针。
  arrayPointers.resize(arrayPool.size());
  for (size_t i = 0; i < arrayPool.size(); ++i) {
    arrayPointers[i].reserve(arrayPool[i].size() + 1);
    for (const std::wstring& text : arrayPool[i]) {
      arrayPointers[i].push_back(reinterpret_cast<long long>(text.c_str()));
    }
    // 空数组也要给一个非空指针：C 侧对 null 与「零个元素」的解读不一定一致。
    arrayPointers[i].push_back(0);
  }

  // 整数数组：C 侧按 const int* 读，所以每个元素必须占 4 字节。
  // 这里先按 int 收窄，再交出那块缓冲的首地址。
  std::vector<std::vector<int>> numberPool;
  for (const Argument& argument : arguments) {
    if (argument.kind == 'I') {
      std::vector<int> converted;
      converted.reserve(argument.numbers.size());
      for (long long value : argument.numbers) converted.push_back(static_cast<int>(value));
      numberPool.push_back(std::move(converted));
    }
  }

  // 逐个槽填实参：'w' 用池里的宽字符串指针，'p' 用 box 存储地址，
  // 'a' 用指针表，'I' 用整数数组，'i' 用整数值。
  long long slots[8] = {};
  size_t wideIndex = 0;
  size_t arrayIndex = 0;
  size_t numberIndex = 0;
  for (int i = 0; i < count; ++i) {
    const Argument& argument = arguments[static_cast<size_t>(i)];
    if (argument.kind == 'w') {
      slots[i] = reinterpret_cast<long long>(widePool[wideIndex].c_str());
      ++wideIndex;
    } else if (argument.kind == 'a') {
      slots[i] = reinterpret_cast<long long>(arrayPointers[arrayIndex].data());
      ++arrayIndex;
    } else if (argument.kind == 'I') {
      slots[i] = reinterpret_cast<long long>(numberPool[numberIndex].data());
      ++numberIndex;
    } else if (argument.kind == 'p') {
      slots[i] = reinterpret_cast<long long>(argument.pointer);
    } else {
      slots[i] = argument.integer;
    }
  }

  long long raw = 0;
  switch (count) {
    case 0:
      raw = reinterpret_cast<RawFn0>(address)();
      break;
    case 1:
      raw = reinterpret_cast<RawFn1>(address)(slots[0]);
      break;
    case 2:
      raw = reinterpret_cast<RawFn2>(address)(slots[0], slots[1]);
      break;
    case 3:
      raw = reinterpret_cast<RawFn3>(address)(slots[0], slots[1], slots[2]);
      break;
    case 4:
      raw = reinterpret_cast<RawFn4>(address)(slots[0], slots[1], slots[2], slots[3]);
      break;
    case 5:
      raw = reinterpret_cast<RawFn5>(address)(slots[0], slots[1], slots[2], slots[3],
                                             slots[4]);
      break;
    case 6:
      raw = reinterpret_cast<RawFn6>(address)(slots[0], slots[1], slots[2], slots[3],
                                             slots[4], slots[5]);
      break;
    case 7:
      raw = reinterpret_cast<RawFn7>(address)(slots[0], slots[1], slots[2], slots[3],
                                             slots[4], slots[5], slots[6]);
      break;
    default:
      raw = reinterpret_cast<RawFn8>(address)(slots[0], slots[1], slots[2], slots[3],
                                             slots[4], slots[5], slots[6], slots[7]);
      break;
  }

  result.ok = true;
  if (returnKind == 'w') {
    // 被调库持有的宽字符串：读一次就复制，不假设它活多久。
    const wchar_t* text = reinterpret_cast<const wchar_t*>(raw);
    result.text = text != nullptr ? fsutil::toNativeUtf8(text) : std::string();
  } else if (returnKind == 'i') {
    // ── 'i' 是 C 的 int，必须按 32 位有符号解读 ──
    //
    // 被调方声明 `int f(...)` 时只写 EAX，高 32 位是调用约定留下的垃圾/零。
    // 这里用 64 位函数指针去接，取消/失败返回的 -1、-2 会变成 4294967295、
    // 4294967294。症状在调用方：`step` 的 -2（取消）被判成「未知状态」，
    // 于是一次正常的取消显示成「压缩失败」——而错误文本是空的，因为内核
    // 根本没报错。
    //
    // 'q' 才是真正的 64 位整数。指针/句柄要完整 64 位时用 'q'。
    result.integer = static_cast<long long>(static_cast<std::int32_t>(raw));
  } else if (returnKind == 'q') {
    result.integer = raw;
  }
  // 'v'：什么都不取。
  return result;
}

}  // namespace os_dll
}  // namespace aipy
