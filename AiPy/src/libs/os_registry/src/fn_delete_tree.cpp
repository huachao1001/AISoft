// `os.registry.delete_tree(root, key)` —— 递归删掉一个键，含键自己。
//
// 返回空串表示成功（键本来就不存在也算成功，幂等）。本库不抛异常。
//
// ── 为什么是两步 ──
//
// `RegDeleteTreeW` **只删子键与值、不删这个键自己**（文档明确写的，实测
// 也是：删完 `reg query` 仍能打开它，只是里面空了）。只调它的话，注册表里
// 留下一个空壳键，资源管理器会把它当成一条垃圾——「卸载干净了吗」这类
// 判断永远回答「没有」。
//
// 所以先递归清空，再删空壳。第二次删时键若已不存在返回
// `ERROR_FILE_NOT_FOUND`，那正是「已经删干净了」。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include "support.h"

#include <string>

namespace {

aipy::Value deleteTreeImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("os.registry.delete_tree: 需要 (root, key)");
    return aipy::Value(std::string("参数不足"));
  }
  const std::string root = args[0].toString();
  const std::string keyPath = args[1].toString();

#if defined(_WIN32)
  HKEY rootHandle = aipy::os_registry::rootKeyOf(root);
  if (rootHandle == nullptr) {
    return aipy::Value(std::string("无法识别的根键：") + root);
  }
  const aipy::fsutil::NativePath wideKey = aipy::fsutil::toNativePath(keyPath);
  if (wideKey.empty()) return aipy::Value(std::string("键路径无法解析"));

  long result = ::RegDeleteTreeW(rootHandle, wideKey.c_str());
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    return aipy::Value(aipy::os_registry::registryErrorText(result));
  }
  result = ::RegDeleteKeyW(rootHandle, wideKey.c_str());
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    return aipy::Value(aipy::os_registry::registryErrorText(result));
  }
  return aipy::Value(std::string());
#else
  return aipy::Value(std::string("注册表只在 Windows 上可用"));
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_registry, "os.registry", delete_tree, deleteTreeImpl);
