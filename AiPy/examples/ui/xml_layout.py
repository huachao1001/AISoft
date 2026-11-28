# `ui` 的 XML 布局示例：界面描述在 `assets/main.xml`，行为在脚本里。
#
# ── 这个文件要证明的事 ──
#
# 1. **XML 是资源，不是代码**：`assets/main.xml` 在打包时被编进 exe，
#    运行时 `ui.load("main")` 取出来解析成 View 树。改布局不需要碰 C++。
# 2. **XML 只管结构与外观**：回调按 id 找回控件再赋值。XML 里塞不进函数，
#    所以这里没有「onClick="handler"」那种半截映射。
# 3. **属性照旧驱动系统行为**：`dragable="true"` 与 `role="maximize"` 写在
#    XML 里，效果与脚本里赋值完全相同——因为它们是同一个字段。
#
# 想看不带 XML 的写法：同目录的 `dashboard.py` 那份更完整（含输入框与自绘）。
#
# ── 这个窗口会一直开着 ──
#
# 它不自己关。`show()` 阻塞在消息循环里，直到用户点 × 或 Alt+F4。
# 测试用「跑一会儿仍在运行」来判断它是对的，不需要示例自己退出。
import ui

win = ui.window("XML 布局")
win.width = 720
win.height = 480

root = ui.load("main")

# 按 id 找回控件。`find` 是深度优先，找不到返回 None。
field = root.find("field")
status = root.find("status")
action = root.find("action")
chip = root.find("chip")


def on_action(ev):
    status.text = "你输入的是：" + field.text


action.on_click = on_action


# 自定义绘制：XML 只给了这块的尺寸，画什么由脚本决定。
def paint_chip(p):
    p.fill_round_rect(0, 0, p.width, p.height, 8, "#E3F2FD")
    p.ellipse(12, 14, 16, 16, "#1E88E5")
    p.text("这块是 on_paint 画的", 40, 0, p.width - 48, p.height, 14,
           "#1E88E5", "left")


chip.on_paint = paint_chip

win.set_content(root)

# 打印几条可断言的证据：布局真的从资源里加载出来了。
#
# 必须在 show() **之前**打：show() 阻塞在消息循环里，窗口开着时它不会返回
# ——而测试正是要在那个时刻看到这些行。写在 show() 之后的话，只有用户关窗
# 之后才会有输出，于是「窗口开着」的那段时间里测试什么也读不到。
print("loaded:" + root.kind)
print("field:" + field.text)
print("bar_dragable:" + str(root.find("bar").dragable))

# 最后一句进消息循环。返回时用户已经把窗口关掉了。
print("show:" + str(win.show()))
print("closed")
