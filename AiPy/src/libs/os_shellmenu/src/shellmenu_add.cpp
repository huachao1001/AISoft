// `os.shellmenu.add` —— 往资源管理器右键菜单里加一项。
//
// ── 写哪些值 ──
//
//   HKCU\Software\Classes\<目标>\shell\<id>           默认值 = 菜单文字
//   HKCU\Software\Classes\<目标>\shell\<id>\Icon      = 可选，菜单项左侧图标
//   HKCU\Software\Classes\<目标>\shell\<id>\command   默认值 = 命令行
//
// 菜单文字写**默认值**而不是 `MUIVerb`：默认值是这个动词的显示名，而
// `MUIVerb` 是给「有子项」的级联菜单用的。两者都写时 Explorer 会把它当成
// 有子菜单的项，画出一个空的箭头。
#include "aipy/os_shellmenu/shellmenu.h"

#include "aipy/winreg.h"

#include <string>

namespace aipy {
namespace os_shellmenu {

std::string addEntry(const std::string& id, const std::string& label,
                     const std::string& command, const std::string& target,
                     const std::string& appliesTo, const std::string& icon) {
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

  if (label.empty()) return "label must not be empty";
  // 命令行必须有 `%1`（文件/文件夹目标）或 `%V`（空白处目标）——没有占位符
  // 的命令也能跑，但它拿不到「被右键的是谁」，而那正是右键菜单的全部意义。
  //
  // 空白处没有 `%1`：系统不会为它填路径（只有 `%V` 是当前目录）。在这里
  // 拒绝 `%1` 比让它启动出一个参数错位的命令好——后者不报错，只是行为怪。
  if (prefix == "Directory\\Background") {
    if (command.find("%V") == std::string::npos) {
      return "command must contain %V (the current folder) for target "
             "'background'";
    }
  } else if (command.find("%1") == std::string::npos) {
    return "command must contain %1 (the right-clicked path)";
  }

  const std::string key = prefix + "\\shell\\" + id;

  std::string failure = winreg::writeString(key, std::string(), label);
  if (!failure.empty()) return failure;

  // ── AppliesTo：按文件类型显示 / 隐藏 ──
  //
  // 写空串要显式删掉旧值：同一个 id 先按「总是显示」装过、再改成带条件的，
  // 留着旧的 `AppliesTo` 会让新条件不生效；反过来（去掉条件）时留着它会让
  // 菜单项在普通文件上永远不出现，而脚本那边看不出任何异常。
  if (appliesTo.empty()) {
    failure = winreg::deleteValue(key, std::string("AppliesTo"));
  } else {
    failure = winreg::writeString(key, std::string("AppliesTo"), appliesTo);
  }
  if (!failure.empty()) return failure;

  // ── Icon：菜单项左侧的小图标 ──
  //
  // 与 `AppliesTo` 同一条道理，空串要显式删掉旧值：同一个 id 先带图标装过、
  // 后来改成不带，留着旧值会让「我明明去掉了图标」永远不生效。
  if (icon.empty()) {
    failure = winreg::deleteValue(key, std::string("Icon"));
  } else {
    failure = winreg::writeString(key, std::string("Icon"), icon);
  }
  if (!failure.empty()) return failure;

  failure = winreg::writeString(key + "\\command", std::string(), command);
  if (!failure.empty()) return failure;

  // 改了类注册就得让 Explorer 丢掉缓存，否则新项要等下次登录才出现。
  winreg::notifyClassesChanged();
  return std::string();
}

}  // namespace os_shellmenu
}  // namespace aipy
