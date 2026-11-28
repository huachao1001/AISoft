// `ui.icon(name)` —— 造一个图标。
//
// ── 为什么一个函数覆盖三种来源 ──
//
// `ui.icon("close")` 是系统字形，`ui.icon("logo.png")` 是位图，
// `ui.icon("gear.svg")` 是矢量。脚本不该为「图标是什么格式」写三行不同的
// 代码——那件事在 `Icon::create` 里按后缀分流，这里只把结果包成 kObject。
//
// 失败时**抛异常**而不是返回 None：图标名字或资源名写错是打包配置错，
// 而 `None` 的表现是「按钮上没有图标」——那种症状会让人去查绘制代码。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <string>

namespace {

aipy::Value iconImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::raiseException("TypeError", "ui.icon 需要 1 个参数（图标名）");
    return aipy::Value();
  }
  const std::string name = args[0].toString();
  std::string error;
  aipy::ui::IconPtr icon = aipy::ui::Icon::create(name, &error);
  if (!icon) {
    aipy::raiseException("RuntimeError", error);
    return aipy::Value();
  }
  return aipy::ui::wrapIcon(icon);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, icon, iconImpl);
