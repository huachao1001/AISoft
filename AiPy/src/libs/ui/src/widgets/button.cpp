// `Button`：五种外观（outline / subtle / flat / ghost / primary）+ 悬停。
// 样式 → 颜色的推导全在 `resolvePalette` 里，见那段长注释。
#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>

// 图标不指定尺寸时用的边长（设计值）。18 与 AiUI 的 `ButtonSpec::iconSize`
// 相同。它现在等于**可见墨迹**的边长（后端按墨迹缩放字形，见
// `native_gdiplus.cpp::drawGlyph`），所以 18 就是画出来那块的大小。
//
// 为什么要一个名字而不是沿用 `fontSize + 4`：那个表达式在字号 14 时恰好
// 也是 18，看着一样，但它把「图标大小」绑在了「字号」上——用户调字号图省事
// 时，图标会跟着变，而 AiUI 里这是两个独立的项。
constexpr int kDefaultIconSize = 18;

namespace aipy {
namespace ui {

// ── Button ──

Button::Button() {
  // ── 底色由 `drawSelf` 自己铺，基类那层不要 ──
  //
  // 早先这里设了 `backgroundRole = &Theme::pane`，于是 `View::draw` 先铺一整块
  // 白（再让 `drawSelf` 按样式画一遍）。`outline` 时两层同色看不出来，但
  // `subtle` 的常态底色是**透明**——那颗白方块就露在 `tool` 底色的工具栏上，
  // 一排图标看起来各顶着个白底。原版那排是裸的。
  //
  // 描边仍然由 `borderRole` 管（`effectiveBorderColor` 只给 outline 用）。
  borderRole = &Theme::controlBorder;
  textRole = &Theme::text;
  foreground = 0xFF202020;
  borderRadius = 7;
  borderWidth = 1;
  textAlign = 1;
  paddingLeft = paddingRight = 12;
  paddingTop = paddingBottom = 6;
  minWidth = 64;
  style = 0;  // outline
}

bool Button::setProperty(const std::string& name, const Value& value) {
  // 先记「用户自己设过」，再交给基类。顺序不能反：基类会把值写进字段，
  // 而 `applyRoleDefaults` 需要区分「用户设的」与「role 补的」。
  if (name == "icon") iconSet_ = true;
  if (name == "background") {
    backgroundSet_ = true;
    // 显式透明与「role 补出来的透明」要分开：前者连悬停都不该画。
    explicitTransparent_ =
        (value.type() == Value::Type::kString && value.toString() == "transparent");
  }
  if (name == "icon_placement") placementSet_ = true;
  if (name == "hover_foreground") hoverForegroundSet_ = true;
  if (name == "hover_background") hoverBackgroundSet_ = true;
  // `style` / `href` 只在按钮上有意义，基类的 switch 不认这两个名字——所以
  // 必须在这里就 return true。漏掉这一步时基类返回 false，绑定层会打一条
  // 「button 没有属性 'style'」，而值其实已经写进去了：症状是**能用但每次
  // 赋值都刷一行错**，比完全不支持更难发现。
  if (name == "style") {
    const std::string wanted = value.toString();
    if (wanted == "outline") style = 0;
    else if (wanted == "subtle") style = 1;
    else if (wanted == "flat") style = 2;
    else if (wanted == "ghost") style = 3;
    else if (wanted == "primary") style = 4;
    else {
      diagnose("ui: button.style 只认 outline / primary / subtle / flat / ghost，"
               "收到 '" + wanted + "'");
    }
    requestLayout();
    invalidate();
    return true;
  }
  if (name == "href") {
    href = value.toString();
    return true;
  }
  const bool handled = View::setProperty(name, value);
  // 用户改完这几项之后，role 的默认外观不该再把它盖回去。举例：
  // `<Button role="close" background="#E81123"/>`——红色底是刻意的，
  // 不该因为「系统按钮默认透明」而变回透明。
  if (handled && (name == "icon" || name == "background" ||
                  name == "icon_placement" || name == "hover_foreground")) {
    applyRoleDefaults();
  }
  return handled;
}

Value Button::getProperty(const std::string& name) const {
  if (name == "style") {
    // 读回来的是样式名而不是数字：`b.style = "primary"` 写进去，
    // `print(b.style)` 就读出同一个词——数字只会让人去查表。
    switch (style) {
      case 1: return Value(std::string("subtle"));
      case 2: return Value(std::string("flat"));
      case 3: return Value(std::string("ghost"));
      case 4: return Value(std::string("primary"));
      default: return Value(std::string("outline"));
    }
  }
  if (name == "href") return Value(href);
  return View::getProperty(name);
}

void Button::applyRoleDefaults() {
  if (role.empty()) return;

  // 系统按钮的三个特征，缺一个就不像原生：
  //
  //   1. 图标来自系统图标字体（`ui.icon("close")`），不是用户写的字符
  //   2. 只画图标、不画文字（`iconPlacement = 0`）
  //   3. 透明底、无圆角、无内边距——悬停时才浮出一块底色
  //
  // 这三条正是「一个最小化按钮」的全部外观。让每个写标题栏的人各拼一遍，
  // 就是在让 `role` 只管一半的事。
  if (!iconSet_) {
    icon = Icon::builtin(role);
    // ── 11，与 AiUI 的标题栏一致 ──
    //
    // `iconSize` 现在是**可见墨迹的边长**（后端按墨迹缩放字形，见
    // `native_gdiplus.cpp::drawGlyph`），语义与 AiUI 的 `ButtonSpec::iconSize`
    // 相同。AiUI 给系统按钮的是 `title_bar_windows.cpp` 里的 `d.iconSize = 11`
    // —— 46x32 的按钮里一个 11px 的叉，正是 Windows 自己的比例。
    //
    // 早先这里写 14，同时后端又按 0.72 缩一遍（框 14 → 墨迹 10）。两个数各
    // 对一半：现在只有这一处，11 就是画出来那块的边长。
    if (icon) iconSize = 11;
  }
  // 只画图标：系统按钮上没有文字，用户自己给了图标也一样。
  if (!placementSet_) iconPlacement = 0;
  if (!backgroundSet_) {
    // 系统按钮不铺底：平时整块透明，悬停才浮出一块（见 drawSelf）。
    // 角色也要清掉——`backgroundRole = pane` 会让它一直是白底。
    background = kNoColor;
    backgroundRole = nullptr;
    borderRole = nullptr;
    borderWidth = 0;
    borderRadius = 0;
    paddingLeft = paddingRight = 0;
    paddingTop = paddingBottom = 0;
    // 系统按钮的宽度由标题栏给（默认 46）。`Button` 的 minWidth = 64 是为
    // 普通按钮留的「够按」，在标题栏上它会把三个按钮撑成一排砖头。
    minWidth = 0;
    // 悬停底色归系统规矩管：close 是红的（#C42B1C），另两个是浅灰。
    // 不从 background 推明暗——那个底是透明的，推不出颜色。
    systemHover_ = true;
    // 红底上必须配白图标。
    //
    // 这一条早先漏了：底色变红但前景仍是深色（`foreground` 默认 #202020），
    // 于是「悬停时那个叉几乎看不见」——红底黑叉的对比度只有 2.4:1，而系统
    // 自己的关闭按钮是红底白叉。min/max 的浅灰底配深色图标本来就够，所以
    // 只有 close 需要它。
    if (!hoverForegroundSet_ && role == "close") hoverForeground = theme().closeInk;
  }
  requestLayout();
}

void Button::syncWindowState() {
  // 只有最大化按钮需要它：方框 ↔ 叠层方框。
  if (role != "maximize") return;
  // 用户自己给了图标就别插手——他可能画的是自己的「最大化」符号。
  if (iconSet_) return;
  Window* w = window();
  if (w == nullptr) return;

  const bool maximized = w->isMaximized();
  if (maximizeStateKnown_ && lastMaximized_ == maximized) return;
  maximizeStateKnown_ = true;
  lastMaximized_ = maximized;

  // 两个图标都预先造好：第一次切的时候不额外分配，之后只是换指针。
  if (!maximizeIcon_) maximizeIcon_ = Icon::builtin("maximize");
  if (!restoreIcon_) restoreIcon_ = Icon::builtin("restore");

  const IconPtr& wanted = maximized ? restoreIcon_ : maximizeIcon_;
  if (wanted) {
    icon = wanted;
    // 两个图标在同一个 24 单位网格里，尺寸保持一致，切换时不会跳。
    // 11 与 `applyRoleDefaults` 给的那一档相同（墨迹边长）。
    iconSize = 11;
  }
}

Size Button::measureSelf(const Size& available) {
  (void)available;
  const int pixelSize = scale(fontSize);
  const Size textSize = native::measureText(text, pixelSize, bold);
  // +4 是给「文本宽度恰好等于按钮宽」留的余量：没有它，某些字体下最后一个字
  // 的抗锯齿边缘会被裁掉一格。
  int buttonWidth = textSize.width + 4;
  int buttonHeight = native::lineHeight(pixelSize, bold);
  // 图标占位（规则与 Label 相同，见那里的注释）。
  if (icon != nullptr) {
    const int iconPixels = scale(iconSize > 0 ? iconSize : kDefaultIconSize);
    if (iconPlacement == 0) {
      buttonWidth = iconPixels;
      buttonHeight = std::max(buttonHeight, iconPixels);
    } else if (iconPlacement == 1 || iconPlacement == 3) {
      buttonWidth += iconPixels + (text.empty() ? 0 : scale(iconGap));
      buttonHeight = std::max(buttonHeight, iconPixels);
    } else {
      buttonHeight += iconPixels + (text.empty() ? 0 : scale(iconGap));
      buttonWidth = std::max(buttonWidth, iconPixels);
    }
  }
  return Size{buttonWidth, buttonHeight};
}

Color Button::effectiveForeground() const {
  // 前景色：悬停时可能换成另一色，因为底色变了之后原来的前景可能看不见。
  // 判据只有两条：`hover_foreground` 设过、且现在悬停/按下。不做「底色
  // 真的变了才换」这类推断——这个属性本来就是显式声明「悬停时要这个色」，
  // 再加一层条件只会让人猜不到它为什么没生效（而「设了没生效」是最难查的
  // 一类 bug）。
  //
  // 系统按钮走同一条路：`role="close"` 补出红底时顺带补白色前景（见
  // `applyRoleDefaults`），于是「红底黑叉」不会出现。
  if (!enabled) return theme().textFaint;
  if (hoverForeground != kNoColor && (hovered || pressed)) return hoverForeground;
  // `ink` 与 `text` 差一档（#444444 / #202020），原版对 subtle/flat/ghost
  // 用的是 `ink`。默认前景（没被脚本改过）时按样式取，脚本设过的照旧。
  if (foreground == 0xFF202020) {
    if (style == 1 || style == 2 || style == 3) return theme().ink;
    if (textRole != nullptr) return theme().*textRole;
  }
  return foreground;
}

Color Button::effectiveBorderColor() const {
  // 只有 outline 有描边。其余样式靠底色差表达层次，这也是 AiUI 的规矩
  // （`kSubtle` 无边框）。
  //
  // 不加这一条时基类照 `borderRole` 画框：`subtle` 按钮在纯图标工具栏上
  // 就是八个圆角方框，而原版那排是裸图标。
  if (style != 0) return kNoColor;
  return View::effectiveBorderColor();
}

// ── 按钮配色：样式 × 状态 → 三个颜色 ──
//
// ── 为什么不能「按底色明暗算」 ──
//
// 早先这里是「悬停时叠一层 0x14000000」：透明底上算不出颜色，实心底上叠出来
// 的灰又与系统里任何一个按钮都不一样。用户报的「按钮 hover 等行为丑陋」
// 就是这一条——中间灰既不像 Windows 10 的浅蓝，也不像 11 的浅灰，是一层
// 谁也认不出的脏色。
//
// 现在按 AiUI 的规矩：样式给出基础色，悬停/按下各取主题里的一档。
//   描边（outline） pane → btnHoverBg → btnDownBg
//   主行动（primary） accent → accentHover → accentDown
//   次要（subtle/flat） 透明 → hover → btnDownBg
//   幽灵（ghost）       始终透明，只换墨色
//
// 描边跟着最终底色派生（`edgeOn`）：换主题、换显式底色都不必另配边框色。
void Button::resolvePalette(Color* fill, Color* edge, Color* ink) const {
  const Theme& t = theme();
  *edge = kNoColor;

  // ── 悬停/按下时的前景色不能被这里覆盖 ──
  //
  // 进来时 `*ink` 已经是 `effectiveForeground()` 的结果（它认得
  // `hover_foreground`）。早先这里每个分支都无条件写 `*ink`，于是脚本写的
  // `hover_foreground` **在绘制时被丢掉**——而 `ink` 那个只读属性读的仍是
  // `effectiveForeground()`，读回来是对的、画出来是错的。
  //
  // 「设了但没画」在脚本层完全看不出来，正是最该避免的一类。所以：
  // 只有当调用方没有指定悬停前景时，才按样式挑一个墨色。
  const bool hoverInk = enabled && (hovered || pressed) && hoverForeground != kNoColor;

  // ── 显式底色只当「基础色」，状态色在它之上派生 ──
  //
  // 早先这里是「先按样式算出三态，再无条件 `*fill = background`」：脚本写了
  // `background="#1E88E5"` 之后，悬停与按下**都被同一个值覆盖**，那个按钮
  // 因此完全不响应鼠标——用户报的「按钮点击没有反馈」就是这一条。
  //
  // 那种写法在 AiUI 里说得通，因为它另有 `hoverBackground` / `downBackground`
  // 两个字段可以配；本库没有这两个属性，于是显式底色就成了死色。既然
  // 「设了背景就必须自己再配两个状态色」是没人会想到的陷阱，这里改成从
  // 显式底色派生两档：悬停压暗一点、按下再压暗一点。
  //
  // 为什么要暗而不是亮：浅色主题里所有其他控件的悬停都是「变深一档」
  // (`btnHoverBg` / `btnDownBg` 都比 `pane` 深)，反着来会让按钮在三态之间
  // 来回跳。
  const bool explicitFill = background != kNoColor;

  if (!enabled) {
    if (explicitFill) {
      *fill = blendColor(background, t.pane, 0.62f);
    } else if (style == 4) {
      *fill = blendColor(t.accent, t.pane, 0.72f);
    } else if (style == 0) {
      *fill = t.btnDisBg;
    } else {
      *fill = kNoColor;
    }
    if (!hoverInk) *ink = t.textFaint;
  } else if (explicitFill) {
    // 用户给了底色：三态都从它派生。
    const float depth = pressed ? 0.18f : (hovered ? 0.09f : 0.0f);
    *fill = depth > 0.0f ? blendColor(background, 0xFF000000, depth) : background;
    // 前景不跟着算：红底配白字这类搭配只能显式声明（见 `hover_foreground`）。
    if (!hoverInk) *ink = style == 4 ? t.accentInk : t.text;
  } else {
    switch (style) {
      case 4:  // primary
        *fill = pressed ? t.accentDown : (hovered ? t.accentHover : t.accent);
        if (!hoverInk) *ink = t.accentInk;
        break;
      case 1:  // subtle
      case 2:  // flat
        *fill = pressed ? t.btnDownBg : (hovered ? t.hover : kNoColor);
        // 墨色取 `ink`（#444444）而不是 `text`（#202020）。
        //
        // 原版 `Button::resolvePalette` 对 `kSubtle`/`kFlat` 给的是 `t.ink`。
        // 差这一档在纯图标工具栏上看得出来：`text` 抗锯齿后最深处到 32，
        // 原版是 68——同一排图标，一边像纯黑一边像深灰。
        if (!hoverInk) *ink = t.ink;
        break;
      case 3:  // ghost
        *fill = kNoColor;
        if (!hoverInk) *ink = t.ink;
        break;
      default:  // outline
        *fill = pressed ? t.btnDownBg : (hovered ? t.btnHoverBg : t.pane);
        if (!hoverInk) *ink = t.text;
        break;
    }
  }

  // 前景：脚本显式设过的赢（`foreground` 与 `hover_foreground` 都算）。
  if (!hoverInk && textRole == nullptr && foreground != 0xFF202020) *ink = foreground;

  // 描边只属于 outline；其它样式不带边框（它们的层次靠底色表达）。
  if (style != 0) return;
  if (borderColor != kNoColor) {
    *edge = borderColor;
    return;
  }
  // 悬停深一档、禁用更淡：层次感靠这一档差出来，写死一个灰就没有了。
  //
  // 基准取「常态那一档」而不是当前 `*fill`：从悬停色再算一次会让描边跟着
  // 变两档，按钮看起来像在抖。
  const Color base = explicitFill ? background
                                  : (*fill != kNoColor ? *fill : resolvedBackground());
  *edge = edgeOn(base, !enabled ? 8 : (hovered || pressed ? 24 : 17));
}

void Button::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  const int radius = scale(borderRadius);

  Color fill = kNoColor;
  Color edge = kNoColor;
  Color ink = effectiveForeground();

  // ── 系统按钮（role）单独一套 ──
  //
  // 系统按钮平时透明、悬停才浮出一块底色，而且 close 是品牌红、其余是中性
  // 灰。这组颜色不是「调一下明暗」能算出来的：统一叠半透明黑会让关闭按钮
  // 悬停变灰，而它与系统里任何一个窗口都不一样，用户一眼就能看出错。
  if (systemHover_ && background == kNoColor) {
    if (enabled && (hovered || pressed)) {
      const Theme& t = theme();
      if (role == "close") {
        fill = pressed ? t.closeDown : t.closeHover;
      } else {
        fill = pressed ? t.titleButtonDown : t.titleButtonHover;
      }
    }
  } else if (explicitTransparent_ && !hovered && !pressed) {
    fill = kNoColor;
  } else {
    resolvePalette(&fill, &edge, &ink);
  }

  // 显式悬停底色压过主题 / role 的推导。按下时再压深一档，保留点击反馈；
  // `transparent` 则连悬停底色也不画——这是用户明确要求的「别铺底」。
  if (hoverBackgroundSet_ && enabled && (hovered || pressed)) {
    if (hoverBackground == kNoColor) {
      fill = kNoColor;
    } else {
      fill = pressed ? blendColor(hoverBackground, 0xFF000000, 0.10f)
                     : hoverBackground;
    }
  }

  if (fill != kNoColor) {
    canvas.fillRoundRect(all, radius, fill);
  }
  if (edge != kNoColor) {
    canvas.strokeRoundRect(all, radius, std::max(1, scale(1)), edge);
  }

  const Rect content = contentRect();
  // 每帧先清：`icon_box` / `text_box` 的判据是「这一帧真的落在哪」，不是
  // 「按属性算出来应该在哪」。上一帧的位置留着会让断言在「根本没画」时也通过。
  iconBox_ = Rect{};
  textBox_ = Rect{};
  if (icon == nullptr) {
    if (text.empty()) return;
    textBox_ = content;
    canvas.drawTextStyled(text, content, ink, scale(fontSize), bold, textAlign,
                          fontFamily);
    return;
  }

  // ── 图标与文字当成一个整体排版 ──
  //
  // 早先是 `placeIcon` 把图标钉在内容区左边、把剩下的整块交回来，再让文字
  // 在那块里居中。控件宽度恰好等于内容宽度时看不出问题，而按钮一旦比内容
  // 宽（`width="match"` 或显式给了大宽度），居中余量就全落进了图标与文字
  // 之间——用户看到的是「图标和文字离得太远」，改 `icon_gap` 却毫无效果，
  // 因为那段空白根本不是 gap。
  //
  // 现在两者拼成一段 `icon + gap + text`，整段按 `text_align` 落位，间距
  // 因此恒等于 `icon_gap`（与 AiUI 的 `contentWidth = icon + gap + text`
  // 同构）。代价是图标不再贴左——那本来就该由 `text_align` 决定。
  const int iconPixels = scale(iconSize > 0 ? iconSize : kDefaultIconSize);
  const int textWidth = text.empty() ? 0 : native::measureText(text, scale(fontSize), bold).width;
  const IconTextLayout layout = placeIconText(
      iconPixels, iconGap, textWidth, content, iconPlacement, textAlign, dpi());
  icon->drawInto(canvas, layout.icon, ink);
  iconBox_ = layout.icon;
  textBox_ = layout.text;
  // `icon_placement == "none"`：只画图标，没有文字框。
  if (layout.text.isEmpty()) return;
  if (text.empty()) return;
  canvas.drawTextStyled(text, layout.text, ink, scale(fontSize), bold, 0,
                        fontFamily);
}

}  // namespace ui
}  // namespace aipy
