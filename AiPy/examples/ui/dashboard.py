# `ui` 的完整示例：界面在 `assets/dashboard.xml`，行为在脚本里。
#
# ── 这个文件要证明的五件事 ──
#
# 1. **布局来自资源**：`ui.load("dashboard")` 从产物里取出编译后的二进制布局
#    建出 View 树。改布局不需要碰 C++。
# 2. **XML 只管结构与外观**：回调在这一侧按 id 找回控件再赋值（`on_click`）。
#    XML 里塞不进函数，硬加「事件名 → 函数名」的映射等于发明一门只有半截
#    能力的语言。
# 3. **重量级外观可以交给脚本**：`chip` 那块由 `on_paint` 自己画，XML 只给
#    尺寸与位置。
# 4. **每一种控件都出现过**：XML 里 23 个控件类各摆一份，这一侧逐页选中、
#    逐个读出它们的实际尺寸并打印。任何一个是 0×0 就说明它没被排出来。
# 5. **分类展示**：四个页签（输入 / 展示 / 列表 / 绘制）由 `TabView` 承载，
#    切页、页签文字、页的尺寸由脚本断言。
#
# ── 标题栏用系统的 ──
#
# 这份示例**不**自拼标题栏，所以窗口顶部就是 Windows 自己的 caption：最大化
# 按钮悬停弹贴靠浮层、双击标题栏最大化、右键弹系统菜单，全部由系统提供。
#
# 想看自绘标题栏：同目录的 `titlebar.py` + `assets/titlebar.xml`。那份配
# `win.system_frame = False`，把 caption 那一条让出来自己画。
#
# 两者不能并存，原因是贴靠浮层：它要求**客户区顶边就是窗口顶边**。留着系统
# caption 时，自绘按钮所在的客户区在它下面，Windows 不会为客户区里的
# `HTMAXBUTTON` 开浮层。实测过 `DwmExtendFrameIntoClientArea`、伪造
# `WM_GETTITLEBARINFOEX`、把按钮挪到客户区不同高度，全部无效；只有让 caption
# 带消失才行（详见 AGENTS.md）。
#
# ── 这个窗口会一直开着 ──
#
# 它不自己关。`show()` 阻塞在消息循环里，直到用户点 × 或 Alt+F4——这才是
# 「一个窗口」该有的行为。曾经为了能让自动化测试跑完，这里写过
# `win.after(2000, ...)` 自己关窗，结果是手工双击时窗口闪一下就没了。
# 测试改用「跑一会儿仍在运行」来判断，见 `tests/libs/test_util.py` 的
# `run_briefly`。
import time
import ui

win = ui.window("控件总览")
win.width = 960
win.height = 720

root = ui.load("dashboard")


# ── 按 id 找回控件 ──
#
# 深度优先，找不到返回 None。XML 里塞不进函数，所以「哪个控件配哪个回调」
# 只能在这一侧写。
def ref(name):
    return root.find(name)


status = ref("status")
heading = ref("heading")
field = ref("field")
action = ref("action")
cancel = ref("cancel")
crumb = ref("crumb")
level = ref("level")
progress = ref("progress")
busy = ref("busy")
mode = ref("mode")
files = ref("files")
tree = ref("tree")
scroller = ref("scroller")
pages = ref("pages")
remember = ref("remember")
radios = ref("radios")
panel = ref("panel")
card_fix = ref("card_fix")


# ── 事件：每个控件都有自己的回调属性 ──
#
# 名字是统一的五组：on_change（值变了）/ on_select（选了一项）/
# on_activate（确认了某项）/ on_input（文本被编辑）/ on_submit（回车）。
# 底下统一走 `setViewHandler`，控件类型不对时当场报「ui: slider 没有事件 …」，
# 而不是静默挂上一个永不触发的槽。
def on_action(ev):
    heading.text = "你输入的是：" + field.text
    status.text = "点击位置 " + str(ev[0]) + ", " + str(ev[1])


action.on_click = on_action


def on_cancel(ev):
    status.text = "已取消"


cancel.on_click = on_cancel


def on_crumb(index):
    status.text = "面包屑第 " + str(index) + " 段：" + crumb.segments[index]


crumb.on_select = on_crumb


def on_level(v):
    progress.value = v
    status.text = "滑块 " + str(v)


level.on_change = on_level


def on_mode(index):
    # 下拉框的回调参数是新的下标；文字要自己从 `text`（当前选中项）拿。
    status.text = "下拉第 " + str(index) + " 项：" + mode.text


mode.on_change = on_mode


def on_file(index):
    status.text = "文件第 " + str(index) + " 项：" + files.text


files.on_select = on_file


def on_node(index):
    status.text = "树第 " + str(index) + " 节点：" + tree.text


tree.on_select = on_node


def on_page(index):
    status.text = "切到第 " + str(index) + " 页：" + pages.tabs[index]


pages.on_change = on_page


def on_remember(v):
    status.text = "记住我 " + str(v)


remember.on_change = on_remember


def on_radio(v):
    status.text = "单选第 " + str(radios.checked_index) + " 项"


radios.on_change = on_radio


def on_card(v):
    status.text = "卡片 " + card_fix.text + " " + str(v)


card_fix.on_change = on_card


# ── 自定义绘制：不写 C++ 也能有新外观 ──
#
# `p.width` / `p.height` 是「正在画的这块有多大」，坐标原点在本视图左上角。
# 不要用 `v.bounds` 再相减：那要靠一个全局变量记住「当前画的是谁」，而它在
# 回调之外就过期了。
def paint_chip(p):
    # 颜色取主题里的当前项配色（AiZip 的 `currentBg` / `accent`），不要另造
    # 一支蓝：示例里出现第三种蓝，读者会以为库的主题本来就长这样。
    p.fill_round_rect(0, 0, p.width, p.height, 8, "#EFF6FF")
    p.ellipse(12, 12, 16, 16, "#2563EB")
    p.text("这段是 on_paint 画的", 40, 0, p.width - 48, p.height, 14, "#2563EB")


ref("chip").on_paint = paint_chip

win.set_content(root)

# ── 证据 ──
#
# 全部打在 show() **之前**——show() 阻塞在消息循环里，窗口开着时它不返回，
# 而测试正是要在那个时刻读到这些行。
print("loaded:" + root.kind)
print("field:" + field.text)
# 这份示例用系统标题栏：`system_frame` 保持默认的 True。
print("system_frame:" + str(win.system_frame))

# 必须先 layout() 一次，否则 bounds 全是 0（没有排布过）。
win.layout()
body = ref("body")
print("body_width:" + str(body.bounds[2] - body.bounds[0]))
print("body_kind:" + body.kind)

# ── 页签：分类展示的骨架 ──
#
# 页签文字来自每个页自己的 `text`（见 dashboard.xml 里 `text="输入"` 那几行）。
# 读 `tabs` 就是「页签条上真的写了什么」，与切页是不是真的生效合起来才算
# 「分类展示」成立。
print("tabs:" + "/".join(pages.tabs))
print("pages_kind:" + pages.kind)
print("page_selected:" + str(pages.selected))
print("page_box:" + str(pages.tab_box[3] - pages.tab_box[1]))
print("page1_kind:" + ref("page_input").kind)

# ── 每种控件都真的排出来了 ──
#
# 「示例里看不见某个控件」有两种原因：它没进 XML，或者它进了但尺寸是 0。
# 这一条把后者也判掉——逐个读宽高，全是正数才算「展示到了」。
#
# 分页签之后多一条约束：没选中的页被排成空矩形（那是 `TabView` 的语义），
# 所以必须**逐页选中再看**。那条循环本身也是「切页真的会重排」的判据。
#
# 为什么不打印每个控件的绝对坐标：那会随字体、DPI、窗口尺寸变化，写死就成
# 了「记住上一次的输出」。宽高为正是与渲染环境无关的那部分事实。
PAGES = [
    # 页签序号、页的 id、这一页里的控件
    (0, "page_input", ["text_box", "field", "secret", "pick_box", "remember",
                       "radios", "r1", "r2", "level", "mode"]),
    (1, "page_show", ["tag_ok", "tag_sync", "tag_new", "card_box", "card_fix",
                      "card_drop", "logo", "panel", "statusbar"]),
    (2, "page_list", ["files", "tree", "scroller"]),
    (3, "page_paint", ["progress", "busy", "legend", "chip"]),
]

sizes = []
drawn = 0
total = 0
for index, page_id, names in PAGES:
    pages.selected = index
    win.layout()
    page = ref(page_id)
    box = page.bounds
    sizes.append(page_id + ":" + str(box[2] - box[0]) + "x" + str(box[3] - box[1]))
    total += 1
    if box[2] - box[0] > 0 and box[3] - box[1] > 0:
        drawn += 1
    for name in names:
        view = ref(name)
        box = view.bounds
        sizes.append(name + ":" + str(box[2] - box[0]) + "x" + str(box[3] - box[1]))
        total += 1
        if box[2] - box[0] > 0 and box[3] - box[1] > 0:
            drawn += 1

# 容器类的三样单独算：它们不属于某一页，但同样必须排出来。
for name in ("body", "actions", "action"):
    box = ref(name).bounds
    sizes.append(name + ":" + str(box[2] - box[0]) + "x" + str(box[3] - box[1]))
    total += 1
    if box[2] - box[0] > 0 and box[3] - box[1] > 0:
        drawn += 1

print("sizes:" + " ".join(sizes))

# 一个汇总判据。写死的总数是有意的——XML 里少一个控件时这条会红，而「少了
# 一个」正是这次改动要防的那种退化。
print("drawn:" + str(drawn) + "/" + str(total))

# 回到第一页，让窗口开起来时停在「输入」那一页（与 XML 里的顺序一致）。
pages.selected = 0
win.layout()

# ── 控件真的能改：改一处，读一处 ──
#
# 光「画出来了」不够。这一串钉住的是「XML 里设的值真的进了控件字段」——
# 属性别名（textSize / borderRadius / checked 之类的转换）错一位就会在这里露。
print("crumb_segments:" + "/".join(crumb.segments))
print("radios_checked:" + str(radios.checked_index))
print("remember_checked:" + str(remember.checked))
print("mode_items:" + str(len(mode.items)) + "|" + mode.text)
print("files_count:" + str(files.count) + "|" + files.text)
print("level_value:" + str(level.value))
print("progress_value:" + str(progress.value))
print("panel_collapsed:" + str(panel.collapsed) + "|" + str(panel.expanded_width))
print("card_detail:" + card_fix.detail + "|" + str(card_fix.checked))
print("secret_password:" + str(ref("secret").password))
print("logo_fit:" + ref("logo").fit)
# 不定态进度条：`indeterminate` 与 `phase` 都可读——只写不读的话脚本没法写
# `p.phase = (p.phase + 0.04) % 1`，那条色带就会永远贴在左边不动。
print("busy:" + str(busy.indeterminate) + "|" + str(busy.phase))

# ── 滚动：三个可滚动控件的滚动条是同一条 ──
#
# `ListView` / `TreeView` 都继承 `ScrollView`，`ScrollView` 自己也出现在这一页
# 里。三者的判据相同：内容高度大于视口 → `scrollable` 为真，且滚动条的滑块
# 矩形落在控件里。浮层显隐（鼠标进出）由 check_ui 的用例守着——这里只验
# 「内容真的溢出了」这件与鼠标无关的事实。
print("files_scroll:" + str(files.scrollable) + "|" + str(files.content_height) +
      "|" + str(files.bounds[3] - files.bounds[1]))
print("tree_scroll:" + str(tree.scrollable) + "|" + str(tree.count) + "|" +
      str(tree.visible_count))
print("scroller_scroll:" + str(scroller.scrollable) + "|" +
      str(scroller.content_height) + "|" +
      str(scroller.bounds[3] - scroller.bounds[1]))

# ── 树：折叠只改「哪几行可见」 ──
#
# `expanded="true"` 在 XML 里，所以打开时全展开（8 行）。收起之后只剩两个
# 根（项目 / 构建），而 `count` 不变——这正是「折叠不是删数据」的判据。
print("tree_expanded:" + str(tree.expanded) + "|" + str(tree.visible_count))
tree.expanded = False
print("tree_collapsed:" + str(tree.expanded) + "|" + str(tree.visible_count))
tree.expanded = True
print("tree_reenabled:" + str(tree.visible_count))

# ── 属性赋值走的是同一条路 ──
#
# 上面读的是 XML 设进去的值；这里证明脚本侧能改、且改完读得回。拼错的属性名
# 会当场报「ui: xxx 没有属性 'yyy'」，不会静默无效。
remember.checked = False
level.value = 0.5
panel.collapsed = True
print("after_set:" + str(remember.checked) + "|" + str(level.value) + "|" +
      str(panel.collapsed))
# 改回 XML 里那份样子，让窗口开起来时与布局一致。
#
# `progress.value` 也要显式改回来：`level.value = ...` 会触发 `on_level`，
# 而那个回调把进度条设成了同一个值。早先只复原了滑块，结果窗口里那条进度条
# 停在 35%，而 XML 写的是 60%——**示例自己演示了自己不一致**。
remember.checked = True
level.value = 0.35
progress.value = 0.6
panel.collapsed = False

# ── 不定态进度条：库不开定时器，动画归脚本 ──
#
# `after` 是一次性的，所以回调里再排一次自己——「重复定时」由脚本决定重复，
# 库只给「到点叫一次」。
#
# 为什么这里改成不定态值得：确定态的进度条是一张静态图，`indeterminate` 才是
# 唯一一个「不动就看不出它在工作」的形态。相位 `phase` 是可读可写的属性，
# 库只负责按它画那条色带。
#
# ── 相位要按真实时间推进，不能按固定步长 ──
#
# 早先这里是 `phase = phase + 0.04`，每帧加一个固定量。那等于假设「每帧恰好
# 30ms」，而 `SetTimer` 给出的实际间隔总有抖动（系统时钟粒度、消息循环里
# 其它活儿）。固定步长把间隔抖动原样转成速度抖动——用户看到的就是「进度条
# 动画一卡一卡的」。
#
# 现在按 `time.monotonic()` 的真实间隔推进：色带走过同样的距离，慢帧就走得
# 多、快帧走得少，观感是匀速的。dt 要夹住（1..64ms）：窗口被拖动/最小化时
# 消息循环会憋很久，一帧吃下 2 秒会让色带瞬移。
#
# 一个周期取 1.2 秒（0.83 圈/秒）——能看出在动，又不至于闪。
PERIOD = 1.2
last_tick = time.monotonic()


def animate(_):
    global last_tick
    now = time.monotonic()
    dt = now - last_tick
    last_tick = now
    if dt < 0.001:
        dt = 0.001
    if dt > 0.064:
        dt = 0.064
    busy.phase = busy.phase + dt / PERIOD
    win.after(16, animate)


# 16ms 一帧：`SetTimer` 在有短周期定时器时会把系统时钟粒度提到 1ms（见
# `native_win32.cpp` 的 `setTimer`），否则 16ms 会被拉成 31ms（32fps）。
win.after(16, animate)

# 最后一句进消息循环。返回时用户已经把窗口关掉了。
print("show:" + str(win.show()))
print("closed")
