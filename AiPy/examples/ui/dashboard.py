# `ui` 的完整示例：界面在 `assets/dashboard.xml`，行为在脚本里。
#
# ── 这个文件要证明的三件事 ──
#
# 1. **标题栏是拼出来的，不是控件**：XML 里那个 `bar` 只是一个 `dragable`
#    的 LinearLayout。换配色、换顺序、在左边塞一个搜索框，都只是改 XML。
# 2. **系统行为靠属性**：`dragable="true"` 让整条 bar 能拖动窗口（双击还能
#    最大化，右键弹系统菜单）；三个按钮里 `role="maximize"` 的那个会被系统
#    当成最大化按钮（悬停弹出贴靠浮层），另外两个由本库在点击时执行。
# 3. **事件就是普通函数**：`on_click` 收一个 `[x, y]` 列表。
#
# ── 这个窗口会一直开着 ──
#
# 它不自己关。`show()` 阻塞在消息循环里，直到用户点 × 或 Alt+F4——这才是
# 「一个窗口」该有的行为。曾经为了能让自动化测试跑完，这里写过
# `win.after(2000, ...)` 自己关窗，结果是手工双击时窗口闪一下就没了。
# 测试改用「跑一会儿仍在运行」来判断，见 `tests/libs/libtest.py` 的
# `run_briefly`。
import ui

win = ui.window("属性驱动的窗口")
win.width = 720
win.height = 480

root = ui.load("dashboard")

# 按 id 找回控件（深度优先，找不到返回 None）。
# XML 里塞不进函数，所以「哪个控件配哪个回调」只能在这一侧写。
field = root.find("field")
status = root.find("status")
heading = root.find("heading")
action = root.find("action")
chip = root.find("chip")


def on_click(ev):
    status.text = "点击位置 " + str(ev[0]) + ", " + str(ev[1])
    heading.text = "你输入的是：" + field.text


action.on_click = on_click
# ── 自定义绘制：不写 C++ 也能有新外观 ──
#
# `p.width` / `p.height` 是「正在画的这块有多大」，坐标原点在本视图左上角。
# 不要用 `v.bounds` 再相减：那要靠一个全局变量记住「当前画的是谁」，而它在
# 回调之外就过期了。
def paint_chip(p):
    p.fill_round_rect(0, 0, p.width, p.height, 8, "#E3F2FD")
    p.ellipse(12, 12, 16, 16, "#1E88E5")
    p.text("这段是 on_paint 画的", 40, 0, p.width - 48, p.height, 14, "#1E88E5")


chip.on_paint = paint_chip

win.set_content(root)

# 打印证据：布局真的从资源里加载出来了。
#
# 必须在 show() **之前**打——show() 阻塞在消息循环里，窗口开着时它不返回，
# 而测试正是要在那个时刻读到这些行。
print("loaded:" + root.kind)
print("field:" + field.text)
print("bar_dragable:" + str(root.find("bar").dragable))

# 最后一句进消息循环。返回时用户已经把窗口关掉了。
print("show:" + str(win.show()))
print("closed")
