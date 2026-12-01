# `ListView` 的适配器 + 项视图回收示例（照 Android 的 RecyclerView）。
#
# ── 这个文件要证明的五件事 ──
#
# 1. **数据不进出列表**：列表只问「有几条」「第 n 条是什么」。一万条数据里
#    没有任何一份副本被列表持有。
# 2. **项视图按需创建**：工厂只为视口里那几项调一次，滚走之后复用。
# 3. **项视图可以是 XML 建的**：「一项长什么样」由 `assets/row.xml` 决定，
#    与列表的 C++ 一行代码都无关。
# 4. **回收真的发生**：`live_rows`（此刻存在的项视图数）远小于 `count`。
# 5. **横竖是同一套**：`orientation` 只是属性，两边的滚动、选中、回收池
#    完全一致——横向没有另一份实现。
#
# ── 数据与适配器在 model.py ──
#
# 三份示例（列表 / 树 / 网格）要接的是同一份数据，所以 `RecordStore` 与
# `RecordAdapter` 在 `recyclerview/model.py` 里。这一份只演示「列表怎么用它」。
#
# ── 两种挂法，按需要选 ──
#
# 简单场合直接传绑定方法：`self.tree.on_bind = self.bind_tree_row`。绑定方法
# 自带接收者（`isCallable` 认它），所以不需要 lambda 转发。
#
# 要「一整套数据源」时继承 `ui.adapter()`：五个方法收进一个类，少写哪个都
# 有默认实现兜着，而 `lst.adapter = ...` 就一行。
#
# ── 这个窗口会一直开着 ──
#
# 不写 `after()` 自动关窗：窗口在用户关掉它之前就该一直开着，「它自己退出
# 了」是 bug 而不是验收通过。证据全部打在 `show()` 之前——`show()` 阻塞在
# 消息循环里，而那正是测试要读这些行的时刻。
import ui

from model import RecordAdapter, RecordStore


# ── 界面：装配、交互、证据 ──
class ListPage:
    def __init__(self, win, root):
        self.win = win
        self.root = root
        self.status = root.find("status")
        self.counter = root.find("counter")
        self.plain = root.find("plain")
        self.cards_v = root.find("cards_v")
        self.cards = root.find("cards")
        self.more = root.find("more")
        self.jump = root.find("jump")
        self.shrink = root.find("shrink")

        self.store = RecordStore(10000)
        self.adapter = RecordAdapter(self.store)
        # 同一个适配器同时接两份列表：数据源只回答「第 n 条是什么」，
        # 「怎么排」由视图决定——这正是它与视图能分开的原因。
        self.cards.adapter = self.adapter
        self.cards_v.adapter = self.adapter

        # 左边那份是最简形态：一条数据就是一句文本，不用写任何回调。列表
        # 自己造一个 Label 当项视图——它同样走回收池，只是「项长什么样」
        # 由库决定。
        self.plain.items = self.build_plain_rows(300)

        self.cards.on_select = self.on_pick
        self.cards.on_activate = self.on_open
        self.more.on_click = self.on_more
        self.jump.on_click = self.on_jump
        self.shrink.on_click = self.on_shrink

    def build_plain_rows(self, total):
        rows = []
        for i in range(total):
            rows.append("第 " + str(i) + " 行（最简 items 形态）")
        return rows

    # ── 交互 ──

    def on_pick(self, index):
        self.status.text = "选中了第 " + str(index) + " 条：" + self.cards.text

    def on_open(self, index):
        self.status.text = "打开了第 " + str(index) + " 条（再点一次同一项）"

    def on_more(self, ev):
        self.store.grow(500)
        # 改完数据必须喊一声：库判断不出内容变没变，这与 RecyclerView 的
        # `notifyDataSetChanged()` 是同一条约定。
        self.cards.notify()
        self.status.text = ("追加 500 条，现在共 " + str(self.store.count()) +
                            " 条")

    def on_jump(self, ev):
        # 滚到某一项所在的位置。`scroll` 是**主轴**像素，行号 × 行距就是
        # 它的内容坐标——横向列表里它同样是 `scroll`，不必换成 `scroll_x`。
        # 越界的值会被夹住，所以这里不自己算上限。
        self.jump_to(9000)

    def on_shrink(self, ev):
        self.store.shrink(50)
        self.cards.notify()
        self.status.text = "缩到 " + str(self.store.count()) + " 条"

    def jump_to(self, index):
        self.cards.selected = index
        self.cards.scroll = index * self.cards.row_height
        self.layout()

    def layout(self):
        self.win.layout()


# ── 证据（全部打在 show() 之前）──
#
# 每一段是一个方法，名字就是它要证明的那件事。报错时能直接看到「哪一条判据
# 坏了」，而不是一个行号。
class ListDemo:
    def __init__(self, title):
        self.win = None
        self.root = None
        self.page = None

    def build(self):
        self.win = ui.window("列表回收")
        self.win.width = 900
        self.win.height = 700
        self.root = ui.load("list_view")
        self.page = ListPage(self.win, self.root)
        self.win.set_content(self.root)

    def basics(self):
        page = self.page
        # 先排一次版：项视图是布局的产物，没有布局就没有池子。
        page.layout()

        # 计数与说明文字先落进控件：下面的证据行读的是「控件里真的写了什么」
        # ——与画面上的那份是同一个值。
        page.counter.text = str(page.cards.count) + " 条（横向）"
        page.status.text = ("滚轮 / 拖动滚动条，看项号在变而项视图数不变（" +
                            str(page.cards.live_rows) + " / " +
                            str(page.cards.count) + "）")

        print("cards_count:" + str(page.cards.count))
        print("plain_count:" + str(page.plain.count))
        # 同一个适配器接了两份列表：各自的池子独立，数据源共享。
        print("two_lists:" + str(page.cards_v.count == page.cards.count))

    def orientations(self):
        # ── 横向与纵向是同一套实现 ──
        #
        # 两条判据缺一不可：轴向读回来对（属性真的写进了那一份），以及几何
        # 真的按横向算（内容长度在主轴上）。只验第一条时，一个「读回横向、
        # 布局照旧纵向」的实现也能通过。
        page = self.page
        print("cards_orientation:" + page.cards.orientation)
        print("plain_orientation:" + page.plain.orientation)
        print("cards_hscroll:" + str(page.cards.scrollable_x) + "|" +
              str(page.cards.scrollable))
        print("cards_content_w:" + str(page.cards.content_width > 900))

    def recycling(self):
        # 回收：一万条数据下项视图数远小于条数。这个数跟着窗口与项宽走，所以
        # 断言「远小于总数」而不是写死。
        page = self.page
        print("live_small:" + str(page.cards.live_rows) + "|" +
              str(page.cards.live_rows < 40))
        print("factory_bounded:" + str(page.adapter.factory_calls < 40))

        # 项视图确实是 XML 建出来的：它的根是横排容器，里面有两个文本与一个
        # 标签。
        row0 = page.cards.row_view(0)
        print("row_kind:" + row0.kind)
        print("row_has_title:" +
              str(row0.find("title").text == page.store.title(0)))
        print("plain_row_kind:" + str(page.plain.row_view(0).kind))

    def scrolling(self):
        # 横向滚到末尾：原来第 0 条被收回去换绑了，池子没长大。
        #
        # `row_bound(0)` 问的是「第 0 项此刻还绑在某个项视图上吗」，所以滚走
        # 之后它必须为 False。判据名写 `unbound` 而不是 `gone`：后者容易被读
        # 成「第 0 项的数据没了」，而数据一直在脚本那张表里。
        page = self.page
        before = page.cards.live_rows
        page.cards.scroll = 1000000000
        page.layout()
        print("row0_unbound:" + str(not page.cards.row_bound(0)))
        print("live_stable:" + str(page.cards.live_rows <= before + 2))
        print("last_bound:" + str(page.cards.row_bound(page.cards.count - 1)))
        # 回收次数大于 0 是「换绑前真的通知过」的判据：只绑定不回收也能让
        # 画面正确，但那样项视图里的状态（异步图标、动画）永远不会被清。
        print("recycled_some:" + str(page.adapter.recycle_calls > 0))

        # 回开头，让窗口开起来时停在第 0 项。
        page.cards.scroll = 0
        page.cards.selected = 0
        page.layout()
        print("back_top:" + str(page.cards.row_bound(0)) + "|" +
              page.cards.text)

        # 选中一项要把它滚进视口（横向也一样）。
        page.cards.selected = 200
        page.layout()
        print("select_scrolls:" + str(page.cards.scroll > 0) + "|" +
              str(page.cards.row_bound(200)))
        page.cards.selected = 0
        page.cards.scroll = 0
        page.layout()

    def finish(self):
        page = self.page
        page.status.text = ("滚轮 / 拖动滚动条，看项号在变而项视图数不变（" +
                            str(page.cards.live_rows) + " / " +
                            str(page.cards.count) + "）")
        page.layout()
        print("status:" + page.status.text)

    def run(self):
        self.build()
        self.basics()
        self.orientations()
        self.recycling()
        self.scrolling()
        self.finish()

        print("show:" + str(self.win.show()))
        print("closed")


ListDemo("列表回收").run()
