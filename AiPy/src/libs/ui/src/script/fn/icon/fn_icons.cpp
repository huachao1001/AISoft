// `ui.icons()` —— 内置图标名列表。
//
// ── 为什么要有这个函数 ──
//
// `ui.icon("closee")` 拼错时的报错已经会列出所有名字，但那是**事后**。写
// 界面时想知道「有没有一个叉号的图标」，最省事的办法是把它打印出来看一看。
// 它也是测试能验证「内置表非空、三个系统按钮的名字都在」的唯一入口。
//
// 返回列表而不是字符串：脚本要能 `for name in ui.icons():`。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <string>
#include <vector>

namespace {

aipy::Value iconsImpl(const aipy::Value*, int) {
  aipy::Value::List names;
  for (const std::string& name : aipy::ui::iconNames()) {
    names.push_back(aipy::Value(name));
  }
  return aipy::Value::list(std::move(names));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, icons, iconsImpl);
