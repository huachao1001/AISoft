# CodeView 的 Markdown 示例。切换源码、预览和双栏时保持阅读进度。
# 只需单独渲染时使用 ui.markdown_preview(SOURCE)。
#
# 滚动两种模式：
#   1. 高度由窗口分配（height = "match"）：内容溢出时由控件自身显示滚动条；
#   2. 自适应高度（auto_height = True 或 height = "wrap"）：高度随内容，
#      自身不画滚动条，由外层 ScrollView 等父视图负责滚动。
import ui

# 同一份定义在教程的代码块里展示，在文末作为真正的引用定义生效。
REFERENCE_DEFINITIONS = (
    "[box]: assets/logo.svg \"归档盒\"\n"
    "[spec]: https://spec.commonmark.org/ \"规范\"\n"
    "[CommonMark]: https://commonmark.org/\n"
    "[GitHub]: https://github.com/\n"
)

SOURCE = (
    "# MarkdownPreview 完整语法演示 😀\n\n"
    "![山湖落日与帆船](assets/lake.png \"山湖落日\")\n\n"
    "*图 1　山湖落日。拖动中间的分隔条，观察图片如何随栏宽等比缩放。*\n\n"
    "## 引用式链接与图片\n\n"
    "先给地址起个名字。文末的四行定义不会直接显示，这里用代码块展示原文。\n\n"
    "```text\n" + REFERENCE_DEFINITIONS + "```\n\n"
    "再用 `[显示文字][名称]` 引用地址。开头加 `!` 就能显示图片。\n\n"
    "| 用途 | Markdown 写法 | 渲染效果 |\n"
    "| --- | --- | --- |\n"
    "| 完整引用 | `[查看规范][spec]` | [查看规范][spec] |\n"
    "| 复用地址 | `[阅读文档][spec]` | [阅读文档][spec] |\n"
    "| 折叠引用 | `[CommonMark][]` | [CommonMark][] |\n"
    "| 简写引用 | `[GitHub]` | [GitHub] |\n"
    "| 图片 | `![归档盒][box]` | ![归档盒][box] |\n"
    "| 图片链接 | `[![归档盒][box]][spec]` | [![归档盒][box]][spec] |\n\n"
    "点击“查看规范”、“阅读文档”或最后一行的图标，都会打开 `spec` 指向的同一个页面。\n\n"
    "## 行内图片与直接链接\n\n"
    "行内图片 ![归档盒](assets/logo.svg) 可以嵌在文字中间。\n\n"
    "[普通链接](https://example.com) · "
    "[带标题的链接](https://example.org \"示例站点\") · "
    "[带括号的地址](https://example.org/docs/v1_(draft))\n\n"
    "网址 <https://example.org>，邮箱 <user@example.com>。\n\n"
    "GitHub 风格的裸链接 https://openai.com\n\n"
    "## 段落与换行\n\n"
    "同一段文字可以在 Markdown 源码中分成几行书写。\n"
    "预览会根据栏宽重新排列文字，除最后一行外，其余各行两端对齐。\n"
    "英文单词和 `inline code` 会尽量保持完整，也可以穿插彩色 emoji 🎉🚀❤️。\n\n"
    "行尾留两个空格，  \n"
    "下一句就会另起一行。\\\n"
    "行尾加反斜杠也能换行。\n\n"
    "空一行就开始新的段落。\n\n"
    "## 标题的两种写法\n\n"
    "一级标题也可以这样写\n"
    "====================\n\n"
    "二级标题也可以这样写\n"
    "--------------------\n\n"
    "## 二级标题\n\n"
    "### 三级标题 ###\n\n"
    "#### 四级标题\n\n"
    "##### 五级标题\n\n"
    "###### 六级标题\n\n"
    "## 强调与转义\n\n"
    "**加粗** 与 __另一种加粗__，*斜体* 与 _另一种斜体_，"
    "***粗斜体*** 与 ___另一种粗斜体___。\n\n"
    "**加粗中也能嵌入 _斜体_**，链接里也可以有 [**重点**](https://example.com)。\n\n"
    "`行内代码`、``带 ` 反引号的行内代码``、"
    "转义字符 \\*不是斜体\\* 和 \\`不是代码\\`。\n\n"
    "字符实体 &lt;tag&gt;、A &amp; B、&copy;、&#9733;、&#x1F30A;。\n\n"
    "GitHub 风格的删除线可以用来标记变更。~~周五出发~~ 改为周六出发。\n\n"
    "## 列表\n\n"
    "### 无序列表\n\n"
    "- 整理行李\n"
    "  - 带上 **地图** 和 `路线.txt`\n"
    "  - 检查相机电量\n"
    "- 查询 [天气](https://example.com)\n\n"
    "* 星号也能开始列表\n"
    "+ 加号同样可以\n\n"
    "### 有序列表与混合嵌套\n\n"
    "1. 选定路线\n"
    "   - 环湖步道\n"
    "   - 森林小径\n"
    "2. 安排交通\n"
    "   1. 预订车票\n"
    "   2. 核对时间\n"
    "3. 出发\n\n"
    "4) 从指定序号继续\n"
    "5) 数字右侧也可以用右括号\n\n"
    "### 任务列表（GitHub 扩展）\n\n"
    "- [ ] 待办事项\n"
    "- [x] 已完成事项\n"
    "- [X] 大写 X 也表示已完成\n\n"
    "## 引用\n\n"
    "> 旅行笔记里可以包含 **加粗**、`代码` 与 [链接][spec]。\n"
    ">\n"
    "> 第二段从空引用行之后开始。\n"
    "> > 嵌套引用会再缩进一层。\n"
    "> 回到第一层引用。\n\n"
    "## 代码块\n\n"
    "### 反引号围栏与语言高亮\n\n"
    "```python\n"
    "def hello(name):\n"
    "    # 注释与缩进\n"
    "    for i in range(3):\n"
    "        print(\"hi\", name, \"😀\", i)\n"
    "```\n\n"
    "### 波浪线围栏\n\n"
    "~~~json\n"
    "{\"name\": \"MarkdownPreview\", \"ok\": true, \"count\": 3}\n"
    "~~~\n\n"
    "### 四个空格缩进\n\n"
    "    if ready:\n"
    "        print(\"go\")\n\n"
    "### 用更长的围栏展示围栏本身\n\n"
    "````\n"
    "```text\n"
    "# 这里的井号按原文显示\n"
    "```\n"
    "````\n\n"
    "## 表格（GitHub 扩展）\n\n"
    "| 列A | 列B | 列C |\n"
    "| :--- | :---: | ---: |\n"
    "| 左对齐 | 居中 | 右对齐 |\n"
    "| 值1 | *斜体* | `code` |\n"
    "| 值2 | **加粗** | [链接][spec] |\n"
    "| A \\| B | 转义后的竖线 | 42 |\n\n"
    "省略首尾竖线也能写表格。\n\n"
    "日期 | 里程\n"
    "--- | ---:\n"
    "周六 | 12 km\n"
    "周日 | 8 km\n\n"
    "## 分隔线\n\n"
    "三条短横线\n\n---\n\n"
    "带空格的星号\n\n* * *\n\n"
    "三条下划线\n\n___\n\n"
    "## 自定义语法与样式\n\n"
    ":::note **自定义块标题**\n"
    "提示块支持**行内 Markdown**。写下 `[[徽章]]` 就能显示 [[徽章]]。\n"
    ":::\n\n"
    "TODO 请在发布前 ==核对版本号==。\n\n"
    + REFERENCE_DEFINITIONS
)

# 在同一个列表里定义语法和样式。每项用一条 regex 匹配，scope 默认是 inline。
# group 为 1 时只显示第一个捕获组，省略时保留整个匹配（例如 TODO）。
CUSTOM_FORMATS = [
    {
        "name": "note",
        "scope": "block",
        "regex": "^:::note[ \\t]+([\\s\\S]+?)\\n:::$",
        "group": 1,
        "markdown": True,
        "pad_x": 10,
        "pad_y": 8,
        "margin_top": 6,
        "margin_bottom": 6,
    },
    {
        "name": "badge",
        "scope": "inline",
        "regex": "\\[\\[([^\\]]+)\\]\\]",
        "group": 1,
        "color": "#8250DF",
        "bold": True,
        "bg": "#F5F0FF",
        "border_color": "#8250DF",
        "border_width": 1,
        "border_radius": 4,
    },
    {
        "name": "highlight",
        "scope": "inline",
        "regex": "==([^=]+)==",
        "group": 1,
        "color": "#9A6700",
        "bold": True,
        "bg": "#FFF8C5",
    },
    {
        "name": "todo",
        "regex": "TODO",
        "color": "#CF222E",
        "bold": True,
    },
]

# 主题只调整外观。所有主题共用上面定义的 Markdown 语法。
PRESETS = [
    ("默认样式", {}),
    ("综合主题", {
        "font_family": "Microsoft YaHei",
        "body_bg": "#FAFAFA",
        "body_border": "#D0D7DE",
        "body_border_width": 1,
        "body_radius": 6,
        "strong_bg": "#FFF8C5",
        "strong_border": "#D4A72C",
        "strong_border_width": 1,
        "strong_radius": 3,
        "strong_italic": True,
        "emphasis_color": "#8250DF",
        "emphasis_font": "KaiTi",
        "emphasis_bg": "#F5F0FF",
        "emphasis_radius": 3,
        "inline_code_bg": "#F3F4F6",
        "inline_code_border": "#D0D7DE",
        "inline_code_border_width": 1,
        "inline_code_radius": 4,
        "link_bg": "#DDF4FF",
        "link_border": "#54AEFF",
        "link_border_width": 1,
        "link_radius": 3,
        "heading_font": "SimHei",
        "heading_color": "#0B3D91",
        "code_font": "Consolas",
        "code_border_width": 2,
        "code_italic": True,
        "quote_bg": "#F0F7FF",
        "quote_radius": 4,
        "quote_bold": True,
        "table_bg": "#FFFFFF",
        "table_header_bg": "#E6F0FF",
        "table_header_color": "#0550AE",
        "table_header_italic": True,
        "table_radius": 4,
    }),
    ("蓝紫主题", {
        "body": "#1F2937",
        "strong": "#111827",
        "link": "#7C3AED",
        "inline_code": "#C026D3",
        "code_bg": "#F5F3FF",
        "code_border": "#DDD6FE",
        "quote_text": "#4B5563",
        "quote_bar": "#A78BFA",
        "heading_sizes": [24, 20, 18, 16, 15, 14],
        "selection": "#337C3AED",
    }),
    ("紧凑排版", {
        "paragraph_gap": 2,
        "heading_top_gap": 2,
        "heading_bottom_gap": 0,
        "heading_line_extra": 5,
        "heading_sizes": [18, 16, 15, 14, 14, 14],
        "code_outer_gap": 3,
        "code_gap": 4,
        "code_pad_x": 8,
        "code_radius": 4,
        "code_font_size": 12,
        "code_line_height": 16,
        "quote_top_gap": 1,
        "quote_bottom_gap": 2,
        "quote_indent": 10,
        "rule_top_gap": 2,
        "rule_bottom_gap": 4,
        "list_gap": 0,
        "list_indent": 4,
        "list_depth_indent": 10,
        "table_top_gap": 1,
        "table_bottom_gap": 4,
    }),
    ("卡片主题", {
        "font_family": "Microsoft YaHei",
        "body_bg": "#FFFFFF",
        "body_border": "#D0D7DE",
        "body_border_width": 1,
        "body_radius": 6,
        "strong_bg": "#FFF8C5",
        "strong_border": "#D4A72C",
        "strong_radius": 3,
        "strong_italic": True,
        "emphasis_color": "#8250DF",
        "emphasis_font": "Microsoft YaHei",
        "inline_code_bg": "#F3F4F6",
        "inline_code_border": "#D0D7DE",
        "inline_code_border_width": 1,
        "inline_code_radius": 4,
        "link_bg": "#DDF4FF",
        "link_radius": 3,
        "heading_font": "Microsoft YaHei",
        "code_font": "Consolas",
        "code_border_width": 2,
        "code_italic": True,
        "quote_bg": "#F0F7FF",
        "quote_radius": 4,
        "quote_bold": True,
        "table_bg": "#FFFFFF",
        "table_header_color": "#0550AE",
        "table_header_italic": True,
        "table_radius": 4,
    }),
]

win = ui.window("MarkdownPreview 完整语法与样式演示")
win.width = 1210
win.height = 720
root = ui.group()
root.orientation = "vertical"
toolbar = ui.view()
toolbar.width = "match"
toolbar.height = 58

# 工具栏以外的空间全部留给两栏。默认 1:1，拖动分隔条后按新比例缩放。
panes = ui.code_view(SOURCE, "markdown", "split")
panes.read_only = True
panes.width = "match"
panes.height = "match"
# 联动以各级标题为锚点，两个标题间按段内百分比对齐。没有标题时按全篇比例对齐。
# 可用 panes.split_ratio = 0.4 调整左栏占比，panes.sync_scroll = False 关闭联动。
source = panes.left
md = panes.right
splitter = panes.splitter

names = []
for item in PRESETS:
    names.append(item[0])

style_label = ui.label("样式预设：")
style_label.x = 16
style_label.y = 19
style_label.width = 84
style_label.height = 22

picker = ui.combo(names)
picker.x = 102
picker.y = 12
picker.width = 240
picker.height = 34
picker.selected = 0

modes = ui.combo(["双栏对照", "仅源码", "仅预览"])
modes.x = 360
modes.y = 12
modes.width = 136
modes.height = 34
modes.selected = 0
linked = ui.checkbox("联动滚动")
linked.x = 512
linked.y = 12
linked.width = 122
linked.height = 34
linked.checked = True


def change_mode(index):
    panes.mode = ["split", "editor", "preview"][index]


def change_sync(checked):
    panes.sync_scroll = checked


modes.on_change = change_mode
linked.on_change = change_sync

# 左侧：代码视图显示原始 Markdown 源码（只读、带行号与语法高亮）。
source.font_size = 13
source.line_height = 20
source.tab_size = 4
source.pad_x = 12
source.line_numbers = True
source.highlight = True

# 右侧仍是独立的 MarkdownPreview，随栏宽重新换行。
md.font_size = 14
md.selectable = True

toolbar.add(style_label)
toolbar.add(picker)
toolbar.add(modes)
toolbar.add(linked)
root.add(toolbar)
root.add(panes)
win.set_content(root)
win.layout()

all_plain = md.plain_text
print("kind:" + md.kind)
print("source_kind:" + source.kind)
print("source_readonly:" + str(source.read_only))
print("source_language:" + source.language)
print("source_has:" + str("## 二级标题" in source.text) + "|" +
      str("```python" in source.text) + "|" +
      str("| 列A |" in source.text))
print("height_pos:" + str(md.content_height > 100))
print("selectable:" + str(md.selectable))
print("plain_has:" + str("重点" in all_plain) + "|" +
      str("**" not in all_plain))
print("syntax_has:" +
      str("粗斜体" in all_plain) + "|" +
      str("嵌套引用" in all_plain) + "|" +
      str("带 ` 反引号" in all_plain) + "|" +
      str("已完成事项" in all_plain))
print("table_has:" + str("列A" in all_plain) + "|" +
      str("值2" in all_plain))
print("link_text_only:" + str("普通链接" in all_plain) + "|" +
      str("(https://example.com)" not in all_plain) + "|" +
      str("assets/lake.png" not in all_plain))
picture = md.layout_lines[1]
print("image_fit:" + str(picture[0] == "山湖落日与帆船" and
                          picture[2] > 200 and picture[4] > 60 and
                          abs(picture[2] * 280 - picture[4] * 900) < 1800))
# 代码块和表格中的写法应保留原文，只有右栏的效果才生成链接。
targets = []
for link in md.links:
    targets.append(link[4])
spec = "https://spec.commonmark.org/"
print("references:" + str(targets[:5] == [
    spec, spec, "https://commonmark.org/", "https://github.com/", spec]))
print("reference_demo:" + str("[box]: assets/logo.svg" in all_plain and
                              "[![归档盒][box]][spec]" in all_plain and
                              md.tables[0][4] == 7 and md.tables[0][5] == 3))
tasks = md.tasks
print("tasks:" + str(len(tasks)) + "|" + str(tasks[0][4]) + "," +
      str(tasks[1][4]) + "," + str(tasks[2][4]))
print("scroll_modes:" + str(md.scrollable))
print("splitter_cursor:" + str(splitter.cursor))
print("split_layout:" + str(source.bounds[2] == splitter.bounds[0]) + "|" +
      str(splitter.bounds[2] == md.bounds[0] and splitter.bounds[2] > splitter.bounds[0]))
print("split_equal:" + str(abs((source.bounds[2] - source.bounds[0]) -
                               (md.bounds[2] - md.bounds[0])) <= 1))
print("split_fill:" + str(source.bounds[0] == 0 and md.bounds[2] == root.bounds[2]
                          and source.bounds[1] == md.bounds[1] == toolbar.bounds[3]
                          and source.bounds[3] == md.bounds[3] == root.bounds[3]))
md.select_all()
print("selected_len_pos:" + str(len(md.selected) > 0))
md.selection = [0, 3]
print("selected_head:" + md.selected)
md.selection = None

# 渲染样式接口：与 CodeEditor 高亮配置同形，可增量 set_style / get_style /
# reset_style / load_style，也可直接读写 render_style 属性。
default_style = md.get_style()
print("style_default:" + default_style["body"])
print("style_set:" + str(md.set_style(
    {"link": "#7C3AED", "code_bg": "#F5F3FF", "heading_bold": False})))
custom_style = md.get_style()
print("style_custom:" + custom_style["link"] + "|" +
      custom_style["code_bg"])
print("style_keep:" + custom_style["body"])
print("style_flag:" + str(custom_style["heading_bold"]))
md.render_style = {"quote_bar": "#123456"}
print("style_prop:" + md.render_style["quote_bar"])
print("style_reset:" + str(md.reset_style()))
print("style_after:" + md.get_style()["link"])

# 自定义语法与标准 Markdown 的样式可以一起配置。
print("ext_style:" + str(md.set_style({
    "font_family": "Microsoft YaHei",
    "body_italic": True,
    "body_bg": "#FAFAFA",
    "body_border": "#D0D7DE",
    "body_border_width": 1,
    "strong_bg": "#FFF8C5",
    "inline_code_border": "#CCCCCC",
    "custom_formats": CUSTOM_FORMATS,
})))
ext = md.get_style()
print("ext_values:" + ext["font_family"] + "|" +
      str(ext["body_italic"]) + "|" + ext["body_border"] + "|" +
      str(ext["body_border_width"]) + "|" + ext["strong_bg"])
formats = ext["custom_formats"]
print("ext_formats:" + str(len(formats)) + "|" + formats[3]["regex"] +
      "|" + str(formats[3]["bold"]) + "|" + str(formats[3]["group"]))
print("ext_bad:" + str(md.set_style({"custom_formats": [{"regex": "(("}]})))
print("ext_reset:" + str(md.reset_style()))
after_ext = md.get_style()
print("ext_after:" + str(len(after_ext["custom_formats"])) + "|" +
      str(after_ext["font_family"] == ""))
print("code_languages:" + str("python" in md.languages))


def on_preset(index):
    item = PRESETS[index]
    md.reset_style()
    md.set_style({"custom_formats": CUSTOM_FORMATS})
    if len(item[1]) > 0:
        md.set_style(item[1])
    md.scroll = 0
    md.invalidate()


picker.on_change = on_preset
# 初始保留普通 Markdown 的排版。
on_preset(picker.selected)
initial_style = md.get_style()
print("heading_clear:" + str(initial_style["heading_bg"] == "" and
                             initial_style["heading_border"] == "" and
                             initial_style["heading_border_width"] == 0))
print("preset_initial:" + str(initial_style["body_bg"] == "" and
                              initial_style["body_border"] == "" and
                              not initial_style["heading_italic"] and
                              initial_style["strong_bg"] == ""))
print("preset_formats:" + str(len(initial_style["custom_formats"])) + "|" +
      initial_style["custom_formats"][0]["name"] + "|" +
      initial_style["custom_formats"][0]["scope"] + "|" +
      str("end_regex" not in initial_style["custom_formats"][0]) + "|" +
      initial_style["custom_formats"][1]["name"] + "|" +
      str(initial_style["custom_formats"][1]["group"]))
applied_plain = md.plain_text
print("custom_fmt:" + str("自定义块标题" in applied_plain) + "|" +
      str(":::" not in applied_plain) + "|" +
      str("[[徽章]]" in applied_plain and "显示 徽章" in applied_plain) + "|" +
      str("==" not in applied_plain) + "|" +
      str("行内 Markdown" in applied_plain) + "|" +
      str("核对版本号" in applied_plain and "TODO" in applied_plain))
win.show()
