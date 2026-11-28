// `ui.title_bar(title="")` —— 现成的标题栏。
//
// ── 它只是把八行样板收进一个函数 ──
//
// 「一个 dragable 的容器 + 三个带 role 的按钮」就是一个标题栏，这句话仍然
// 完整成立：`TitleBar` 没有任何新机制，它只是把高度、按钮宽、图标尺寸这些
// 数值填好，再把按钮摆好。之后它就是一个普通 GroupView。
//
// 所以这个函数不长：造、设标题、包。要自定义就 `bar.find("close")` 改，
// 或者干脆自己拼一个——能力一点不少。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <memory>
#include <string>

namespace {

aipy::Value titleBarImpl(const aipy::Value* args, int count) {
  std::shared_ptr<aipy::ui::TitleBar> bar =
      std::make_shared<aipy::ui::TitleBar>();
  if (count >= 1) {
    bar->title = args[0].toString();
    // 构造时标题还是空的，所以改了标题要重建一次。为什么不在构造函数里
    // 留一个「标题必填」的参数：`TitleBar` 也会被 `ui.load` 的 XML 造
    // 出来（那时标题从子标签来），两处都要能用。
    bar->rebuildButtons();
  }
  return aipy::ui::wrapView(bar);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, title_bar, titleBarImpl);
