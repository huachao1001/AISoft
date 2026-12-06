// `os.dll` 测试的夹具：一个最小的扁平 C ABI 共享库。
//
// ── 为什么自己造一个，而不是借别的产品的 DLL ──
//
// 这条测试要证明的是「`os.dll` 的签名规则能接上真实的目标库」：`int` 返回、
// `wchar_t*` 出参、`void*` 句柄、负 int 原样读回。它以前借的是
// `AiZipKernel.dll`——那是另一个仓库的产物，而那个内核后来静态链进了
// `archive7z`，DLL 不再存在。于是这条测试变成「找不到夹具就失败」，而它
// 验的东西与 AiZip 一点关系都没有。
//
// 夹具放在本项目里，判据就只依赖**本项目的构建**：
//
//   * `probe_version`      返回 `const wchar_t*`（验 'w' 返回类型）
//   * `probe_is_archive_path` 收一个宽字符串、返回 int（验 "w" 实参）
//   * `probe_open`         `int(const wchar_t*, const wchar_t*, void**)`
//                          （验 box 出参：脚本先 'i' 看状态，再从 box 读指针）
//   * `probe_entry_count`  `int(void*)`（验句柄原样带回去）
//   * `probe_compress_step` `int(void*, unsigned long long*, unsigned long long*)`
//                          空会话返回 -1（验负 int 不被零扩展成 4294967295）
//
// ── 为什么名字不叫 aizip_ ──
//
// 叫 aizip_ 会让人以为它还是那个内核，而下次有人要找「内核的 DLL」时会先
// 到这里来。夹具的名字要自己说明身份。
#include <windows.h>

#include <cstdio>
#include <cwchar>

namespace {

// 句柄指向的东西：只需要回答「有几个条目」。
struct FakeArchive {
  int entryCount;
};

constexpr int kFakeEntryCount = 4;

}  // namespace

extern "C" {

// 返回宽字符串。调用方不该释放它（库内部静态存储）。
__declspec(dllexport) const wchar_t* probe_version(void) {
  return L"1.0.0";
}

// 收一个宽字符串。判据只看扩展名，不读文件——这一条验的是实参转换。
__declspec(dllexport) int probe_is_archive_path(const wchar_t* path) {
  if (path == nullptr) return 0;
  const wchar_t* dot = std::wcsrchr(path, L'.');
  if (dot == nullptr) return 0;
  if (_wcsicmp(dot, L".zip") == 0) return 1;
  if (_wcsicmp(dot, L".7z") == 0) return 1;
  return 0;
}

// 出参形态：`int f(..., void** out)`。文件存在就给一个句柄。
__declspec(dllexport) int probe_open(const wchar_t* path,
                                     const wchar_t* password, void** out) {
  (void)password;
  if (path == nullptr || out == nullptr) return 0;
  const DWORD attr = ::GetFileAttributesW(path);
  if (attr == INVALID_FILE_ATTRIBUTES) return 0;
  *out = new FakeArchive{kFakeEntryCount};
  return 1;
}

__declspec(dllexport) void probe_close(void* archive) {
  delete static_cast<FakeArchive*>(archive);
}

__declspec(dllexport) int probe_entry_count(void* archive) {
  if (archive == nullptr) return 0;
  return static_cast<FakeArchive*>(archive)->entryCount;
}

// ── 负 int 的那一条 ──
//
// 第一句就是「会话为空 → return -1」，不碰任何出参指针。所以它能**确定**
// 返回一个负的 C `int`，而调用方按 64 位函数指针去接时会读成 4294967295。
// 这正是「压缩取消被当成失败」的根因（取消是 -2）。
__declspec(dllexport) int probe_compress_step(void* session,
                                              unsigned long long* outDone,
                                              unsigned long long* outTotal) {
  if (session == nullptr) return -1;
  if (outDone != nullptr) *outDone = 0;
  if (outTotal != nullptr) *outTotal = 0;
  return 0;
}

// 造夹具包：写一个文件进去，再走「begin → step → end」把它读到计数。
//
// 这条路径要在**脚本经 os.dll 调用**时成立，所以整段是三个导出函数：
// `begin` 建会话（这里就是写文件）、`step` 推进一步、`end` 收尾。
__declspec(dllexport) int probe_compress_begin(const wchar_t* const* sources,
                                               int count, const wchar_t* path,
                                               const wchar_t* password,
                                               void** out) {
  (void)password;
  if (sources == nullptr || count < 1 || path == nullptr || out == nullptr) {
    return 0;
  }
  FILE* file = nullptr;
  if (_wfopen_s(&file, path, L"wb") != 0 || file == nullptr) return 0;
  const char marker[] = "aipy-dll-probe";
  std::fwrite(marker, 1, sizeof(marker), file);
  std::fclose(file);
  *out = new FakeArchive{count};
  return 1;
}

__declspec(dllexport) void probe_compress_end(void* session) {
  delete static_cast<FakeArchive*>(session);
}

}  // extern "C"
