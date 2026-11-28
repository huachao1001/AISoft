// TitleBar：现成的标题栏（一个普通 GroupView + 几个预置字段）。
//
// ── 为什么它不是一个新机制 ──
//
// 本库的核心承诺是「任何 dragable 的容器 + 带 role 的按钮就是一个标题栏」。
// 这一条不变：`TitleBar` 只是一个把那些字段填好、把按钮摆好的**构造函数**，
// 之后它就是一个普通 GroupView——`bar.find("close")` 改外观、`bar.add(...)`
// 塞进搜索框，全都照旧。不想要它就自己拼一个，能力一点都不少。
//
// ── 它解决的是「八个数值要一致」 ──
//
// 高度、按钮宽、图标尺寸、图标与文字间距、左右内边距、字形位置……每一个
// 应用都要重新调一遍，而调错一个的症状是「按钮偏了一点」——没人会为此报告，
// 只会觉得「这个程序看着不像原生的」。所以默认值照 Windows 自己的规格给：
// 标题栏 32px、系统按钮 46x32、图标 10px 字形画在正中。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

namespace {

// 系统按钮的固定 id。为什么按钮要有 id：`rebuildButtons` 要能先摘掉旧的再加
// 新的，而「按 id 摘」比「记住上次加的那几个指针」更简单，也允许脚本自己给
// 按钮改名。
constexpr const char* kMinimizeId = "__tb_minimize";
constexpr const char* kMaximizeId = "__tb_maximize";
constexpr const char* kCloseId = "__tb_close";
constexpr const char* kTitleId = "__tb_title";

// 标题栏高度（设计值）。32 是 Win10/11 的标题栏高度；46 是系统按钮宽度
// （那三个按钮在 100% 缩放下是 46x32）。
constexpr int kTitleBarHeight = 32;

}  // namespace

TitleBar::TitleBar() {
  // 一个普通 GroupView：横向、可拖动、白底、垂直居中。
  dragable = true;
  orientation = Orientation::kHorizontal;
  crossAlign = Align::kCenter;
  height = kTitleBarHeight;
  background = 0xFFFFFFFF;
  paddingLeft = 12;
  paddingRight = 0;
  rebuildButtons();
}

void TitleBar::rebuildButtons() {
  // 先摘掉上次加的那几个（含标题标签），再按当前字段重新摆。
  //
  // 为什么按 id 摘而不是 clearChildren：脚本可能往标题栏里塞了自己的东西
  // （搜索框、菜单按钮），那些不该在「切换最大按钮」时被清掉。
  auto dropById = [this](const char* childId) {
    for (const ViewPtr& child : children()) {
      if (child->id == childId) {
        remove(child);
        return;
      }
    }
  };
  dropById(kTitleId);
  dropById(kMinimizeId);
  dropById(kMaximizeId);
  dropById(kCloseId);

  // 标题：图标 + 文字，吃掉剩余空间。
  auto titleLabel = std::make_shared<Label>();
  titleLabel->id = kTitleId;
  titleLabel->text = title;
  titleLabel->weight = 1.0f;
  titleLabel->fontSize = 13;
  if (titleIcon != nullptr && titleIconSize > 0) {
    titleLabel->icon = titleIcon;
    titleLabel->iconSize = titleIconSize;
    titleLabel->iconPlacement = 1;  // 图标在左
  }
  add(titleLabel);

  // 系统按钮：宽 buttonWidth、高撑满、图标居中、无圆角无边框。
  //
  // 为什么背景透明：Windows 的标题栏按钮默认不画底色，只在悬停/按下时变。
  // 给它们白底会让三个按钮看起来像「粘在标题栏上的三块牌子」。
  auto addSystemButton = [&](const char* buttonId, const char* iconName,
                             const char* buttonRole) {
    auto button = std::make_shared<Button>();
    button->id = buttonId;
    button->text.clear();
    button->width = buttonWidth;
    button->height = kMatchSize;
    button->background = kNoColor;
    button->borderRadius = 0;
    button->paddingLeft = button->paddingRight = 0;
    button->paddingTop = button->paddingBottom = 0;
    button->minWidth = 0;
    button->role = buttonRole;
    button->icon = Icon::builtin(iconName);
    // 按钮的图标尺寸用 height/2 左右：32px 高的按钮画 10px 的叉，与原生一致。
    button->iconSize = 10;
    button->iconPlacement = 0;  // 只画图标
    add(button);
    return button;
  };

  if (showMinimize) addSystemButton(kMinimizeId, "minimize", "minimize");
  if (showMaximize) addSystemButton(kMaximizeId, "maximize", "maximize");
  if (showClose) addSystemButton(kCloseId, "close", "close");
  requestLayout();
}

// ── 属性 ──
//
// 只拦标题栏自己的四个键，其余原样交给 GroupView（`background` /
// `height` / `dragable`…）。为什么用 `title` 而不复用 `text`：`text` 在
// View 上是「这个控件显示的文字」，而标题栏根本不画文字——它把文字交给
// 子标签。共用 `text` 会让人以为设了 `bar.text` 就能改标题，结果什么都没变。
bool TitleBar::setProperty(const std::string& name, const Value& value) {
  if (name == "title") {
    title = value.toString();
    rebuildButtons();
    return true;
  }
  if (name == "show_minimize") {
    showMinimize = value.toBool();
    rebuildButtons();
    return true;
  }
  if (name == "show_maximize") {
    showMaximize = value.toBool();
    rebuildButtons();
    return true;
  }
  if (name == "show_close") {
    showClose = value.toBool();
    rebuildButtons();
    return true;
  }
  if (name == "button_width") {
    buttonWidth = std::max(0, static_cast<int>(value.toInt()));
    rebuildButtons();
    return true;
  }
  if (name == "title_icon") {
    // 与 View 的 `icon` 分开：标题栏自己的图标进的是**标题标签**，而
    // `View::icon` 是「这个控件画什么」。共用会让 `bar.icon` 同时意味着
    // 「整体外观」和「标题旁边的应用图标」，两处设置互相覆盖。
    if (value.type() == Value::Type::kObject) {
      titleIcon = unwrapIcon(value);
    } else if (value.isNone()) {
      titleIcon.reset();
    } else {
      std::string error;
      titleIcon = Icon::create(value.toString(), &error);
      if (!titleIcon) {
        diagnose("ui: " + error);
        return true;
      }
    }
    rebuildButtons();
    return true;
  }
  if (name == "title_icon_size") {
    titleIconSize = std::max(0, static_cast<int>(value.toInt()));
    rebuildButtons();
    return true;
  }
  return GroupView::setProperty(name, value);
}

Value TitleBar::getProperty(const std::string& name) const {
  if (name == "title") return Value(title);
  if (name == "show_minimize") return Value(showMinimize);
  if (name == "show_maximize") return Value(showMaximize);
  if (name == "show_close") return Value(showClose);
  if (name == "button_width") return Value(static_cast<long long>(buttonWidth));
  if (name == "title_icon") {
    if (!titleIcon) return Value();
    return wrapIcon(titleIcon);
  }
  if (name == "title_icon_size") {
    return Value(static_cast<long long>(titleIconSize));
  }
  return GroupView::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
