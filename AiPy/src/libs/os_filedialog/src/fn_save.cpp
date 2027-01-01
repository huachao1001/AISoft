// `os.filedialog.save(title, filters, start_dir, name)` —— 选保存位置。
//
// 返回：一串路径；取消时是 None。
//
// ── 为什么要有 `name` 这个参数，而不是把默认名塞进 `start_dir` ──
//
// 对话框的「文件名」框有两件事：初始目录与初始文件名。合并成一个参数就得
// 靠「末尾有没有扩展名」去猜，而目录名可以是 `docs.v2` 这种东西——猜错的
// 症状是「打开保存框时文件名框里填的是一个目录名」。
//
// ── 为什么不像 `open` 那样要 `FOS_FILEMUSTEXIST` ──
//
// 那个文件还不存在。但要 `FOS_OVERWRITEPROMPT`：覆盖已有文件前必须问一次，
// 这是系统的规矩，也是用户唯一的机会。
#include "filedialog.h"

#include <string>

namespace {

#if defined(_WIN32)
// `name` 可能带目录（旧实现整串写进 `lpstrFile`，系统据此同时定目录与文件名）。
// 这里同样拆开：有分隔符时目录覆盖 `start_dir`、最后一段作文件名。
void splitSuggested(const std::wstring& suggested, std::wstring* folder,
                    std::wstring* name) {
  if (suggested.empty()) return;
  const std::size_t sep = suggested.find_last_of(L"\\/");
  if (sep == std::wstring::npos) {
    *name = suggested;
    return;
  }
  if (sep + 1 >= suggested.size()) {
    *name = suggested;
    return;
  }
  *folder = suggested.substr(0, sep + 1);
  *name = suggested.substr(sep + 1);
}
#endif

aipy::Value saveImpl(const aipy::Value* args, int count) {
  if (count < 4) return aipy::Value();
#if defined(_WIN32)
  using namespace aipy::filedialog;
  using Microsoft::WRL::ComPtr;

  const std::wstring title = toWide(args[0].toString());
  const FilterList filters = buildFilters(args[1]);
  std::wstring startDir = toWide(args[2].toString());
  const std::wstring suggested = toWide(args[3].toString());
  std::wstring fileName;
  splitSuggested(suggested, &startDir, &fileName);

  ComScope com;
  if (!com.ok()) return aipy::Value();

  ComPtr<IFileSaveDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) {
    return aipy::Value();
  }

  applyCommon(dialog.Get(), title, startDir,
              FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST |
                  FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
  applyFilters(dialog.Get(), filters);
  if (!fileName.empty()) dialog->SetFileName(fileName.c_str());

  if (!showDialog(dialog.Get())) return aipy::Value();
  return singleResult(dialog.Get());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", save, saveImpl);
