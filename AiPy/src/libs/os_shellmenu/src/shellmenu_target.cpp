// 目标 → 注册表键前缀，以及 id 合法性。
//
// 单独一个编译单元：三个导出函数（add / remove / has）都要这两个换算，
// 而与注册表无关——它们只是字符串规则，测试与阅读都不必碰 Win32。
#include "aipy/os_shellmenu/shellmenu.h"

#include <string>
#include <vector>

namespace aipy {
namespace os_shellmenu {

std::vector<std::string> targetNames() {
  // 顺序就是报错信息里的顺序：先文件、再文件夹、最后空白处——从最常见的
  // 情形往少见排。
  return {"files", "directories", "background"};
}

std::string targetKey(const std::string& target) {
  // ── 为什么接受别名 ──
  //
  // `files` / `directories` / `background` 是文档里写的名字，但用户第一反应
  // 常写成 `file` / `dirs` / `folder`。静默不认时症状是「加了但右键里没有」
  // ——那是这个库最难查的一类失败（注册表里没写就是没写，而脚本没报错）。
  // 认下常见写法，比让每个人记住唯一拼法便宜。
  if (target == "files" || target == "file" || target == "*") {
    // `*`：所有文件，但**不含**文件夹图标本身（文件夹是 Directory）。
    return "*";
  }
  if (target == "directories" || target == "directory" || target == "dirs" ||
      target == "dir" || target == "folders" || target == "folder") {
    return "Directory";
  }
  if (target == "background" || target == "bg" || target == "space") {
    // 文件夹的空白处。`%1` 在这里**没有值**，只有 `%V` 是当前目录——
    // 见 `addEntry` 里对空目标的处理。
    return "Directory\\Background";
  }
  return std::string();
}

std::string validateId(const std::string& id) {
  if (id.empty()) return "id must not be empty";
  for (char ch : id) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' ||
                    ch == '-';
    // 不认的字符会拼出一个分叉的键路径（`a\b` 变成两层子键），而注册表
    // 完全不报错——症状是「这一项永远不出现」。所以这里挡住。
    if (!ok) return "id may only contain letters, digits, '_', '.' and '-'";
  }
  return std::string();
}

}  // namespace os_shellmenu
}  // namespace aipy
