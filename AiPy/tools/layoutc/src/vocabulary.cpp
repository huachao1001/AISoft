// 词汇表：标签与属性。设计取舍见 `vocabulary.h` 的文件头。
#include "layoutc/vocabulary.h"

#include <cstring>

namespace layoutc {
namespace {

struct Tag {
  const char* name;
  const char* kind;
};

// 顺序无关，但同一组放在一起：读的人按「我要加一个控件」来找位置，而不是按
// 字母序。别名跟在正名后面。
const Tag kTags[] = {
    {"FrameLayout", "view"},     {"View", "view"},
    {"Frame", "view"},           {"LinearLayout", "group"},
    {"GroupView", "group"},      {"Group", "group"},
    {"TextView", "label"},       {"Label", "label"},
    {"Text", "label"},           {"Button", "button"},
    {"InputBox", "input"},       {"EditText", "input"},
    {"Input", "input"},
    {"CodeEditor", "code_editor"}, {"CodeEditorView", "code_editor"},
    {"RichText", "code_editor"},
    {"DiffView", "diff_view"},     {"CompareView", "diff_view"},
    {"CodeView", "code_view"},
    {"MarkdownPreview", "markdown_preview"},
    {"MarkdownView", "markdown_preview"},
    // ── 表单控件（AiUI 的名字）──
    {"CheckBox", "checkbox"},    {"Checkbox", "checkbox"},
    {"RadioButton", "radio"},    {"Radio", "radio"},
    {"RadioGroup", "radio_group"},
    {"ProgressBar", "progress"}, {"Progress", "progress"},
    {"Slider", "slider"},        {"SeekBar", "slider"},
    {"ComboBox", "combo"},       {"Spinner", "combo"},
    {"Select", "combo"},         {"GroupBox", "groupbox"},
    {"Fieldset", "groupbox"},
    // ── 展示类 ──
    {"Tag", "tag"},              {"Badge", "tag"},
    {"Chip", "tag"},             {"Divider", "divider"},
    {"Separator", "divider"},    {"ImageView", "image"},
    {"Image", "image"},          {"Picture", "image"},
    {"PhotoView", "photo"},      {"Photo", "photo"},
    {"ChoiceCard", "choice"},    {"Card", "choice"},
    {"Breadcrumb", "breadcrumb"}, {"BreadCrumbBar", "breadcrumb"},
    {"ListView", "list"},        {"List", "list"},
    {"GridView", "grid"},        {"Grid", "grid"},
    // ── 可滚动 / 层级 / 分页 ──
    //
    // `ScrollView` 是通用可滚动容器（子视图按自己的 x/y 摆，内容溢出即出
    // 滚动条）；`TreeView` 与 `ListView` 都继承它，所以三者的滚动行为一致。
    {"ScrollView", "scroll"},    {"Scroll", "scroll"},
    {"TreeView", "tree"},        {"Tree", "tree"},
    {"TabView", "tabview"},      {"TabLayout", "tabview"},
    {"Tabs", "tabview"},
    {"StatusBar", "statusbar"},  {"ButtonBar", "buttonbar"},
    {"SidePanel", "sidepanel"},  {"Drawer", "sidepanel"},
};

// 属性的规范名与实际值类型。
//
// ── 类型为什么在这里就定下来 ──
//
// 早先运行期靠两道启发式：`looksNumeric()` 猜数字，一个硬编码的布尔属性名
// 清单把 `"false"` 翻成 False。两者都是「猜」，而猜错的症状很难查：
// `visible="false"` 的控件仍然显示，因为非空字符串在 `toBool()` 里是 True。
//
// 现在类型是表里的一列。写错也是编译期的事——`width="abc"` 会得到
// 「width 需要整数」，而不是一个能跑但布局怪异的产物。
struct Attribute {
  const char* name;  // XML 里能写的名字（别名与真名都在这里）
  const char* canonical;
  ValueType type;
};

const Attribute kAttributes[] = {
    // ── 文本与颜色 ──
    // text / id / title / detail / cue / role / icon 永远是字符串：
    // 它们本来就吃字符串，`text="120"` 不该变成数字。
    {"text", "text", ValueType::kString},
    {"id", "id", ValueType::kString},
    {"title", "title", ValueType::kString},
    {"detail", "detail", ValueType::kString},
    {"cue", "cue", ValueType::kString},
    // `placeholder` / `hint` 都收敛到 `cue`（输入框的提示文字）。HTML 作者
    // 会先想到 placeholder，Android 作者会想到 hint，两者都收。
    {"placeholder", "cue", ValueType::kString},
    {"hint", "cue", ValueType::kString},
    // ── 为什么图片的占位底色叫 `placeholderColor` ──
    //
    // 词汇表是**全局**的：一个 XML 名字只能对应一个规范名。而
    // `placeholder` 在两个控件上都是最自然的叫法——输入框要「提示文字」，
    // 图片要「加载前的底色」。同一个名字指两件事时，只能有一件生效，另一件
    // 静默无效。
    //
    // 所以输入框那条用 `placeholder`（更常用、更可能被写），图片这条换个
    // 名字。`placeholder` 的规范名是 `cue`，所以两者不会撞车。看
    // `view.setProperty("placeholder", ...)` 会设到 `View` 上——那条路仍是
    // 「按控件自己的 setProperty 分派」，与 XML 无关。
    {"placeholderColor", "placeholder", ValueType::kString},
    {"placeholder_color", "placeholder", ValueType::kString},
    {"role", "role", ValueType::kString},
    {"icon", "icon", ValueType::kString},
    {"background", "background", ValueType::kString},
    {"foreground", "foreground", ValueType::kString},
    {"textColor", "foreground", ValueType::kString},
    {"hoverForeground", "hover_foreground", ValueType::kString},
    {"hover_foreground", "hover_foreground", ValueType::kString},
    // 悬停底色，支持半透明 ARGB；透明标题栏上的系统按钮可避免发白。
    {"hoverBackground", "hover_background", ValueType::kString},
    {"hover_background", "hover_background", ValueType::kString},
    {"borderColor", "border_color", ValueType::kString},
    {"border_color", "border_color", ValueType::kString},
    {"theme", "theme", ValueType::kString},
    {"align", "align", ValueType::kString},
    {"textAlign", "text_align", ValueType::kString},
    {"text_align", "text_align", ValueType::kString},
    {"orientation", "orientation", ValueType::kString},
    {"resize", "resize", ValueType::kString},
    // 缩放触发带的宽度（设计值，0 = 整个视图都算）。标题栏是同一个
    // 容器，既要能拖又要能抓上边缘，只能把缩放收窄成贴着那条边的一条带。
    {"resizePadding", "resize_padding", ValueType::kInt},
    {"resize_padding", "resize_padding", ValueType::kInt},
    // 四边各一份：顶部与左右需要的宽度常常不同（顶部那条系统的缩放带被
    // 划进了客户区、必须自己补）。`resizePadding` 是四边同值的简写。
    {"resizePaddingLeft", "resize_padding_left", ValueType::kInt},
    {"resizePaddingTop", "resize_padding_top", ValueType::kInt},
    {"resizePaddingRight", "resize_padding_right", ValueType::kInt},
    {"resizePaddingBottom", "resize_padding_bottom", ValueType::kInt},
    {"fit", "fit", ValueType::kString},
    // 按钮外观（outline / primary / subtle / flat / ghost）。XML 里写
    // `style="primary"` 是最自然的一处——它就是一个名字，不是数字。
    {"style", "style", ValueType::kString},
    // 按钮跳转目标。存成字符串原样带回去，点击时由脚本自己解释。
    {"href", "href", ValueType::kString},
    {"iconPlacement", "icon_placement", ValueType::kString},
    {"icon_placement", "icon_placement", ValueType::kString},
    // ── 尺寸 ──
    // width / height 是 `kSize`：既能是数字（`width="46"` → 读回来 46，
    // 脚本里 `w.width + 1` 得 47），也能是关键字（`width="match"`）。
    // 见 `format.h` 里 kSize 那段。
    {"width", "width", ValueType::kSize},
    {"height", "height", ValueType::kSize},
    {"minWidth", "min_width", ValueType::kInt},
    {"min_width", "min_width", ValueType::kInt},
    {"minHeight", "min_height", ValueType::kInt},
    {"min_height", "min_height", ValueType::kInt},
    {"padding", "padding", ValueType::kInt},
    {"paddingLeft", "padding_left", ValueType::kInt},
    {"padding_left", "padding_left", ValueType::kInt},
    {"paddingTop", "padding_top", ValueType::kInt},
    {"padding_top", "padding_top", ValueType::kInt},
    {"paddingRight", "padding_right", ValueType::kInt},
    {"padding_right", "padding_right", ValueType::kInt},
    {"paddingBottom", "padding_bottom", ValueType::kInt},
    {"padding_bottom", "padding_bottom", ValueType::kInt},
    {"margin", "margin", ValueType::kInt},
    {"marginLeft", "margin_left", ValueType::kInt},
    {"margin_left", "margin_left", ValueType::kInt},
    {"marginTop", "margin_top", ValueType::kInt},
    {"margin_top", "margin_top", ValueType::kInt},
    {"marginRight", "margin_right", ValueType::kInt},
    {"margin_right", "margin_right", ValueType::kInt},
    {"marginBottom", "margin_bottom", ValueType::kInt},
    {"margin_bottom", "margin_bottom", ValueType::kInt},
    {"x", "x", ValueType::kInt},
    {"y", "y", ValueType::kInt},
    {"fontSize", "font_size", ValueType::kInt},
    {"font_size", "font_size", ValueType::kInt},
    {"textSize", "font_size", ValueType::kInt},
    // ── 代码编辑器 ──
    {"language", "language", ValueType::kString},
    {"mode", "mode", ValueType::kString},
    {"splitRatio", "split_ratio", ValueType::kFloat},
    {"split_ratio", "split_ratio", ValueType::kFloat},
    {"syncScroll", "sync_scroll", ValueType::kBool},
    {"sync_scroll", "sync_scroll", ValueType::kBool},
    {"gitPath", "git_path", ValueType::kString},
    {"git_path", "git_path", ValueType::kString},
    {"before", "before", ValueType::kString},
    {"after", "after", ValueType::kString},
    {"beforeTitle", "before_title", ValueType::kString},
    {"before_title", "before_title", ValueType::kString},
    {"afterTitle", "after_title", ValueType::kString},
    {"after_title", "after_title", ValueType::kString},
    {"lineHeight", "line_height", ValueType::kInt},
    {"line_height", "line_height", ValueType::kInt},
    {"tabSize", "tab_size", ValueType::kInt},
    {"tab_size", "tab_size", ValueType::kInt},
    {"borderWidth", "border_width", ValueType::kInt},
    {"border_width", "border_width", ValueType::kInt},
    {"borderRadius", "border_radius", ValueType::kInt},
    {"border_radius", "border_radius", ValueType::kInt},
    {"iconSize", "icon_size", ValueType::kInt},
    {"icon_size", "icon_size", ValueType::kInt},
    {"iconGap", "icon_gap", ValueType::kInt},
    {"icon_gap", "icon_gap", ValueType::kInt},
    // 输入框尾部图标（搜索框那个放大镜）。XML 里写得出名字就设得了，
    // 否则「搜索框」这类常见形态必须回脚本里补一次。
    {"tailIcon", "tail_icon", ValueType::kString},
    {"tail_icon", "tail_icon", ValueType::kString},
    {"tailIconSize", "tail_icon_size", ValueType::kInt},
    {"tail_icon_size", "tail_icon_size", ValueType::kInt},
    {"tailIconGap", "tail_icon_gap", ValueType::kInt},
    {"tail_icon_gap", "tail_icon_gap", ValueType::kInt},
    {"boxSize", "box_size", ValueType::kInt},
    {"box_size", "box_size", ValueType::kInt},
    {"gap", "gap", ValueType::kInt},
    // `spacing` 是 Web 作者的写法，与 `gap` 同义（`GroupView::setProperty`
    // 两个名字都收）。
    {"spacing", "gap", ValueType::kInt},
    {"rowGap", "row_gap", ValueType::kInt},
    {"row_gap", "row_gap", ValueType::kInt},
    {"checkedIndex", "checked_index", ValueType::kInt},
    {"checked_index", "checked_index", ValueType::kInt},
    {"trackHeight", "track_height", ValueType::kInt},
    {"track_height", "track_height", ValueType::kInt},
    // 进度条的两种颜色：默认跟主题，写在这里让「整窗一条进度条」那种
    // 特例（进度对话框）能用浅色轨道，否则深色主题下文字压在强调色上
    // 几乎看不清。
    {"trackColor", "track_color", ValueType::kString},
    {"track_color", "track_color", ValueType::kString},
    {"fillColor", "fill_color", ValueType::kString},
    {"fill_color", "fill_color", ValueType::kString},
    {"thumbRadius", "thumb_radius", ValueType::kInt},
    {"thumb_radius", "thumb_radius", ValueType::kInt},
    {"rowHeight", "row_height", ValueType::kInt},
    {"row_height", "row_height", ValueType::kInt},
    // 主轴方向项与项之间的间距（横向列表里就是项之间的距离）。
    {"rowGap", "row_gap", ValueType::kInt},
    {"row_gap", "row_gap", ValueType::kInt},
    {"padX", "pad_x", ValueType::kInt},
    {"pad_x", "pad_x", ValueType::kInt},
    // 网格：交叉轴上一排放几项。
    {"columns", "columns", ValueType::kInt},
    {"padY", "pad_y", ValueType::kInt},
    {"pad_y", "pad_y", ValueType::kInt},
    {"nodePadX", "node_pad_x", ValueType::kInt},
    {"node_pad_x", "node_pad_x", ValueType::kInt},
    {"nodePadY", "node_pad_y", ValueType::kInt},
    {"node_pad_y", "node_pad_y", ValueType::kInt},
    {"nodeGap", "node_gap", ValueType::kInt},
    {"node_gap", "node_gap", ValueType::kInt},
    {"titleHeight", "title_height", ValueType::kInt},
    {"title_height", "title_height", ValueType::kInt},
    {"inset", "inset", ValueType::kInt},
    {"tagHeight", "tag_height", ValueType::kInt},
    {"tag_height", "tag_height", ValueType::kInt},
    // ── 状态栏字段（`StatusBar` 自绘形态）──
    //
    // 与原版 `StatusFields` / `StatusStyle` 同名同义：`left` 是路径、
    // `tag` + `badges` 是胶囊、`right` 是右侧一段。
    {"left", "left", ValueType::kString},
    {"tag", "tag", ValueType::kString},
    {"right", "right", ValueType::kString},
    {"badges", "badges", ValueType::kStringList},
    {"showHome", "show_home", ValueType::kBool},
    {"show_home", "show_home", ValueType::kBool},
    {"tagPadX", "tag_pad_x", ValueType::kInt},
    {"tag_pad_x", "tag_pad_x", ValueType::kInt},
    {"tagRadius", "tag_radius", ValueType::kInt},
    {"tag_radius", "tag_radius", ValueType::kInt},
    {"cardRadius", "card_radius", ValueType::kInt},
    {"card_radius", "card_radius", ValueType::kInt},
    {"edgePad", "edge_pad", ValueType::kInt},
    {"edge_pad", "edge_pad", ValueType::kInt},
    {"expandedWidth", "expanded_width", ValueType::kInt},
    {"expanded_width", "expanded_width", ValueType::kInt},
    // ── 看图控件（PhotoView）──
    //
    // `zoom` / `rotation` / `fit` 三个是它的核心状态。`fit` 复用了上面
    // 图片控件那条（`fit="contain"` 与 `fit="true"` 不会同时出现在一份布局里，
    // 而按类型分派的是控件自己的 `setProperty`）。
    {"zoom", "zoom", ValueType::kFloat},
    {"rotation", "rotation", ValueType::kInt},
    {"panX", "pan_x", ValueType::kInt},
    {"pan_x", "pan_x", ValueType::kInt},
    {"panY", "pan_y", ValueType::kInt},
    {"pan_y", "pan_y", ValueType::kInt},
    {"gridZoom", "grid_zoom", ValueType::kFloat},
    {"grid_zoom", "grid_zoom", ValueType::kFloat},
    {"maxZoom", "max_zoom", ValueType::kFloat},
    {"max_zoom", "max_zoom", ValueType::kFloat},
    {"animationMs", "animation_ms", ValueType::kInt},
    {"animation_ms", "animation_ms", ValueType::kInt},
    {"wheelStep", "wheel_step", ValueType::kFloat},
    {"wheel_step", "wheel_step", ValueType::kFloat},
    {"zoomBadge", "zoom_badge", ValueType::kBool},
    {"zoom_badge", "zoom_badge", ValueType::kBool},
    {"fitUpscale", "fit_upscale", ValueType::kBool},
    {"fit_upscale", "fit_upscale", ValueType::kBool},
    {"interactive", "interactive", ValueType::kBool},
    {"cardIconSize", "card_icon_size", ValueType::kInt},
    {"card_icon_size", "card_icon_size", ValueType::kInt},
    // ── 数值 ──
    {"weight", "weight", ValueType::kFloat},
    {"value", "value", ValueType::kFloat},
    // 不定态进度条的相位。可写不是为了在 XML 里定死它（那样色带就停在
    // 某处不动），而是为了让「词汇表」与「运行期认的属性」保持一致：
    // 漏一条的症状是同一份布局经 XML 与经脚本得到不同结果。
    {"phase", "phase", ValueType::kFloat},
    {"selected", "selected", ValueType::kInt},
    // 滚动位置（像素）。XML 里写它是为了「打开就停在某处」，脚本侧可写可读。
    {"scroll", "scroll", ValueType::kInt},
    {"scrollY", "scroll", ValueType::kInt},
    {"scrollX", "scroll_x", ValueType::kInt},
    {"scroll_x", "scroll_x", ValueType::kInt},
    // 树的层级缩进（设计值，px）与页签条高度。
    {"indent", "indent", ValueType::kInt},
    {"tabHeight", "tab_height", ValueType::kInt},
    {"tab_height", "tab_height", ValueType::kInt},
    // ── 布尔 ──
    // 这一列就是早先运行期那张硬编码清单。区别是现在它是**唯一的**真相，
    // 而且类型跟着值一起进产物，运行期没有第二处要维护。
    {"bold", "bold", ValueType::kBool},
    {"fontFamily", "font_family", ValueType::kString},
    {"font_family", "font_family", ValueType::kString},
    {"readOnly", "read_only", ValueType::kBool},
    {"read_only", "read_only", ValueType::kBool},
    {"readonly", "read_only", ValueType::kBool},
    {"lineNumbers", "line_numbers", ValueType::kBool},
    {"line_numbers", "line_numbers", ValueType::kBool},
    {"showLineNumbers", "line_numbers", ValueType::kBool},
    {"show_line_numbers", "line_numbers", ValueType::kBool},
    {"highlight", "highlight", ValueType::kBool},
    {"visible", "visible", ValueType::kBool},
    {"enabled", "enabled", ValueType::kBool},
    {"dragable", "dragable", ValueType::kBool},
    {"ellipsis", "ellipsis", ValueType::kBool},
    {"checked", "checked", ValueType::kBool},
    {"radio", "radio", ValueType::kBool},
    {"indeterminate", "indeterminate", ValueType::kBool},
    {"centered", "centered", ValueType::kBool},
    {"collapsed", "collapsed", ValueType::kBool},
    {"password", "password", ValueType::kBool},
    {"multiline", "multiline", ValueType::kBool},
    // 树：`expanded="true"` 打开时全展开。单行的展开状态由 `selected` 沿着
    // 祖先链展开——XML 里写不出「第 3 行展开、第 4 行不展开」那种粒度。
    {"expanded", "expanded", ValueType::kBool},
    // 点一行要不要顺带折叠（导航型树要关掉，折叠交给箭头）。
    {"toggleOnPress", "toggle_on_press", ValueType::kBool},
    {"toggle_on_press", "toggle_on_press", ValueType::kBool},
    // 面包屑首段左侧的应用图标（资源名）。
    {"leadIcon", "lead_icon", ValueType::kString},
    {"lead_icon", "lead_icon", ValueType::kString},
    // 面包屑条上的返回按钮与搜索框（原版 `BreadcrumbBar` 把它们画在同一条里）。
    {"showBack", "show_back", ValueType::kBool},
    {"show_back", "show_back", ValueType::kBool},
    {"backEnabled", "back_enabled", ValueType::kBool},
    {"back_enabled", "back_enabled", ValueType::kBool},
    {"backIcon", "back_icon", ValueType::kString},
    {"back_icon", "back_icon", ValueType::kString},
    {"showSearch", "show_search", ValueType::kBool},
    {"show_search", "show_search", ValueType::kBool},
    {"searchCue", "search_cue", ValueType::kString},
    {"search_cue", "search_cue", ValueType::kString},
    {"searchText", "search_text", ValueType::kString},
    {"search_text", "search_text", ValueType::kString},
    {"searchWidth", "search_width", ValueType::kInt},
    {"search_width", "search_width", ValueType::kInt},
    // ── 列表 ──
    {"items", "items", ValueType::kStringList},
    {"segments", "segments", ValueType::kStringList},
};

const Attribute* findAttribute(const std::string& name) {
  for (const Attribute& entry : kAttributes) {
    if (name == entry.name) return &entry;
  }
  return nullptr;
}

}  // namespace

const char* kindOfTag(const std::string& tag) {
  for (const Tag& entry : kTags) {
    if (tag == entry.name) return entry.kind;
  }
  return nullptr;
}

std::string tagNames() {
  std::string out;
  for (const Tag& entry : kTags) {
    if (!out.empty()) out += ", ";
    out += entry.name;
  }
  return out;
}

bool specOfAttribute(const std::string& name, AttributeSpec* out) {
  const Attribute* found = findAttribute(name);
  if (found == nullptr) return false;
  out->canonical = found->canonical;
  out->type = found->type;
  return true;
}

int expandAttribute(const std::string& name, AttributeSpec* out) {
  // 两个简写：一条属性变成两条。这里不把它们放进 kAttributes，因为它们的
  // 规范名是空串——放进去会让 `specOfAttribute` 返回一条谁也设不了的属性。
  static const char* const kPairs[][3] = {
      {"paddingHorizontal", "padding_left", "padding_right"},
      {"paddingVertical", "padding_top", "padding_bottom"},
  };
  for (const auto& pair : kPairs) {
    if (name != pair[0]) continue;
    AttributeSpec first{};
    AttributeSpec second{};
    if (!specOfAttribute(pair[1], &first) ||
        !specOfAttribute(pair[2], &second)) {
      return 0;
    }
    out[0] = first;
    out[1] = second;
    return 2;
  }
  if (!specOfAttribute(name, &out[0])) return 0;
  return 1;
}

std::string attributeNames() {
  std::string out;
  for (const Attribute& entry : kAttributes) {
    if (!out.empty()) out += ", ";
    out += entry.name;
  }
  // 简写也要列：它们是作者真的会写的名字。
  out += ", paddingHorizontal, paddingVertical";
  return out;
}

}  // namespace layoutc
