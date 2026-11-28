# `ui` 的完整示例：一个全部由属性拼出来的窗口。
#
# ── 这个文件要证明的三件事 ──
#
# 1. **标题栏是拼出来的，不是控件**：下面那个 `bar` 只是一个 `dragable` 的
#    group。换配色、换顺序、在左边塞一个搜索框，都只是改这几行脚本。
# 2. **系统行为靠属性**：`dragable` 让整条 bar 能拖动窗口（双击还能最大化，
#    右键弹系统菜单）；三个按钮里 `role = "maximize"` 的那个会被系统当成
#    最大化按钮（悬停弹出贴靠浮层），另外两个由本库在点击时执行。
# 3. **事件就是普通函数**：`on_click` 收一个 `[x, y]` 列表。
import ui

win = ui.window("属性驱动的窗口")
win.width = 720
win.height = 480

root = ui.view()
root.orientation = "vertical"
root.background = "#F7F7F7"

# ── 标题栏：一个 dragable 的容器 + 三个带 role 的按钮 ──
#
# 注意这里没有任何「标题栏控件」。系统只认 `dragable`，所以把 bar 换成
# `ui.view()`、竖着放、或者拆成左右两段，拖动照样能用。
bar = ui.group()
bar.dragable = True
bar.orientation = "horizontal"
bar.padding = 8
bar.background = "#FFFFFF"
bar.align = "center"

bar.add(ui.label("属性驱动的窗口")).weight = 1

# role 本身就是「系统按钮」的声明：不需要再写 on_click，窗口会动手。
minimize = ui.button("—")
minimize.role = "minimize"
minimize.width = 36
bar.add(minimize)

maximize = ui.button("□")
maximize.role = "maximize"
maximize.width = 36
bar.add(maximize)

close = ui.button("×")
close.role = "close"
close.width = 36
bar.add(close)

root.add(bar)

# ── 内容区 ──
body = ui.group()
body.padding = 20
body.weight = 1
body.background = "#F7F7F7"
root.add(body)

title = ui.label("在下面输入，点按钮把内容搬到这一行")
title.font_size = 16
body.add(title)

status = ui.label("")
status.foreground = "#1E88E5"
status.margin_top = 8
body.add(status)

# 输入框：真的能打字（点进去、退格、方向键、Home/End 都能用）。
field = ui.input("在这里打字")
field.width = "match"
field.height = 36
field.margin_top = 16
body.add(field)


def on_click(ev):
    status.text = "点击位置 " + str(ev[0]) + ", " + str(ev[1])
    title.text = "你输入的是：" + field.text


action = ui.button("把输入框的内容搬到标题")
action.width = "match"
action.height = 40
action.margin_top = 16
action.on_click = on_click
body.add(action)

# ── 自定义绘制：不写 C++ 也能有新外观 ──
#
# `p.width` / `p.height` 是「正在画的这块有多大」，坐标原点在本视图左上角。
# 不要用 `v.bounds` 再相减：那要靠一个全局变量记住「当前画的是谁」，而它在
# 回调之外就过期了。
def paint_chip(p):
    p.fill_round_rect(0, 0, p.width, p.height, 8, "#E3F2FD")
    p.ellipse(12, 12, 16, 16, "#1E88E5")
    p.text("这段是 on_paint 画的", 40, 0, p.width - 48, p.height, 14, "#1E88E5")


chip = ui.view()
chip.width = "match"
chip.height = 40
chip.margin_top = 16
chip.on_paint = paint_chip
body.add(chip)

win.set_content(root)


# ── 定时器 ──
#
# 窗口显示之后 2 秒自动关掉，这样这个示例可以放进自动化测试里实跑。
# 手工看界面时把这两行删掉即可。
def finish(_):
    print("closing")
    win.close()


win.after(2000, finish)

# 最后一句进消息循环，返回时窗口已经关掉了。
print("show:" + str(win.show()))
print("closed")
