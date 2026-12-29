# CodeEditor 配置化多语言高亮演示。
#
# 语言高亮完全由 `widgets/code/languages/*.json` 里的正则规则和颜色驱动：
# 这里只放常用语言的示例文本，逐一切换验证都能提取出高亮片段，然后循环展示。
import ui

SAMPLES = [
    ("python",
     "def hello(name):\n"
     "    # greet\n"
     "    return \"Hi \" + name\n"),
    ("javascript",
     "function add(a, b) {\n"
     "  // sum\n"
     "  return a + b;\n"
     "}\n"),
    ("typescript",
     "interface User { id: number }\n"
     "const user: User = { id: 1 };\n"),
    ("cpp",
     "#include <iostream>\n"
     "int main() {\n"
     "  // hello\n"
     "  return 0;\n"
     "}\n"),
    ("csharp",
     "public class Demo {\n"
     "  // hello\n"
     "  public int Value = 1;\n"
     "}\n"),
    ("java",
     "public class Demo {\n"
     "  // hello\n"
     "  public static void main(String[] args) {}\n"
     "}\n"),
    ("go",
     "package main\n"
     "// hello\n"
     "func main() { println(\"hi\") }\n"),
    ("rust",
     "fn main() {\n"
     "    // hello\n"
     "    let count = 42;\n"
     "}\n"),
    ("json",
     "{\n"
     "  \"name\": \"demo\",\n"
     "  \"count\": 3\n"
     "}\n"),
    ("html",
     "<div class=\"box\">hello</div>\n"),
    ("css",
     ".box {\n"
     "  color: #333333;\n"
     "}\n"),
    ("sql",
     "SELECT id, name FROM users WHERE id = 1;\n"),
    ("shell",
     "#!/bin/sh\n"
     "# greet\n"
     "echo \"hello\"\n"),
    ("yaml",
     "name: demo\n"
     "count: 3\n"),
    ("markdown",
     "# 标题\n"
     "\n"
     "- 列表项\n"
     "\n"
     "`code` 和 **粗体**\n"),
]

win = ui.window("CodeEditor 配置演示")
win.width = 760
win.height = 600
root = ui.view()

names = []
for item in SAMPLES:
    names.append(item[0])

picker = ui.combo(names)
picker.x = 16
picker.y = 14
picker.width = 220
picker.height = 34
picker.selected = 0

ed = ui.code_editor("", "python")
ed.x = 16
ed.y = 62
ed.width = 728
ed.height = 522
ed.font_size = 14
ed.line_height = 21
ed.line_numbers = True
ed.read_only = True

root.add(picker)
root.add(ed)
win.set_content(root)

print("kind:" + ed.kind)
common = 0
all_spans = True
for item in SAMPLES:
    name = item[0]
    text = item[1]
    if name in ed.languages:
        common = common + 1
    ed.language = name
    ed.text = text
    has_spans = len(ed.highlight_spans) > 0
    print("sample:" + name + ":" + str(has_spans))
    if not has_spans:
        all_spans = False
print("common:" + str(common) + "/" + str(len(SAMPLES)))
print("all_spans:" + str(all_spans))
print("style:" + str(ed.read_only) + "|" + str(ed.line_numbers))
print("picker:" + str(len(picker.items)) + "|" + picker.text)


def on_language(index):
    item = SAMPLES[index]
    ed.language = item[0]
    ed.text = item[1]
    ed.invalidate()


picker.on_change = on_language
ed.language = SAMPLES[0][0]
ed.text = SAMPLES[0][1]
win.show()
