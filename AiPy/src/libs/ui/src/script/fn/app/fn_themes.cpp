// `ui.themes()` —— 主题名列表。
//
// 与 `ui.icons()` 同一个理由：`v.theme = "drak"` 的报错会列出认得的名字，
// 但那是**事后**。写界面时想知道「深色主题叫什么」，打印一次最省事。
// 它也是测试能验证「两套主题都在」的唯一入口。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <string>
#include <vector>

namespace {

aipy::Value themesImpl(const aipy::Value*, int) {
  aipy::Value::List names;
  for (const std::string& name : aipy::ui::themeNames()) {
    names.push_back(aipy::Value(name));
  }
  return aipy::Value::list(std::move(names));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, themes, themesImpl);
