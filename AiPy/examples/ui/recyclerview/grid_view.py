# `GridView` 示例：一排装几项。
#
# ── 这个文件要证明的四件事 ──
#
# 1. **网格 = 列表 + 一个几何参数**：`columns` 是唯一新增的东西，池子、滚动、
#    选中、适配器全是 `RecyclerView` 那一层的。
# 2. **列数属于视图，条数属于数据**：同一个适配器实例接到 1 / 3 / 6 列三份
#    网格上，三边各自排自己的。
# 3. **回收在网格里同样成立**：视口里只有 `columns × 排数` 那几项，不是全部。
# 4. **格子的内容必须落在格子里**：`tile` 与 `caption` 的矩形要在项框内。
#    这条是「项显示不完整」的可验证形式——状态全对、画出来被裁掉，脚本侧
#    从 `count` / `live_rows` 里完全看不出来。
#
# ── 为什么留一份 1 列的网格 ──
#
# `columns = 1` 时它画出来与 `ListView` 一模一样。把它放在旁边当参照，「网格
# 不是另一个控件」这句话就有了画面上的证据。
#
# ── 这个窗口会一直开着 ──
#
# 不写 `after()` 自动关窗：窗口在用户关掉它之前就该一直开着。证据全部打在
# `show()` 之前——`show()` 阻塞在消息循环里，而那正是测试要读这些行的时刻。
import ui

from model import RecordStore

# 格子的底色按行轮换（与列表卡片同一个色板，只是用在方块上）。
TILE_COLORS = ["#DBEAFE", "#DCFCE7", "#FEF3C7", "#FCE7F3", "#E0E7FF"]


class CellAdapter(ui.adapter()):
    """网格的适配器：一格 = 一个方块 + 一句标题。

    ── 为什么不复用 `RecordAdapter` ──

    `RecordAdapter` 的 `create_view` 读的是 `row.xml`，那是**横向卡片**的
    模板（头像 + 徽标 + 两行文字，约 105px 高）。塞进 62px 的格子会把
    subtitle 裁掉——「项显示不完整」正是这么来的。

    项的尺寸由格子的 `row_height` 决定，所以模板必须按格子设计。这份示例用
    `cell.xml` 就是为了把这条分工摆出来：数据共享 `RecordStore`，形状按
    容器换。
    """

    def __init__(self, store):
        self.store = store
        self.factory_calls = 0
        self.recycle_calls = 0

    def get_count(self):
        return self.store.count()

    def get_item(self, index):
        return self.store.title(index)

    def create_view(self, index):
        self.factory_calls = self.factory_calls + 1
        return ui.load("cell")

    def bind_view(self, view, index, text):
        view.find("caption").text = text
        view.find("tile").background = TILE_COLORS[index % len(TILE_COLORS)]

    def recycle_view(self, view, index):
        self.recycle_calls = self.recycle_calls + 1


class GridPage:
    def __init__(self, win, root):
        self.win = win
        self.root = root
        self.status = root.find("status")
        self.counter = root.find("counter")
        self.one = root.find("one")
        self.three = root.find("three")
        self.six = root.find("six")
        self.more = root.find("more")
        self.jump = root.find("jump")
        self.shrink = root.find("shrink")

        self.store = RecordStore(10000)
        self.adapter = CellAdapter(self.store)
        # 同一个适配器接到三份网格：数据源只回答「第 n 条是什么」，
        # 「一排排几项」是视图自己的属性——两者能分开正是网格的立足点。
        self.one.adapter = self.adapter
        self.three.adapter = self.adapter
        self.six.adapter = self.adapter

        self.three.on_select = self.on_pick
        self.more.on_click = self.on_more
        self.jump.on_click = self.on_jump
        self.shrink.on_click = self.on_shrink

    def on_pick(self, index):
        self.status.text = "选中第 " + str(index) + " 项：" + self.three.text

    def on_more(self, ev):
        self.store.grow(500)
        self.notify_all()
        self.status.text = ("追加 500 条，现在共 " + str(self.store.count()) +
                            " 条")

    def on_jump(self, ev):
        self.three.selected = 9000
        self.layout()

    def on_shrink(self, ev):
        self.store.shrink(50)
        self.notify_all()
        self.status.text = "缩到 " + str(self.store.count()) + " 条"

    def notify_all(self):
        # 三份网格共用一份数据，改完要各自喊一声：库判断不出内容变没变。
        self.one.notify()
        self.three.notify()
        self.six.notify()
        self.counter.text = str(self.store.count()) + " 条"

    def layout(self):
        self.win.layout()


class GridDemo:
    def __init__(self, title):
        self.title = title
        self.win = None
        self.root = None
        self.page = None

    def build(self):
        self.win = ui.window(self.title)
        self.win.width = 980
        self.win.height = 680
        self.root = ui.load("grid_view")
        self.page = GridPage(self.win, self.root)
        self.win.set_content(self.root)

    def shape(self):
        page = self.page
        page.layout()
        page.counter.text = str(page.three.count) + " 条"

        print("one_kind:" + page.one.kind)
        print("one_columns:" + str(page.one.columns))
        print("three_columns:" + str(page.three.columns))
        print("six_columns:" + str(page.six.columns))
        # 排数是 `ceil(count / columns)`——滚动范围按它算，所以「滚到底能看到
        # 最后一项」这条断言的依据就是它。
        print("three_rows:" + str(page.three.rows))
        print("one_rows:" + str(page.one.rows))
        print("count:" + str(page.three.count))

    def geometry(self):
        # ── 闭式解：第 n 项的位置只由 n 与 columns 决定 ──
        #
        # 判据是**矩形之间的关系**，不是像素：第 0 项与第 1 项在同一排、
        # 不同列；第 0 项与第 3 项在同一列、不同排。写死像素会在换 DPI 或
        # 改行高时变成假绿。
        page = self.page
        box0 = page.three.row_view(0).bounds
        box1 = page.three.row_view(1).bounds
        box3 = page.three.row_view(3).bounds
        print("same_row:" + str(box0[1] == box1[1]) + "|" +
              str(box0[0] != box1[0]))
        print("next_row:" + str(box0[0] == box3[0]) + "|" +
              str(box0[1] != box3[1]))
        one0 = page.one.row_view(0).bounds
        one1 = page.one.row_view(1).bounds
        print("one_stacks:" + str(one0[0] == one1[0]) + "|" +
              str(one0[1] != one1[1]))

    def fits(self):
        # ── 格子的内容必须落在格子里 ──
        #
        # 这是「项显示不完整」唯一的脚本可见判据：`count` / `live_rows` /
        # `rows` 在「内容被裁掉」的实现里全都正确，而画面已经坏了。
        #
        # 六列那份格子最小，所以它最容易露馅——三份一起验，避免「只有最宽的
        # 那份碰巧装得下」。
        page = self.page
        for tag, grid in (("one", page.one), ("three", page.three),
                          ("six", page.six)):
            row = grid.row_view(0)
            box = row.bounds
            tile = row.find("tile").bounds
            caption = row.find("caption").bounds
            inside = (tile[0] >= box[0] and tile[2] <= box[2] and
                      tile[1] >= box[1] and tile[3] <= box[3] and
                      caption[0] >= box[0] and caption[2] <= box[2] and
                      caption[1] >= box[1] and caption[3] <= box[3])
            print(tag + "_fits:" + str(inside))
            # 宽度也必须按列数收缩：格子宽 = 视口宽 / columns。不验这条时，
            # 一个「每格都占满整条」的实现画出来仍是「内容在框内」——但三列
            # 会叠在一起。
            cols = grid.columns
            viewport = grid.bounds[2] - grid.bounds[0]
            print(tag + "_cell_w:" + str(box[2] - box[0] >= viewport / cols - 2))

    def recycling(self):
        # 回收：一万条数据下项视图数只跟视口走。6 列那份视口里能装更多项，
        # 所以判据是「远小于总数」而不是一个固定数字。
        page = self.page
        print("three_live:" + str(page.three.live_rows < 60))
        print("six_live:" + str(page.six.live_rows < 200))
        print("factory_bounded:" + str(page.adapter.factory_calls < 300))
        print("one_live_small:" + str(page.one.live_rows < 40))

    def scrolling(self):
        page = self.page
        before = page.three.live_rows
        page.three.scroll = 1000000000
        page.layout()
        print("row0_unbound:" + str(not page.three.row_bound(0)))
        print("last_bound:" + str(page.three.row_bound(page.three.count - 1)))
        print("live_stable:" + str(page.three.live_rows <= before + 20))
        print("recycled_some:" + str(page.adapter.recycle_calls > 0))

        # 选中一项要把它滚进视口。网格里判断依据是 `itemMainPos(index)`
        # ——同一排的项共用一个主轴起点，乘下标会把第 2 项算到第 2 排去。
        page.three.scroll = 0
        page.three.selected = 4000
        page.layout()
        print("select_scrolls:" + str(page.three.scroll > 0))
        page.three.selected = 0
        page.three.scroll = 0
        page.layout()

    def finish(self):
        page = self.page
        page.status.text = ("同一份数据，三种列数（" + str(page.three.count) +
                            " 条）")
        page.layout()
        print("status:" + page.status.text)

    def run(self):
        self.build()
        self.shape()
        self.geometry()
        self.fits()
        self.recycling()
        self.scrolling()
        self.finish()
        print("show:" + str(self.win.show()))
        print("closed")


GridDemo("网格视图").run()
