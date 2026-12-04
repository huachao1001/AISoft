// `os.filedialog.reveal(path)` —— 在资源管理器里打开所在目录并选中它。
//
// 返回 True / False（不是「失败返回 None」那一套）：它是一个动作，「做成了」
// 与「没做成」都是确定的答案，没有「用户取消」这种第三种状态。
//
// ── 为什么不是「打开这个文件」 ──
//
// `ShellExecuteW(path, "open", ...)` 是「用默认程序打开它」，那是另一个需求。
// 这里要的是「让用户看见这个文件在哪」——程序刚在临时目录里产出一个压缩包，
// 用户下一步是把它拖走或者改名。所以走 `SHOpenFolderAndSelectItems`：打开
// 父目录并把目标高亮。
//
// ── 为什么参数是文件而不是目录也行 ──
//
// 同一个 API 对目录同样有效：它打开父目录并选中那个文件夹。这样「导出的文件」
// 与「导出的目录」不需要两个函数。
#include "filedialog.h"

#include <string>

#if defined(_WIN32)
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace {

aipy::Value revealImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
#if defined(_WIN32)
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value(false);

  const std::wstring wide = aipy::filedialog::toWide(path);
  if (wide.empty()) return aipy::Value(false);

  // 路径 → ITEMIDLIST。失败只可能是路径不存在或格式不认识，两种都是
  // 「定位不到」，对调用方就是 False。
  PIDLIST_ABSOLUTE item = nullptr;
  if (FAILED(SHParseDisplayName(wide.c_str(), nullptr, &item, 0, nullptr))) {
    return aipy::Value(false);
  }
  const HRESULT result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
  // `SHParseDisplayName` 给的是 `CoTaskMemAlloc` 的内存，必须配对应的释放。
  // 换 `free` 会在堆上混用两套分配器。
  CoTaskMemFree(item);
  return aipy::Value(SUCCEEDED(result));
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", reveal, revealImpl);
