# `ListView` 的适配器 + 行视图回收示例（照 Android 的 RecyclerView）。
#
# ── 这个文件要证明的四件事 ──
#
# 1. **数据不进出列表**：列表只问 `count_source`「有几条」、`item_source`
#    「第 n 条是什么」。一万条数据里没有任何一份副本被列表持有。
# 2. **行视图按需创建**：`row_factory` 只为视口里那几行调一次，滚走之后
#    复用，不会为第一万条再建一棵树。
# 3. **行是 XML 建的**：`row_factory` 返回 `ui.load("row")`，所以「一条长
#    什么样」由 `assets/row.xml` 决定，与列表的 C++ 一行代码都无关。
# 4. **回收真的发生**：`live_rows`（此刻存在的行视图数）远远小于 `count`，
#    而且滚走之后原来那个行号上就没有视图了（`row_bound` 为假）。
#
# ── 与 Android 的对应关系 ──
#
#   count_source  → getItemCount()
#   item_source   → getItem(position)
#   row_factory   → onCreateViewHolder(parent, viewType)
#   on_bind       → onBindViewHolder(holder, position)
#   on_recycle    → onViewRecycled(holder)
#   notify()      → notifyDataSetChanged()
#
# 差别只有一处：Android 的 ViewHolder 包着行视图，这里行视图本身就是那个
# holder——它已经带齐了「一个 View 的全部能力」（坐标、尺寸、子视图、绘制、
# 命中），再包一层只是多一层间接。
#
# ── 这个窗口会一直开着 ──
#
# 不写 `after()` 自动关窗：窗口在用户关掉它之前就该一直开着，「它自己退出
# 了」是 bug 而不是验收通过。证据全部打在 `show()` 之前——`show()` 阻塞在
# 消息循环里，而那正是测试要读这些行的时刻。
import ui

win = ui.window("列表回收")
win.width = 900
win.height = 660

root = ui.load("recycler")


def ref(name):
    return root.find(name)


status = ref("status")
counter = ref("counter")
plain = ref("plain")
cards = ref("cards")
strip = ref("strip")
more = ref("more")
jump = ref("jump")
shrink = ref("shrink")

# ── 数据：一万条，只在脚本这一侧 ──
#
# 下标就是身份：`item_source` 拿到的是行号，脚本自己拿它去查自己的表。列表
# 不知道也不关心那条数据长什么样（可以是字符串、元组、或者这里的两张表）。
TOTAL = 10000
titles = []
subtitles = []
for i in range(TOTAL):
    titles.append("第 " + str(i) + " 条记录")
    subtitles.append("编号 " + str(i * 7 % 1000) + " · 分组 " + str(i % 12))

# 头像的底色按行轮换：颜色属于「这一行长什么样」，所以由绑定回调给。
AVATAR = ["#DBEAFE", "#DCFCE7", "#FEF3C7", "#FCE7F3", "#E0E7FF"]


def count_items():
    return len(titles)


def item_at(index):
    return titles[index]


# ── 工厂：一条 XML 模板，按行新建 ──
#
# 计数是为了证明「按需」而不是「每条都建」。这个数字在窗口打开前就该停在
# 「视口行数 + 上下各一个缓冲」附近——一万条数据下它要是接近一万，说明回收
# 没生效，而画面看起来会完全正常（只是慢）。
factory_calls = 0


def make_row(index):
    global factory_calls
    factory_calls = factory_calls + 1
    return ui.load("row")


# ── 绑定：把第 index 条数据摊进行视图 ──
#
# 参数是三个而不是打包成一个事件对象：这不是「发生了一件事」，是「请把这条
# 数据填进这个行视图」，与 Android 的 `onBindViewHolder(holder, position)`
# 同一个形状。
bind_calls = 0
recycle_calls = 0
last_bound = []


def bind_row(view, index, text):
    global bind_calls
    bind_calls = bind_calls + 1
    last_bound.clear()
    last_bound.append(index)
    view.find("title").text = text
    view.find("subtitle").text = subtitles[index]
    view.find("badge").text = "#" + str(index)
    view.find("avatar").background = AVATAR[index % len(AVATAR)]


def recycle_row(view, index):
    global recycle_calls
    recycle_calls = recycle_calls + 1


# ── 装上适配器 ──
#
# 顺序无所谓：四样都在第一次布局时才被调用，而布局发生在 `layout()`。先设
# `count_source` 不会因为「行工厂还没到」而多建一次树。
cards.count_source = count_items
cards.item_source = item_at
cards.row_factory = make_row
cards.on_bind = bind_row
cards.on_recycle = recycle_row

# 左边那份是最简形态：一条数据就是一句文本，不用写任何回调。列表自己造一个
# Label 当行视图——它同样走回收池，只是「行长什么样」由库决定。
plain_rows = []
for i in range(300):
    plain_rows.append("第 " + str(i) + " 行（最简 items 形态）")
plain.items = plain_rows


def on_pick(index):
    status.text = "选中了第 " + str(index) + " 条：" + cards.text


def on_open(index):
    status.text = "打开了第 " + str(index) + " 条（再点一次同一行）"


cards.on_select = on_pick
cards.on_activate = on_open


# ── 按钮：改数据之后必须 notify ──
#
# 库判断不出「内容变没变」：适配器只回答「第 n 条是什么」，没有版本号。所以
# 改完数据要喊一声，这与 RecyclerView 的 `notifyDataSetChanged()` 是同一条
# 约定——不喊就会看到旧数据，而调用来源完全正确。
def on_more(ev):
    global TOTAL
    for i in range(500):
        index = len(titles)
        titles.append("第 " + str(index) + " 条记录（追加）")
        subtitles.append("编号 " + str(index * 7 % 1000) + " · 追加")
    TOTAL = len(titles)
    cards.notify()
    status.text = "追加 500 条，现在共 " + str(TOTAL) + " 条"


def on_jump(ev):
    # 滚到某一条所在的位置：`scroll` 是像素，行号 × 行高就是它的内容坐标。
    # 越界的值会被夹住（见 ScrollView::setScrollOffset），所以这里不自己算上限。
    cards.selected = 9000
    cards.scroll = 9000 * cards.row_height
    win.layout()
    status.text = "跳到第 9000 条，行视图仍是 " + str(cards.live_rows) + " 个"


def on_shrink(ev):
    global TOTAL, titles, subtitles
    # 用切片重建而不是 `del titles[50:]`：本语言的删除语句只支持单个下标，
    # 而示例里要表达的只是「换成一个更短的表」。
    titles = titles[:50]
    subtitles = subtitles[:50]
    TOTAL = len(titles)
    cards.notify()
    status.text = "缩到 " + str(TOTAL) + " 条"


more.on_click = on_more
jump.on_click = on_jump
shrink.on_click = on_shrink

win.set_content(root)

# ── 证据（全部打在 show() 之前）──
#
# 先排一次版：行视图是布局的产物，没有布局就没有池子。
win.layout()

# 计数与说明文字先落进控件：下面的证据行要读它们，而读的是「控件里真的写了
# 什么」——与画面上的那份是同一个值。
counter.text = str(cards.count) + " 条"
status.text = ("滚轮 / 拖动滚动条，看行号在变而行视图数不变（" +
               str(cards.live_rows) + " / " + str(cards.count) + "）")

print("cards_count:" + str(cards.count))
print("plain_count:" + str(plain.count))
# 「只要十几个行视图」是这一份示例的核心判据。视口高度决定了上限，所以断言
# 用「远小于总数」而不是写死的个数——换窗口高度不该让这条红。
print("live_small:" + str(cards.live_rows) + "|" + str(cards.live_rows < 40))
print("factory_bounded:" + str(factory_calls < 40))
# 行视图确实是 XML 建出来的：它的根是横排容器，里面有两个文本与一个标签。
row0 = cards.row_view(0)
print("row_kind:" + row0.kind)
print("row_has_title:" + str(row0.find("title").text == titles[0]))
print("plain_row_kind:" + str(plain.row_view(0).kind))

# 滚到末尾：原来第 0 条的行视图被收回去换绑了，所以那个行号上不再有视图，
# 而池子的大小没有变大。
before = cards.live_rows
cards.scroll = 1000000000
win.layout()
print("row0_gone:" + str(cards.row_bound(0)))
print("live_stable:" + str(cards.live_rows <= before + 2))
print("bound_here:" + str(cards.row_bound(cards.count - 1)))
print("factory_after_scroll:" + str(factory_calls < 40))
# 回收次数大于 0 是「换绑前真的通知过」的判据：只绑定不回收也能让画面正确，
# 但那样行视图里的状态（异步图标、动画）永远不会被清。
print("recycled_some:" + str(recycle_calls > 0))

# 回顶部，让窗口开起来时停在第一行。
cards.scroll = 0
cards.selected = 0
win.layout()
print("back_top:" + str(cards.row_bound(0)) + "|" + cards.text)

# 左右两份用的是同一套滚动、选中、悬停实现（都继承自 ScrollView）：内容都
# 溢出，所以两边都该能滚。
print("scrollable:" + str(cards.scrollable) + "|" + str(plain.scrollable))

# ── 横向滚动：同一套 ScrollView 的另一半 ──
#
# 判据有三条，缺一条就会漏掉一类缺陷：
#   * 内容比视口**宽**（早先量内容时给的是视口宽，这条永远是 False）；
#   * 横向条真的浮出来了（`hscrollbar_visible`，与纵向那条分开）；
#   * 条子**叠在内容上**——列表的行右边界仍然顶到列表右边界。占位的实现
#     会让每一行短掉 9px，而画面看着只是「右边有点空」。
print("h_scroll:" + str(strip.scrollable_x) + "|" +
      str(strip.content_width > strip.bounds[2] - strip.bounds[0]))
strip.scroll_x = 60
print("h_pos:" + str(strip.scroll_x))
sb = strip.bounds
win.mouse_move(sb[0] + 30, sb[1] + 20)
print("h_bar:" + str(strip.hscrollbar_visible))
row = cards.row_view(0)
print("row_bleed:" + str(row.bounds[2] == cards.bounds[2]))# 回到开头，让窗口开起来时横向也停在最左。
strip.scroll_x = 0

# 说明文字里那个「11 / 10000」就是画面上的样子：一行数据不进列表，只有行
# 视图进出池子。这一段必须在 `selected` 设完之后写——`on_select` 会把状态行
# 改成「选中了第 n 条」，两条写同一块文字，后写的那条才是画面上的。
status.text = ("滚轮 / 拖动滚动条，看行号在变而行视图数不变（" +
               str(cards.live_rows) + " / " + str(cards.count) + "）")
win.layout()
print("status:" + status.text)

print("show:" + str(win.show()))
print("closed")
