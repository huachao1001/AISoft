// `os.elevated()` —— 当前进程能不能写全机注册表（HKLM）。
//
// 判据是**真的写一次**，不是「令牌是否提权」。
//
// ── 为什么令牌提权不等于能写 HKLM ──
//
// 两种情况都会让这两件事脱钩：
//
// * `EnableLUA=0` 的机器上，一个没走 `runas` 的普通进程令牌也是 elevated，
//   `TokenIsElevated` 恒为 1；
// * UAC 开启时，medium 完整性的进程虽然「不是管理员」，只要还带着管理员组
//   也照样能写 HKLM。
//
// 安装器需要的是后者（全机安装要写卸载项与系统集成），只有真写一次才有
// 确定答案。探针键写在 `HKLM\Software` 下一个固定名字，写完立刻删；删不掉
// 也无害（留一个空键）。
//
// ── 为什么不给 `is_elevated` ──
//
// 那个问题（「我提权了吗」）只在解释状态时有用，而它会诱使调用方拿它当写
// 权限判据——上面两种脱钩就是那么来的。只保留一个有确定答案的问题。
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

aipy::Value elevatedImpl(const aipy::Value*, int) {
#if defined(_WIN32)
  const wchar_t kProbe[] =
      L"Software\\AiPy\\__write_probe_do_not_use";
  HKEY key = nullptr;
  const LSTATUS created = ::RegCreateKeyExW(
      HKEY_LOCAL_MACHINE, kProbe, 0, nullptr, REG_OPTION_NON_VOLATILE,
      KEY_WRITE, nullptr, &key, nullptr);
  if (created != ERROR_SUCCESS) return aipy::Value(false);
  ::RegCloseKey(key);
  // 删不掉不改变结论（写已经成功了）。空键留着也无害。
  ::RegDeleteKeyW(HKEY_LOCAL_MACHINE, kProbe);
  return aipy::Value(true);
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, elevated, elevatedImpl);
