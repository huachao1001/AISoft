# `RecyclerView` 的适配器 + 项视图回收示例（照 Android 的 RecyclerView）。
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
# ── 为什么用类组织 ──
#
# 这个示例里有三样东西各自有状态：数据表（会追加、会缩水）、一份适配器
# （四个回调，共用同一张表）、以及页面上那几个控件的引用。写成模块级函数
# 时它们靠一堆 `global` 串起来，而「谁改了总数」在函数体里看不出来。
#
# 这里分成三个类，每个只管一件事：
#
#   * `RecordStore`   数据表：条数、第 n 条、追加、缩水
#   * `RecordAdapter` 适配器：把 store 接到列表的四个回调上
#   * `RecyclePage`   界面：装配控件、接按钮、打证据
#
# 这样「适配器」就是真的一个对象，而不是四个散落的函数——与 Android 里
# `RecyclerView.Adapter` 的位置一一对应。
#
# ── 为什么回调要包一层闭包 ──
#
# 本语言里 `self.method` **不能**当函数值传（`ui: on_bind 需要一个函数`），
# 但闭包可以。所以每个回调都写成 `self.bind_row` 外面套一层 closure，由它
# 把参数转发进去。这不是绕路：闭包捕获的是 `self`，与 Python 的
# `functools.partial` 同一个作用。
#
# ── 这个窗口会一直开着 ──
#
# 不写 `after()` 自动关窗：窗口在用户关掉它之前就该一直开着，「它自己退出
# 了」是 bug 而不是验收通过。证据全部打在 `show()` 之前——`show()` 阻塞在
# 消息循环里，而那正是测试要读这些行的时刻。
import ui


# ── 数据：一万条，只在脚本这一侧 ──
class RecordStore:
    # 头像的底色按行轮换：颜色属于「这一行长什么样」，所以由绑定回调给。
    AVATAR = ["#DBEAFE", "#DCFCE7", "#FEF3C7", "#FCE7F3", "#E0E7FF"]

    def __init__(self, total):
        self.titles = []
        self.subtitles = []
        for i in range(total):
            self.append_one(i)

    def append_one(self, index):
        self.titles.append("第 " + str(index) + " 条记录")
        self.subtitles.append("编号 " + str(index * 7 % 1000) +
                              " · 分组 " + str(index % 12))

    # 适配器问的三个问题
    def count(self):
        return len(self.titles)

    def title(self, index):
        return self.titles[index]

    def subtitle(self, index):
        return self.subtitles[index]

    def avatar(self, index):
        return self.AVATAR[index % len(self.AVATAR)]

    def grow(self, extra):
        for _ in range(extra):
            self.append_one(len(self.titles))

    def shrink(self, keep):
        # 用切片重建而不是 `del titles[50:]`：本语言的删除语句只支持单个
        # 下标，而示例要表达的只是「换成一个更短的表」。
        self.titles = self.titles[:keep]
        self.subtitles = self.subtitles[:keep]


# ── 适配器：把 store 接到列表的四个回调上 ──
#
# 这五样与 Android 一一对应：
#
#   count_source  → getItemCount()
#   item_source   → getItem(position)
#   row_factory   → onCreateViewHolder(...)
#   on_bind       → onBindViewHolder(holder, position)
#   on_recycle    → onViewRecycled(holder)
#   notify()      → notifyDataSetChanged()
#
# 两个计数（`factory_calls` / `recycle_calls`）是为了证明「按需」与「真的
# 回收」——它们在画面上看不出来，只在脚本里可见。
class RecordAdapter:
    def __init__(self, store, list_view):
        self.store = store
        self.view = list_view
        self.factory_calls = 0
        self.recycle_calls = 0
        self.attach()

    def attach(self):
        # 顺序无所谓：五样都在第一次布局时才被调用。
        #
        # 回调必须包一层闭包：`self.count` 之类在本语言里不是函数值，直接
        # 赋给属性会报「需要一个函数」。
        self.view.count_source = lambda: self.count()
        self.view.item_source = lambda index: self.title(index)
        self.view.row_factory = lambda index: self.make_row(index)
        self.view.on_bind = lambda v, i, t: self.bind_row(v, i, t)
        self.view.on_recycle = lambda v, i: self.recycle_row(v, i)

    def count(self):
        return self.store.count()

    def title(self, index):
        return self.store.title(index)

    def make_row(self, index):
        self.factory_calls = self.factory_calls + 1
        return ui.load("row")

    def bind_row(self, view, index, text):
        view.find("title").text = text
        view.find("subtitle").text = self.store.subtitle(index)
        view.find("badge").text = "#" + str(index)
        view.find("avatar").background = self.store.avatar(index)

    def recycle_row(self, view, index):
        self.recycle_calls = self.recycle_calls + 1


# ── 界面：装配、交互、证据 ──
class RecyclePage:
    def __init__(self, win, root):
        self.win = win
        self.root = root
        self.status = root.find("status")
        self.counter = root.find("counter")
        self.plain = root.find("plain")
        self.tree = root.find("tree")
        self.cards = root.find("cards")
        self.more = root.find("more")
        self.jump = root.find("jump")
        self.shrink = root.find("shrink")

        self.store = RecordStore(10000)
        self.adapter = RecordAdapter(self.store, self.cards)

        # 左边那份是最简形态：一条数据就是一句文本，不用写任何回调。列表
        # 自己造一个 Label 当项视图——它同样走回收池，只是「项长什么样」
        # 由库决定。
        self.plain.items = self.build_plain_rows(300)

        # 右边那棵树：数据是带缩进的字符串（两个空格一级），与列表同一套
        # 回收池。`expanded` 打开时按 selected 展开到那一行。
        self.tree.items = self.build_tree_rows()
        # 项模板走 XML：左边一个 ImageView、右边一句标签。图标在绑定回调里
        # 按「是不是目录」换——两个都是系统图标字体里的字形（`folder` /
        # `document`），所以随 DPI 缩放、与系统里其它程序一致。
        self.tree.row_factory = lambda index: ui.load("tree_row")
        self.tree.on_bind = lambda view, index, item: self.bind_tree_row(
            view, index, item)
        self.tree.on_select = lambda index: self.on_tree_pick(index)

        # 同样要包闭包（见文件头那段）。
        self.cards.on_select = lambda index: self.on_pick(index)
        self.cards.on_activate = lambda index: self.on_open(index)
        self.more.on_click = lambda ev: self.on_more()
        self.jump.on_click = lambda ev: self.on_jump()
        self.shrink.on_click = lambda ev: self.on_shrink()

    def build_plain_rows(self, total):
        rows = []
        for i in range(total):
            rows.append("第 " + str(i) + " 行（最简 items 形态）")
        return rows

    def build_tree_rows(self):
        # 树的层级就是「两个空格一级」的缩进字符串：不另设 depth 表，也不
        # 要求脚本先造节点对象（本语言里没有可实例化的树节点类型）。
        #
        # 目录在末尾带一个 `/`：这是**数据里唯一的分类标记**。为什么不靠
        # 「下一行更深」推断——那对空目录不成立（`build/demo` 是最后一行、
        # 下面没有更深的东西，推断出来就是文件）。而图标错一个位置，
        # 画面看着只是「这个图标选得怪」，很难联想到判定规则。
        return ["项目/",
                "  源码/",
                "    main.py",
                "    ui.py",
                "    widgets/",
                "      list.cpp",
                "      treeview.cpp",
                "  资源/",
                "    logo.svg",
                "    row.xml",
                "  构建/",
                "    build/",
                "      demo/",
                "  文档/",
                "    README.md"]

    def row_depth(self, text):
        # 两个空格一级；制表符也算一级（与 `TreeView::depthOf` 同一条规则）。
        depth = 0
        for ch in text:
            if ch == " ":
                depth = depth + 1
            elif ch == "\t":
                depth = depth + 2
            else:
                break
        return depth // 2

    def bind_tree_row(self, view, index, text):
        # `text` 是这一行的标签（树已经把缩进去掉了）。分类只看数据里那个
        # 尾斜杠——不猜层级、也不查另一张表。
        is_dir = text[len(text) - 1:] == "/"
        label = text
        if is_dir:
            label = text[:len(text) - 1]
        view.find("label").text = label
        icon_name = "folder" if is_dir else "document"
        view.find("icon").icon = ui.icon(icon_name)

    # ── 交互 ──

    def on_pick(self, index):
        self.status.text = "选中了第 " + str(index) + " 条：" + self.cards.text

    def on_open(self, index):
        self.status.text = "打开了第 " + str(index) + " 条（再点一次同一项）"

    def on_tree_pick(self, index):
        # 树的 `selected` 是 items 下标（不是可见行号），`text` 读回来是那
        # 一行的标签（已去掉缩进）。
        self.status.text = ("树选中第 " + str(index) + " 个节点：" +
                            self.tree.text)

    def on_more(self):
        self.store.grow(500)
        # 改完数据必须喊一声：库判断不出内容变没变，这与 RecyclerView 的
        # `notifyDataSetChanged()` 是同一条约定。
        self.cards.notify()
        self.status.text = ("追加 500 条，现在共 " + str(self.store.count()) +
                            " 条")

    def on_jump(self):
        # 滚到某一项所在的位置。`scroll` 是**主轴**像素，行号 × 行距就是
        # 它的内容坐标——横向列表里它同样是 `scroll`，不必换成 `scroll_x`。
        # 越界的值会被夹住，所以这里不自己算上限。
        self.jump_to(9000)

    def on_shrink(self):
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
def run():
    win = ui.window("列表回收")
    win.width = 900
    win.height = 700

    root = ui.load("recycler")
    page = RecyclePage(win, root)
    win.set_content(root)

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

    # ── 树与列表是同一个 RecyclerView ──
    #
    # 三条判据对应「树就是一个自定义的列表」这句话的三个部分：
    #
    #   * `tree_count` 是**可见行**数，不是 items 条数——折叠会改变它，这正是
    #     树与原列表唯一的语义差别；
    #   * `tree_live` 远小于可见行数：回收池在树里同样生效，不是「树就整棵
    #     建出来」；
    #   * `tree_row_kind` 是 group：树用的是 XML 项模板，不是库造的 Label。
    print("tree_count:" + str(page.tree.count) + "|" +
          str(page.tree.visible_count))
    print("tree_live_small:" + str(page.tree.live_rows < 20))
    print("tree_row_kind:" + str(page.tree.row_view(0).kind))

    # 展开全部之后可见行等于 items 条数：`count` 是数据条数、`visible_count`
    # 是「此刻真的能看见几行」，两者在折叠状态下不同，展开后重合。这条就是
    # 「行数是派生出来的」的判据——列表的 `count` 与它是一回事，树的不是。
    page.tree.expanded = True
    page.layout()
    print("tree_expanded:" + str(page.tree.count) + "|" +
          str(page.tree.visible_count) + "|" +
          str(page.tree.count == page.tree.visible_count))
    page.tree.expanded = False
    page.layout()
    print("tree_folded:" + str(page.tree.visible_count) + "|" +
          str(page.tree.visible_count < page.tree.count))
    # 让窗口开起来时树是展开的，观众一眼能看见层级。
    page.tree.expanded = True
    page.layout()

    # ── 目录与文件的图标 ──
    #
    # 判据是「图标来源是 bitmap」：资源管理器那个黄色文件夹是多色的，图标
    # 字体做不出来，只能问 shell 要一张位图。`source` 为 `glyph` 时说明
    # 退回了单色字形——那种情况下画面上是灰线条，而脚本侧完全看不出区别。
    #
    # 这一段必须在树**展开之后**：折叠时只有根节点可见，末行查不到。
    tree_row0 = page.tree.row_view(0)
    print("tree_icon_source:" + tree_row0.find("icon").icon.source)
    # 图标必须带透明区：壳图标从 HICON 转过来，透明区一旦被写成不透光的黑，
    # 画面上就是「文件夹贴了一张黑底」，而 `source` 仍是 bitmap、尺寸也对。
    print("tree_icon_transparent:" +
          str(tree_row0.find("icon").icon.transparent))

    # 最后一行是 `README.md`（文件），它的图标必须是文件而不是文件夹。
    #
    # 下标用 `visible_count - 1` 而不是 `count - 1`：`row_view` 查的是
    # **可见行号**，折叠时两者不是一回事。
    page.tree.scroll = 1000000000
    page.layout()
    last = page.tree.row_view(page.tree.visible_count - 1)
    if last:
        print("tree_file_icon:" + last.find("icon").icon.source)
    else:
        print("tree_file_icon:none")
    page.tree.scroll = 0
    page.layout()

    # ── 横向与纵向是同一套实现 ──
    #
    # 两条判据缺一不可：轴向读回来对（属性真的写进了那一份），以及几何真的
    # 按横向算（内容长度在主轴上）。只验第一条时，一个「读回横向、布局照旧
    # 纵向」的实现也能通过。
    print("cards_orientation:" + page.cards.orientation)
    print("plain_orientation:" + page.plain.orientation)
    print("cards_hscroll:" + str(page.cards.scrollable_x) + "|" +
          str(page.cards.scrollable))
    print("cards_content_w:" + str(page.cards.content_width > 900))

    # 回收：一万条数据下项视图数远小于条数。这个数跟着窗口与项宽走，所以
    # 断言「远小于总数」而不是写死。
    print("live_small:" + str(page.cards.live_rows) + "|" +
          str(page.cards.live_rows < 40))
    print("factory_bounded:" + str(page.adapter.factory_calls < 40))

    # 项视图确实是 XML 建出来的：它的根是横排容器，里面有两个文本与一个标签。
    row0 = page.cards.row_view(0)
    print("row_kind:" + row0.kind)
    print("row_has_title:" + str(row0.find("title").text == page.store.title(0)))
    print("plain_row_kind:" + str(page.plain.row_view(0).kind))

    # 横向滚到末尾：原来第 0 条被收回去换绑了，池子没长大。
    #
    # `row_bound(0)` 问的是「第 0 项此刻还绑在某个项视图上吗」，所以滚走
    # 之后它必须为 False。判据名写 `unbound` 而不是 `gone`：后者容易被读成
    # 「第 0 项的数据没了」，而数据一直在脚本那张表里。
    before = page.cards.live_rows
    page.cards.scroll = 1000000000
    page.layout()
    print("row0_unbound:" + str(not page.cards.row_bound(0)))
    print("live_stable:" + str(page.cards.live_rows <= before + 2))
    print("last_bound:" + str(page.cards.row_bound(page.cards.count - 1)))
    # 回收次数大于 0 是「换绑前真的通知过」的判据：只绑定不回收也能让画面
    # 正确，但那样项视图里的状态（异步图标、动画）永远不会被清。
    print("recycled_some:" + str(page.adapter.recycle_calls > 0))

    # 回开头，让窗口开起来时停在第 0 项。
    page.cards.scroll = 0
    page.cards.selected = 0
    page.layout()
    print("back_top:" + str(page.cards.row_bound(0)) + "|" + page.cards.text)

    # 选中一项要把它滚进视口（横向也一样）。
    page.cards.selected = 200
    page.layout()
    print("select_scrolls:" + str(page.cards.scroll > 0) + "|" +
          str(page.cards.row_bound(200)))
    page.cards.selected = 0
    page.cards.scroll = 0
    page.layout()

    page.status.text = ("滚轮 / 拖动滚动条，看项号在变而项视图数不变（" +
                        str(page.cards.live_rows) + " / " +
                        str(page.cards.count) + "）")
    page.layout()
    print("status:" + page.status.text)

    print("show:" + str(win.show()))
    print("closed")


run()
