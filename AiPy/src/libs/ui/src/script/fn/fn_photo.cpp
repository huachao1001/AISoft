// `ui.photo()` —— 可缩放、平移、旋转的看图控件。
//
// 与 `ui.image()` 的分工：图片控件只是「等比塞进矩形」的静态展示；看图要
// 能放大到像素级、拖动看局部、转个方向，那些交互全在 C++ 里（见
// `widgets/photoview.cpp` 的文件头说明为什么它不能写成脚本的 `on_paint`）。
//
// 内容是 `image` 属性给的一段图片字节：
//
//     pv = ui.photo()
//     pv.image = open(path, "rb").read()
//     pv.fit = True
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

namespace {

aipy::Value photoImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(aipy::ui::createView("photo"));
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, photo, photoImpl);
