// `os.shellmenu.component()` —— 组件是不是已经就绪。
//
// 判据是三条一起：DLL 在 exe 旁边、`InprocServer32` 指向它、`AppPath` 指向
// 当前 exe，并且挂载键指向本 CLSID。
//
// ── 为什么需要它 ──
//
// 主程序每次启动都会重跑一遍注册（用户可能把 exe 挪了位置）。全量重写要
// 几十次注册表往返 + 一次 `SHChangeNotify`，实测约 950ms。先问一句「还
// 对不对」，绝大多数启动就只花这一次读。
//
// ── 它不回答「菜单模型是不是这一份」──
//
// 那件事由 `register_component` 自己比摘要（模型没变时它当场返回，代价只是
// 一次读）。两处都判会让「模型」这个概念出现两份实现，而漏改一处的症状是
// 「改了文案、菜单没变」。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/fsutil.h"
#include "aipy/pylib.h"
#include "aipy/vm.h"

#include <string>
#include <vector>

namespace {

aipy::Value componentImpl(const aipy::Value*, int) {
  const std::vector<std::string>& args = aipy::vm::commandLine();
  if (args.empty() || args.front().empty()) return aipy::Value(false);
  const std::string exe = aipy::fsutil::absolutePath(args.front());
  const std::size_t slash = exe.find_last_of("\\/");
  if (slash == std::string::npos) return aipy::Value(false);
  const std::string dll =
      exe.substr(0, slash) + "\\" + aipy::os_shellmenu::componentDllName();
  return aipy::Value(aipy::os_shellmenu::componentReady(exe, dll));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", component,
                          componentImpl);
