#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <algorithm>
#include <memory>

namespace agentclient {
namespace {

using aipy::Value;
using namespace aipy::ui;

// 会话附件和文件树共用一个浮层。宿主只交入已授权并解码的图片，关闭即释放。
class PicturePanel final : public View {
 public:
  explicit PicturePanel(const ViewPtr& chat) : chat_(chat) {
    visible = false;
    setProperty("background", "#FFFFFF");
    onClick = [](const Value&) {};  // 工具栏空白处拦截点击
    photo_->setInteractive(true);
    photo_->setZoomBadgeVisible(true);
    add(photo_);
    fit_ = button("适应窗口", [this](const Value&) { photo_->zoomToFit(); });
    actual_ = button("原始大小", [this](const Value&) { photo_->zoomToActual(); });
    close_ = button("关闭  Esc", [this](const Value&) { setProperty("image", Value()); });
  }

  bool setProperty(const std::string& name, const Value& value) override {
    if (name != "image") return View::setProperty(name, value);
    photo_->setProperty("image", value);
    const bool open = photo_->hasImage();
    // 打开时暂停聊天区快捷键，避免 Esc 先被 Markdown 选区消费。
    if (auto chat = chat_.lock()) chat->setProperty("enabled", !open);
    View::setProperty("visible", open);
    if (open) photo_->zoomToFit();
    return true;
  }

  void layoutChildren(const Rect& box) override {
    const int top = box.top + scale(7);
    auto place = [&](const ViewPtr& child, int left) {
      child->layout({left, top, left + scale(90), top + scale(32)});
    };
    place(fit_, box.left + scale(12));
    place(actual_, box.left + scale(110));
    place(close_, box.right - scale(102));
    photo_->layout({box.left, std::min(box.bottom, box.top + scale(46)), box.right, box.bottom});
  }

 private:
  ViewPtr button(const char* caption, Handler click) {
    auto control = std::make_shared<Button>();
    control->text = caption;
    control->setProperty("background", "#F1F2F3");
    control->setProperty("hover_background", "#E2E5E9");
    control->setProperty("foreground", "#202124");
    control->setProperty("border_width", 0);
    control->setProperty("border_radius", 8);
    control->setProperty("font_size", 13);
    control->onClick = std::move(click);
    add(control);
    return control;
  }

  std::weak_ptr<View> chat_;
  std::shared_ptr<PhotoView> photo_ = std::make_shared<PhotoView>();
  ViewPtr fit_, actual_, close_;
};

Value picturePanelImpl(const Value* args, int count) {
  if (count != 1) return {};
  return wrapView(std::make_shared<PicturePanel>(unwrapView(args[0])));
}

}  // namespace
}  // namespace agentclient

AIPY_PYLIB_FUNCTION(agentui, picture_panel, agentclient::picturePanelImpl);
