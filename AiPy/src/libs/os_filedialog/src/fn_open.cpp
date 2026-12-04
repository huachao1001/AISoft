// `os.filedialog.open(title, filters, start_dir, multi)` —— 选文件。
//
// 返回：单选时是一串路径；多选时是路径列表；取消时是 None。
//
// ── 为什么单选的返回类型与多选不同 ──
//
// 返回类型由「这个参数」决定而不是「这个函数」：`multi=True` 时调用方写的是
// `for p in paths`，单选时写的是 `p = path`。让单选也返回长度 1 的列表，
// 两种写法就都得先判断一次——而那个分支没有任何信息量。
//
// 参数固定四个、没有默认值：本语言不支持默认参数，少一个就报「参数不够」，
// 比静默用一个猜出来的空值好。
#include "filedialog.h"

#include <string>
#include <vector>

namespace {

aipy::Value openImpl(const aipy::Value* args, int count) {
  if (count < 4) return aipy::Value();
#if defined(_WIN32)
  const std::wstring title = aipy::filedialog::toWide(args[0].toString());
  const std::wstring filters = aipy::filedialog::buildFilterString(args[1]);
  const std::wstring startDir = aipy::filedialog::toWide(args[2].toString());
  const bool multi = args[3].toBool();

  std::vector<wchar_t> buffer(aipy::filedialog::kPathBufferChars, L'\0');
  OPENFILENAMEW ofn{};
  aipy::filedialog::fillCommon(&ofn, title, startDir);
  ofn.lpstrFilter = filters.c_str();
  ofn.lpstrFile = buffer.data();
  ofn.nMaxFile = aipy::filedialog::kPathBufferChars;
  ofn.Flags |= OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (multi) ofn.Flags |= OFN_ALLOWMULTISELECT;

  if (!GetOpenFileNameW(&ofn)) return aipy::Value();
  if (multi) return aipy::filedialog::multiResult(buffer.data());
  return aipy::filedialog::singleResult(buffer.data());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", open, openImpl);
