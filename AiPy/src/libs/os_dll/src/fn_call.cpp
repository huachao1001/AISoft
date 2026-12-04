// `os.dll.call(address, signature, returnKind, args)` —— 按签名调用一个 C 函数。
//
// ── 为什么 args 是一个 list ──
//
// 扩展调用最多 8 个实参（VM 的限制），而「被调函数要几个参数」是运行期才
// 知道的。把实参收进一个 list 就能让一个导出函数覆盖任意形态的 C 函数，
// 同时签名里的字符数直接对上是第几个实参——两件事一一对应，不必再记位置。
//
// ── 签名与实参对应关系 ──
//
//   'i'  整数（含指针、句柄、任何 ≤64 位的整型）
//   'w'  宽字符串（脚本给 UTF-8 文本，调用时转 wchar_t*）
//   'p'  出参 box（脚本给 box 编号，库把它换成存储地址）
//
// 例：`os.dll.call(open, "wwp", "i", [path, pwd, box])`
//
// ── 返回值 ──
//
// 返回类型 "i"/"q" 给整数，"w" 给字符串，"v" 给 None。失败给 None，
// 原因见 `os.dll.error()`。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

#include <cstdint>
#include <string>
#include <vector>

namespace {

aipy::Value callImpl(const aipy::Value* args, int count) {
  if (count < 4) {
    aipy::os_dll::SetLastError("call: expected (address, signature, returnKind, args)");
    return aipy::Value();
  }

  auto* address = reinterpret_cast<void*>(static_cast<std::intptr_t>(args[0].toInt()));
  const std::string signature = args[1].toString();
  const std::string returnKindText = args[2].toString();
  if (returnKindText.size() != 1) {
    aipy::os_dll::SetLastError("call: returnKind must be one of i/q/w/v");
    return aipy::Value();
  }
  const char returnKind = returnKindText[0];
  if (returnKind != 'i' && returnKind != 'q' && returnKind != 'w' && returnKind != 'v') {
    aipy::os_dll::SetLastError(std::string("call: unsupported returnKind '") + returnKind + "'");
    return aipy::Value();
  }

  if (!args[3].isSequence()) {
    aipy::os_dll::SetLastError("call: the fourth argument must be a list");
    return aipy::Value();
  }
  const aipy::List& values = args[3].asList();
  if (signature.size() != values.size()) {
    aipy::os_dll::SetLastError("call: signature declares " + std::to_string(signature.size()) +
                              " arguments but " + std::to_string(values.size()) + " were given");
    return aipy::Value();
  }

  // 逐个按签名解释实参。签名与实参个数在一处校验过，这里可以放心对齐。
  std::vector<aipy::os_dll::Argument> arguments;
  arguments.reserve(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    aipy::os_dll::Argument argument;
    const char kind = signature[i];
    if (kind == 'w') {
      argument.kind = 'w';
      argument.text = values[i].toString();
    } else if (kind == 'a') {
      // 字符串数组：传给接受 `const wchar_t* const*` 的函数（比如
      // 「压这几个路径」）。列表里每项都按 UTF-8 转宽字符。
      if (!values[i].isSequence()) {
        aipy::os_dll::SetLastError("call: argument " + std::to_string(i) +
                                  " is declared 'a' but is not a list");
        return aipy::Value();
      }
      argument.kind = 'a';
      for (const aipy::Value& item : values[i].asList()) {
        argument.items.push_back(item.toString());
      }
    } else if (kind == 'I') {
      // 整数数组：传给接受 `const int*` 的函数（比如「解压这几个下标」）。
      if (!values[i].isSequence()) {
        aipy::os_dll::SetLastError("call: argument " + std::to_string(i) +
                                  " is declared 'I' but is not a list");
        return aipy::Value();
      }
      argument.kind = 'I';
      for (const aipy::Value& item : values[i].asList()) {
        argument.numbers.push_back(item.toInt());
      }
    } else if (kind == 'p') {
      // 实参给的是 box 编号；换成那块存储的地址。
      const int boxId = static_cast<int>(values[i].toInt());
      void* storage = aipy::os_dll::BoxStorage(boxId);
      if (storage == nullptr) {
        aipy::os_dll::SetLastError("call: no such box: " + std::to_string(boxId) +
                                  " (argument " + std::to_string(i) + " of " +
                                  std::to_string(values.size()) + ", signature '" +
                                  signature + "')");
        return aipy::Value();
      }
      argument.kind = 'p';
      argument.pointer = storage;
    } else {
      argument.kind = 'i';
      argument.integer = values[i].toInt();
    }
    arguments.push_back(std::move(argument));
  }

  const aipy::os_dll::CallResult result =
      aipy::os_dll::Call(address, returnKind, signature.c_str(), arguments);
  if (!result.ok) return aipy::Value();
  if (returnKind == 'w') return aipy::Value(result.text);
  if (returnKind == 'v') return aipy::Value();
  return aipy::Value(result.integer);
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", call, callImpl);
