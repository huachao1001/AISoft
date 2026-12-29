// `os.filedialog.folder(title, start_dir)` —— 选一个目录。
//
// 返回：一串路径；取消时是 None。
//
// 0x00200000 在 Windows SDK 里是 OFN_LONGNAMES。文件对话框默认会进入
// 目录而不会返回目录路径，所以要区分「双击进入」与「按钮确认」。
#include "filedialog.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <commctrl.h>
#include <dlgs.h>
#pragma comment(lib, "comctl32.lib")
#endif

namespace {

#if defined(_WIN32)
bool isDirectory(const std::wstring& path) {
  const DWORD attrs = GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring folderChoice(HWND dialog) {
  std::vector<wchar_t> buffer(aipy::filedialog::kPathBufferChars);
  const int length = CommDlg_OpenSave_GetFolderPathW(dialog, buffer.data(), buffer.size());
  if (length <= 0 || length > static_cast<int>(buffer.size())) return {};
  std::wstring path(buffer.data());
  // 直接粘贴的绝对路径、相对目录名都交给系统对话框解析。
  const int typed = CommDlg_OpenSave_GetSpecW(dialog, buffer.data(), buffer.size());
  if (typed > 1 && buffer.front() != L'\0') {
    const int full = CommDlg_OpenSave_GetFilePathW(dialog, buffer.data(), buffer.size());
    if (full <= 0 || full > static_cast<int>(buffer.size())) return {};
    return buffer.data();
  }
  // 资源管理器单击文件夹不会回填文件名。没有选中子目录时才选当前层。
  HWND shell = GetDlgItem(dialog, lst2);
  HWND list = shell ? FindWindowExW(shell, nullptr, WC_LISTVIEWW, nullptr) : nullptr;
  if (list) {
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (row >= 0) {
      LVITEMW item{};
      item.pszText = buffer.data();
      item.cchTextMax = static_cast<int>(buffer.size());
      if (!SendMessageW(list, LVM_GETITEMTEXTW, row, reinterpret_cast<LPARAM>(&item))) return {};
      if (!path.empty() && path.back() != L'\\') path += L'\\';
      path += buffer.data();
    }
  }
  return path;
}

LRESULT CALLBACK folderCommand(HWND dialog, UINT message, WPARAM wp, LPARAM lp,
                               UINT_PTR id, DWORD_PTR data) {
  if (message == WM_COMMAND && LOWORD(wp) == IDOK &&
      reinterpret_cast<HWND>(lp) == GetDlgItem(dialog, IDOK)) {
    const std::wstring path = folderChoice(dialog);
    if (isDirectory(path)) {
      *reinterpret_cast<std::wstring*>(data) = path;
      // 让公共对话框正常清理资源，结果由调用方单独取走。
      PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
      return 0;
    }
  }
  if (message == WM_NCDESTROY) RemoveWindowSubclass(dialog, folderCommand, id);
  return DefSubclassProc(dialog, message, wp, lp);
}

UINT_PTR CALLBACK folderHook(HWND child, UINT message, WPARAM, LPARAM lp) {
  if (message != WM_NOTIFY) return 0;
  const auto* notice = reinterpret_cast<const OFNOTIFYW*>(lp);
  if (notice->hdr.code == CDN_INITDONE) {
    HWND dialog = GetParent(child);
    SetDlgItemTextW(dialog, IDOK, L"选择文件夹");
    SetDlgItemTextW(dialog, stc3, L"文件夹(&N):");
    CommDlg_OpenSave_HideControl(dialog, stc2);
    CommDlg_OpenSave_HideControl(dialog, cmb1);
    SetWindowSubclass(dialog, folderCommand, 1, notice->lpOFN->lCustData);
  }
  return 0;
}
#endif

aipy::Value folderImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value();
#if defined(_WIN32)
  const std::wstring title = aipy::filedialog::toWide(args[0].toString());
  const std::wstring startDir = aipy::filedialog::toWide(args[1].toString());

  std::vector<wchar_t> buffer(aipy::filedialog::kPathBufferChars, L'\0');
  OPENFILENAMEW ofn{};
  aipy::filedialog::fillCommon(&ofn, title, startDir);
  ofn.lpstrFile = buffer.data();
  ofn.nMaxFile = aipy::filedialog::kPathBufferChars;
  std::wstring selected;
  // 文件名不能含竖线，目录不受文件类型过滤器限制。
  ofn.lpstrFilter = L"文件夹\0*|\0";
  ofn.Flags |= OFN_PATHMUSTEXIST | OFN_ENABLEHOOK | OFN_ENABLESIZING | OFN_HIDEREADONLY;
  ofn.lpfnHook = folderHook;
  ofn.lCustData = reinterpret_cast<LPARAM>(&selected);
  GetOpenFileNameW(&ofn);
  return aipy::filedialog::singleResult(selected.c_str());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", folder, folderImpl);
