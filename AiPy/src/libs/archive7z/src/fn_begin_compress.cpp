// `archive7z.begin_compress(sources, archive_path, password="")` —— 建压缩会话。
//
// ── 为什么源是一个列表而不是单个路径 ──
//
// 资源管理器里「压缩这几个文件」是常态。内核的 `sources` 本来就是数组
// （每个源在包内的名字取它自己的 basename，目录则整个递归进去），所以
// 这一层只是把脚本的列表转成宽字符串数组。
//
// ── 为什么参数（级别 / 格式 / 分卷）不在 begin 里 ──
//
// 它们由返回的会话上的 setter 设。这样加一个参数不必改这个签名，而且
// 「先看会话建没建成、再决定设哪些参数」的写法才成立。
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"
#include "methods.h"
#include "support.h"

#include <string>
#include <vector>

namespace {

void destroyCompress(void* handle) {
  if (handle != nullptr) aizip_compress_end(handle);
}

aipy::Value beginCompressImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("archive7z.begin_compress: 需要 (sources, archive_path)");
    return aipy::Value();
  }
  if (!args[0].isList()) {
    aipy::diagnose("archive7z.begin_compress: sources 必须是列表");
    return aipy::Value();
  }

  // 宽字符串必须活到调用结束：内核只在 begin 期间读它们（它自己会复制）。
  std::vector<std::wstring> wideSources;
  std::vector<const wchar_t*> pointers;
  for (const aipy::Value& item : args[0].asList()) {
    const std::string text = item.toString();
    if (text.empty()) continue;
    wideSources.push_back(aipy::archive7z::widen(text));
  }
  if (wideSources.empty()) {
    aipy::diagnose("archive7z.begin_compress: 没有可压缩的源");
    return aipy::Value();
  }
  // reserve 过再做第二遍：vector 扩容会让已取到的 c_str() 失效。
  pointers.reserve(wideSources.size());
  for (const std::wstring& text : wideSources) pointers.push_back(text.c_str());

  const std::string archivePath = args[1].toString();
  const std::wstring wideArchive = aipy::archive7z::widen(archivePath);
  if (wideArchive.empty()) {
    aipy::diagnose("archive7z.begin_compress: 输出路径为空");
    return aipy::Value();
  }
  const std::string password =
      count >= 3 ? args[2].toString() : std::string();
  const std::wstring widePassword = aipy::archive7z::widen(password);

  void* session = nullptr;
  const int ok = aizip_compress_begin(
      pointers.data(), static_cast<int>(pointers.size()), wideArchive.c_str(),
      widePassword.c_str(), &session);
  if (ok != 1 || session == nullptr) {
    aipy::diagnose("archive7z.begin_compress: " + aipy::archive7z::lastError());
    return aipy::Value();
  }
  return aipy::archive7z::wrapHandle(
      session, aipy::archive7z::compressMethods(), destroyCompress);
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, begin_compress, beginCompressImpl);
