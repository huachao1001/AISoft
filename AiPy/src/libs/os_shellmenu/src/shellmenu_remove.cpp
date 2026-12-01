// `os.shellmenu.remove` —— 从资源管理器右键菜单里删掉一项。
//
// 幂等：删一个不存在的项返回空串（成功）。卸载脚本会调它，而「本来就没装」
// 不该让卸载失败——那会让用户卡在「卸载报错」上。
#include "aipy/os_shellmenu/shellmenu.h"

#include "aipy/winreg.h"

#include <string>

namespace aipy {
namespace os_shellmenu {

std::string removeEntry(const std::string& id, const std::string& target) {
  const std::string error = validateId(id);
  if (!error.empty()) return "invalid id '" + id + "': " + error;

  const std::string prefix = targetKey(target);
  if (prefix.empty()) {
    std::string known;
    for (const std::string& name : targetNames()) {
      if (!known.empty()) known += ", ";
      known += name;
    }
    return "unknown target '" + target + "' (expected one of: " + known + ")";
  }

  // `deleteKey` 已经是幂等的（不存在也算成功），这里不需要先查。
  std::string failure = winreg::deleteKey(prefix + "\\shell\\" + id);
  if (!failure.empty()) return failure;

  // ── 清掉自己建出来的空父键 ──
  //
  // `RegCreateKeyExW` 写 `*\shell\<id>` 时顺手建出 `*\shell` 这一层。删掉
  // `<id>` 之后它留着一个空壳，而「装了又卸」在注册表里留下 `*\shell`、
  // `Directory\shell` 是一眼可见的污染。
  //
  // `deleteIfEmpty` 只在该键没有子键也没有值时才删，所以下面真有系统或别的
  // 程序装的项时它什么都不做。
  failure = winreg::deleteIfEmpty(prefix + "\\shell");
  if (!failure.empty()) return failure;
  // 再往上一层：`Directory` 也可能是这次才建出来的（`*\shell` 那侧不会有，
  // 因为 `*` 那个键本机通常早就存在）。`Directory\Background` 同理。
  if (prefix == "Directory" || prefix == "Directory\\Background") {
    failure = winreg::deleteIfEmpty(prefix);
    if (!failure.empty()) return failure;
  }

  winreg::notifyClassesChanged();
  return std::string();
}

}  // namespace os_shellmenu
}  // namespace aipy
