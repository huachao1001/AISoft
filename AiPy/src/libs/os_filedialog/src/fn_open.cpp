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

namespace {

aipy::Value openImpl(const aipy::Value* args, int count) {
  if (count < 4) return aipy::Value();
#if defined(_WIN32)
  using namespace aipy::filedialog;
  using Microsoft::WRL::ComPtr;

  const std::wstring title = toWide(args[0].toString());
  const FilterList filters = buildFilters(args[1]);
  const std::wstring startDir = toWide(args[2].toString());
  const bool multi = args[3].toBool();

  ComScope com;
  if (!com.ok()) return aipy::Value();

  ComPtr<IFileOpenDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) {
    return aipy::Value();
  }

  DWORD flags = FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST |
                FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
  if (multi) flags |= FOS_ALLOWMULTISELECT;
  applyCommon(dialog.Get(), title, startDir, flags);
  applyFilters(dialog.Get(), filters);

  if (!showDialog(dialog.Get())) return aipy::Value();
  if (multi) return multiResult(dialog.Get());
  return singleResult(dialog.Get());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", open, openImpl);
