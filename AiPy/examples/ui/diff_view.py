# DiffView 示例：修改前 / 修改后并排对比。
# 与 Markdown 双栏共用分隔条和滚动联动。两侧按相同像素偏移对齐，
# 较短一侧到底后，另一侧仍可继续滚动。
import ui

SAMPLES = [
    ("python",
     "def greet(name):\n"
     "    # old comment\n"
     "    message = \"hello\"\n"
     "    return message\n",
     "def greet(name):\n"
     "    # new comment\n"
     "    message = \"hello \" + name\n"
     "    return message\n"),
    ("javascript",
     "function sum(a, b) {\n"
     "  // old\n"
     "  return a + b;\n"
     "}\n",
     "function sum(a, b) {\n"
     "  // new\n"
     "  const total = a + b;\n"
     "  return total;\n"
     "}\n"),
    ("json",
     "{\n"
     "  \"name\": \"demo\",\n"
     "  \"version\": 1\n"
     "}\n",
     "{\n"
     "  \"name\": \"demo\",\n"
     "  \"version\": 2,\n"
     "  \"enabled\": true\n"
     "}\n"),
]

win = ui.window("DiffView 修改对比演示")
win.width = 960
win.height = 600
root = ui.group()
root.orientation = "vertical"
toolbar = ui.view()
toolbar.width = "match"
toolbar.height = 88

names = []
for item in SAMPLES:
    names.append(item[0])

picker = ui.combo(names)
picker.x = 16
picker.y = 14
picker.width = 200
picker.height = 34
picker.selected = 0

path = ui.input()
path.cue = "输入 Git 仓库中的文件路径"
path.x = 228
path.y = 14
path.width = 380
path.height = 34
compare = ui.button("与 HEAD 对比")
compare.x = 620
compare.y = 14
compare.width = 134
compare.height = 34
linked = ui.checkbox("联动滚动")
linked.x = 768
linked.y = 14
linked.width = 124
linked.height = 34
linked.checked = True
status = ui.label("可选择样例，或输入本地文本文件路径比较 HEAD 和工作区。")
status.x = 16
status.y = 54
status.width = 900
status.height = 24

# 也可直接用 ui.code_view(文件路径, 语言, "git")，用 diff.load_git() 刷新。
diff = ui.code_view(SAMPLES[0][1], SAMPLES[0][0], "diff", SAMPLES[0][2])
diff.width = "match"
diff.height = "match"
diff.font_size = 14
diff.line_height = 21
diff.line_numbers = True
diff.highlight = True
diff.before_title = "修改前 (HEAD)"
diff.after_title = "修改后 (当前)"

toolbar.add(picker)
toolbar.add(path)
toolbar.add(compare)
toolbar.add(linked)
toolbar.add(status)
root.add(toolbar)
root.add(diff)
win.set_content(root)

print("kind:" + diff.kind)
print("language:" + diff.language)
print("removed:" + str(diff.removed_lines) + "|added:" + str(diff.added_lines))
print("lines:" + str(diff.line_count_before) + "|" + str(diff.line_count_after))
print("titles:" + diff.before_title + "|" + diff.after_title)
print("picker:" + str(len(picker.items)) + "|" + picker.text)


def on_language(index):
    item = SAMPLES[index]
    diff.language = item[0]
    diff.before = item[1]
    diff.after = item[2]
    diff.before_title = "修改前 (HEAD)"
    diff.after_title = "修改后 (当前)"
    status.text = "示例语言：" + item[0]
    diff.scroll = 0
    diff.invalidate()


def compare_file(event):
    if diff.load_git(path.text):
        status.text = "HEAD → 工作区    +" + str(diff.added_lines) + "  −" + str(diff.removed_lines)
    else:
        status.text = diff.git_error


def change_sync(checked):
    diff.sync_scroll = checked


compare.on_click = compare_file
linked.on_change = change_sync
picker.on_change = on_language
win.show()
