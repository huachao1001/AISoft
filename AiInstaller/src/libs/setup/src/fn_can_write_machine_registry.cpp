// `setup.can_write_machine_registry()` —— 这个进程能不能写 HKLM。
//
// ── 为什么脚本需要它，而不是用 is_elevated() ──
//
// 「全机安装」的前提是能写 HKLM（卸载项在 `HKLM\...\Uninstall`，系统集成
// 也可能要写 `HKLM\Software\Classes`）。`is_elevated()` 回答的是「令牌是否
// 提权」，两者不完全等价：
//
//   * `EnableLUA=0` 的机器上，普通进程的令牌也是 elevated；
//   * UAC 开启、带着管理员组的 medium 进程写 HKLM 也会成功。
//
// 安装器只在**开始装之前**问一次，答「不能」就整场拒绝，不留下装了一半的
// 目录。判据必须是真的能写，所以这里实际写一次探针键。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

namespace {

aipy::Value canWriteMachineRegistryImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::setup::canWriteMachineRegistry());
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, can_write_machine_registry,
                    canWriteMachineRegistryImpl);
