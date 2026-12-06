// 共用工具的实现。
//
// ── 为什么单独一个编译单元而不是塞进每个 fn_*.cpp ──
//
// 这些函数只服务本库，不在脚本 API 面上，所以它们的抽取粒度不影响
// 「按需链接精确到函数」——那一条管的是 `AIPY_PYLIB_FUNCTION` 注册项。
// 反过来，抄进每个 fn_*.cpp 会让「宽字符串怎么转」有六份实现。
#include "support.h"

#include "aipy/archive7z/kernel.h"

#include <cstdint>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace aipy {
namespace archive7z {

std::wstring widen(const std::string& text) {
  if (text.empty()) return std::wstring();
#if defined(_WIN32)
  const int needed = ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()),
                                           nullptr, 0);
  if (needed <= 0) return std::wstring();
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  if (::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                            static_cast<int>(text.size()), &out[0],
                            needed) != needed) {
    return std::wstring();
  }
  return out;
#else
  return std::wstring();
#endif
}

std::string narrow(const wchar_t* text) {
  if (text == nullptr) return std::string();
#if defined(_WIN32)
  const int needed = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0,
                                           nullptr, nullptr);
  if (needed <= 1) return std::string();
  std::string out(static_cast<std::size_t>(needed - 1), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text, -1, &out[0], needed, nullptr,
                        nullptr);
  return out;
#else
  return std::string();
#endif
}

std::string lastError() {
  return narrow(aizip_error());
}

void* handleOf(const Value& value) {
  // 判据是 type()，不是 asObject() 返回非空：kHost 的载荷也在 heap_/host_
  // 上，直接取 asObject() 会把一个不透明指针当成 ObjectData 解引用。
  if (value.type() != Value::Type::kObject) return nullptr;
  ObjectData* data = value.asObject();
  return data != nullptr ? data->host : nullptr;
}

Value wrapHandle(void* handle, const MethodTable* table,
                 void (*destroy)(void* handle)) {
  return Value::object(handle, table, destroy);
}

StepStatus stepOnce(int (*step)(void*, unsigned long long*,
                                unsigned long long*, const wchar_t**),
                    void* session, Value* outDone, Value* outTotal,
                    Value* outCurrent) {
  unsigned long long done = 0;
  unsigned long long total = 0;
  const wchar_t* current = nullptr;

  const int status = step(session, &done, &total, &current);
  if (outDone != nullptr) *outDone = Value(static_cast<long long>(done));
  if (outTotal != nullptr) *outTotal = Value(static_cast<long long>(total));
  if (outCurrent != nullptr) *outCurrent = Value(narrow(current));

  // 1 未完 / 0 完成 / -1 出错 / -2 取消。
  //
  // `-2` 必须与「出错」分开：AiZip 踩过——`-2` 被当成 64 位读成
  // 4294967294，一次用户主动取消显示成「压缩失败」。分类只在 C++ 这一处
  // 做，脚本拿到的是语义化的字符串。
  if (status == 1) return StepStatus::kRunning;
  if (status == 0) return StepStatus::kDone;
  if (status == -2) return StepStatus::kCanceled;
  return StepStatus::kError;
}

}  // namespace archive7z
}  // namespace aipy
