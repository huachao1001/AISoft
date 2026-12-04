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
// ── 为什么不像 `open` 那样要 `OFN_FILEMUSTEXIST` ──
//
// 那个文件还不存在。但要 `OFN_OVERWRITEPROMPT`：覆盖已有文件前必须问一次，
// 这是系统的规矩，也是用户唯一的机会。
#include "filedialog.h"

#include <string>
#include <vector>

namespace {

aipy::Value saveImpl(const aipy::Value* args, int count) {
  if (count < 4) return aipy::Value();
#if defined(_WIN32)
  const std::wstring title = aipy::filedialog::toWide(args[0].toString());
  const std::wstring filters = aipy::filedialog::buildFilterString(args[1]);
  const std::wstring startDir = aipy::filedialog::toWide(args[2].toString());
  const std::wstring suggested = aipy::filedialog::toWide(args[3].toString());

  std::vector<wchar_t> buffer(aipy::filedialog::kPathBufferChars, L'\0');
  if (!suggested.empty()) {
    const std::size_t copy =
        suggested.size() < aipy::filedialog::kPathBufferChars - 1
            ? suggested.size()
            : aipy::filedialog::kPathBufferChars - 1;
    std::wmemcpy(buffer.data(), suggested.c_str(), copy);
    buffer[copy] = L'\0';
  }

  OPENFILENAMEW ofn{};
  aipy::filedialog::fillCommon(&ofn, title, startDir);
  ofn.lpstrFilter = filters.c_str();
  ofn.lpstrFile = buffer.data();
  ofn.nMaxFile = aipy::filedialog::kPathBufferChars;
  ofn.Flags |= OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

  if (!GetSaveFileNameW(&ofn)) return aipy::Value();
  return aipy::filedialog::singleResult(buffer.data());
#else
  return aipy::Value();
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_filedialog, "os.filedialog", save, saveImpl);
