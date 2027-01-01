// `os.filedialog.folder(title, start_dir)` —— 选一个目录。
//
// 返回：一串路径；取消时是 None。
//
// 用 `IFileOpenDialog` + `FOS_PICKFOLDERS`：这是资源管理器风格的现代目录
// 选择框，点一下目录是「进入」而不是旧式 `SHBrowseForFolder` 的树状框。
// 不再需要子类化公共对话框去拦截「选择文件夹」按钮。
#include "filedialog.h"

#include <string>

namespace {

aipy::Value folderImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value();
#if defined(_WIN32)
  using namespace aipy::filedialog;
  using Microsoft::WRL::ComPtr;

  const std::wstring title = toWide(args[0].toString());
  const std::wstring startDir = toWide(args[1].toString());

  ComScope com;
  if (!com.ok()) return aipy::Value();

  ComPtr<IFileOpenDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) {
    return aipy::Value();
  }

  applyCommon(dialog.Get(), title, startDir,
              FOS_PICKFOLDERS | FOS_PATHMUSTEXIST |
                  FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);

  if (!showDialog(dialog.Get())) return aipy::Value();
  return singleResult(dialog.Get());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", folder, folderImpl);
