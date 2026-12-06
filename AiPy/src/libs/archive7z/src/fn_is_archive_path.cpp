// `archive7z.is_archive_path(path)` —— 这个路径看起来是不是压缩包。
//
// 判据是**扩展名**（内核里有 22 项表），不是「读文件头」。界面在拖放 /
// 打开之前就要知道「这值不值得尝试打开」，而读文件头对一个 4 GB 的
// 非压缩包意味着一次无谓的全盘 IO。
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "support.h"

namespace {

aipy::Value isArchivePathImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(false);
  const std::wstring wide = aipy::archive7z::widen(args[0].toString());
  if (wide.empty()) return aipy::Value(false);
  return aipy::Value(aizip_is_archive_path(wide.c_str()) != 0);
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, is_archive_path, isArchivePathImpl);
