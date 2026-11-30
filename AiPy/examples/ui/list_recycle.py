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
import os
import os.path
import ui


# ── 真实文件树：根是用户 home ──
#
# 树的 `items` 只是「缩进 + 名字」的行，树自己不知道行以外的结构。所以「展开
# 一个目录」必须由数据这一侧完成：库里没有可懒加载的节点对象，也不该在 C++
# 里调 `os.listdir`（那会把文件系统塞进 `ui`）。
#
# 做法是**点开时才读盘**：展开某一行的瞬间读它的直接子项、插进 `items`，再
# 重新赋一次 `items`（树会按行文本恢复展开状态，见 `TreeView::setProperty`）。
# 于是启动只读 home 一层，不会为了画一棵树把整个 home 走一遍。
#
# ── 为什么每层只列前几项 ──
#
# home 下（尤其 AppData、node_modules）动辄上万项，全列出来会让「展开」停住
# 好一会儿。示例要演的是「树能展开」，不是「把磁盘做成索引」，所以每层取前
# 若干个子目录与文件——资源管理器点开一个文件夹，第一眼看到的也是子文件夹。
class FileTree:
    MAX_DIRS = 12
    MAX_FILES = 6
    # 这些目录动辄几万项，且对「这是一棵树」毫无帮助。
    SKIP = [".git", "node_modules", "__pycache__", ".venv", "venv",
            ".cache", ".conda", ".nuget", ".rustup"]

    def __init__(self, root):
        self.root = root
        # 读过的目录（绝对路径）。避免同一个目录被反复扫盘。
        self.loaded = {}
        self.items = []
        self.paths = []
        self.append_line(0, self.basename(root), root, True)
        self.absorb(0, root)

    # ── 行 ──

    def basename(self, path):
        # 两种分隔符都认：Windows 上反斜杠与正斜杠都能用。
        cut = self.last_sep(path)
        if cut < 0:
            return path
        return path[cut + 1:]

    def last_sep(self, path):
        # 本语言的 `str` 只有 `find`（没有 `rfind`），所以自己从尾部找。
        at = len(path) - 1
        while at >= 0:
            ch = path[at]
            if ch == "/" or ch == "\\":
                return at
            at = at - 1
        return -1

    def join(self, parent, name):
        if parent.endswith("/") or parent.endswith("\\"):
            return parent + name
        return parent + "\\" + name

    def indent_text(self, depth):
        text = ""
        i = 0
        while i < depth:
            text = text + "  "
            i = i + 1
        return text

    def depth_of(self, line):
        depth = 0
        text = self.items[line]
        i = 0
        while i + 1 < len(text):
            if text[i] == " ":
                depth = depth + 1
                i = i + 2
            else:
                break
        return depth

    def append_line(self, depth, name, path, is_dir):
        # 目录在末尾带 `/`：这是数据里唯一的分类标记。不靠「下一行更深」推断
        # ——那对空目录不成立，而图标错一格的症状只是「这个图标选得怪」。
        suffix = "/" if is_dir else ""
        self.items.append(self.indent_text(depth) + name + suffix)
        self.paths.append(path)
        return len(self.items) - 1

    def label(self, line):
        text = self.items[line].strip()
        if text[len(text) - 1:] == "/":
            return text[:len(text) - 1]
        return text

    def is_dir_line(self, line):
        if line < 0 or line >= len(self.items):
            return False
        text = self.items[line].strip()
        return text[len(text) - 1:] == "/"

    def path_of(self, line):
        if line < 0 or line >= len(self.paths):
            return ""
        return self.paths[line]

    # ── 读盘 ──

    def scan(self, path):
        # 返回 (子目录名, 文件名)，都已排序、都已截断。读不到就是两个空表。
        entries = os.listdir(path)
        if entries is None:
            return ([], [])
        dirs = []
        files = []
        for name in entries:
            if name in self.SKIP:
                continue
            full = self.join(path, name)
            if os.path.isdir(full):
                if len(dirs) < self.MAX_DIRS:
                    dirs.append(name)
            else:
                if len(files) < self.MAX_FILES:
                    files.append(name)
        dirs.sort()
        files.sort()
        return (dirs, files)

    def build_rows(self, path, depth):
        found = self.scan(path)
        rows = []
        paths = []
        for name in found[0]:
            rows.append(self.indent_text(depth) + name + "/")
            paths.append(self.join(path, name))
        for name in found[1]:
            rows.append(self.indent_text(depth) + name)
            paths.append(self.join(path, name))
        return (rows, paths)

    def absorb(self, line, path):
        if self.loaded.get(path):
            return
        self.loaded[path] = True
        built = self.build_rows(path, self.depth_of(line) + 1)
        self.items[line + 1:line + 1] = built[0]
        self.paths[line + 1:line + 1] = built[1]

    # ── 与树对接 ──

    def rows(self):
        return self.items

    def expand(self, line):
        # 只有目录能展开，且只展开一次。返回「插进去几行」——0 表示没变化，
        # 调用方据此决定要不要重新赋 `items`（那会重排、丢掉滚动位置）。
        if not self.is_dir_line(line):
            return 0
        path = self.path_of(line)
        if path == "" or self.loaded.get(path):
            return 0
        before = len(self.items)
        self.absorb(line, path)
        return len(self.items) - before

    def icon_for(self, line):
        if self.is_dir_line(line):
            return "folder"
        # 文件按**扩展名**要关联图标：`ui.icon("file:.png")` 问的是 shell 的
        # 关联（与资源管理器里那张图一致）。没有扩展名时退回普通文档图标。
        entry = self.label(line)
        dot = self.last_dot(entry)
        if dot <= 0 or dot == len(entry) - 1:
            return "document"
        return "file:" + entry[dot:]

    def last_dot(self, text):
        # 同 `last_sep`：没有 `rfind`，自己从尾部找。
        at = len(text) - 1
        while at >= 0:
            if text[at] == ".":
                return at
            at = at - 1
        return -1
    def first_file_line(self):
        # 从下往上找第一个非目录行。示例里每层都会列文件，所以通常很快命中；
        # 找不到就返回 -1，由调用方打 `none`——不假装通过。
        line = len(self.items) - 1
        while line >= 0:
            if not self.is_dir_line(line):
                return line
            line = line - 1
        return -1

    def first_subdir_line(self):
        # 第一个**还没读过、且子项够多**的子目录行。
        #
        # 四个条件都不能省：
        #   * 层级 == 1 —— 根在构造时已经读过，拿根验懒加载会漏判；
        #   * 还没读过 —— 否则 `expanded` 那次全展开已经把子项插进来了；
        #   * 有子项 —— 空目录展开后行数不变，读成「懒加载没工作」；
        #   * 子项 > 1 —— 只多一行时「行数变多」太容易碰巧成立（多出来的
        #     可能是一个刚被别的路径插进来的空行）。
        line = 0
        while line < len(self.items):
            if self.is_dir_line(line) and line > 0 and self.depth_of(line) == 1:
                path = self.path_of(line)
                if not self.loaded.get(path):
                    found = self.scan(path)
                    if len(found[0]) + len(found[1]) > 1:
                        return line
            line = line + 1
        return -1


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

        # 右边那棵树读的是**真实的文件系统**：根是用户 home，点开一个目录才
        # 去读它的子项。所以它不是一份写死的数据，与左边那份「一万条记录」
        # 恰好相反——这正说明树与列表共用的是回收机制，而不是数据来源。
        self.files = FileTree(os.path.expanduser("~"))
        self.tree.items = self.files.rows()
        # 项模板走 XML：左边一个 ImageView、右边一句标签。图标在绑定回调里
        # 按「是不是目录」换——目录走系统外壳的黄色文件夹，文件走关联图标。
        self.tree.row_factory = lambda index: ui.load("tree_row")
        self.tree.on_bind = lambda view, index, item: self.bind_tree_row(
            view, index, item)
        self.tree.on_select = lambda index: self.on_tree_pick(index)
        # 点开目录才读盘：回调里插好子行、重新赋 `items`，树按行文本把展开
        # 状态与滚动位置恢复回来。
        self.tree.on_expand = lambda index: self.on_tree_expand(index)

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

    def bind_tree_row(self, view, index, text):
        # `index` 是 items 下标（不是可见行号），所以它直接就是 `FileTree`
        # 那一行——两者的行序是同一个列表。
        view.find("label").text = self.files.label(index)
        view.find("icon").icon = ui.icon(self.files.icon_for(index))

    # ── 交互 ──

    def on_pick(self, index):
        self.status.text = "选中了第 " + str(index) + " 条：" + self.cards.text

    def on_open(self, index):
        self.status.text = "打开了第 " + str(index) + " 条（再点一次同一项）"

    def on_tree_pick(self, index):
        # 树的 `selected` 是 items 下标（不是可见行号），所以要查表才能拿到
        # 真实路径——`tree.text` 只是名字。
        self.status.text = "选中：" + self.files.path_of(index)

    def on_tree_expand(self, index):
        # 有孩子才需要重新赋值：返回 0 表示这一行没读出东西（没权限、或者
        # 已经读过），那时重排只会把滚动位置抖一下。
        added = self.files.expand(index)
        if added == 0:
            return
        self.tree.items = self.files.rows()
        self.layout()

    def tree_row_of(self, item_index):
        # items 下标 → 可见行号。`row_view` 收的是后者，展开状态下两者相同，
        # 但仍走库的换算而不是假定相等。
        return self.tree.item_of_row(item_index)

    def click_tree_row(self, item_index):
        # 用真实鼠标事件点第 item_index 条数据那一行：与用户点一下走的是
        # 同一条路径（`dispatchMouseDown` → `onRowPressed` → `toggleRow` →
        # `on_expand`）。直接调 `on_tree_expand` 只能验回调接线，验不到
        # 「树有没有在展开时喊一声」。
        row = self.tree_row_of(item_index)
        if row < 0:
            return False
        area = self.tree.bounds
        x = area[0] + 60
        y = area[1] + row * self.tree.row_height + self.tree.row_height // 2
        self.win.mouse_down(x, y)
        self.win.mouse_up(x, y)
        self.layout()
        return True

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
    #
    # 行数不写死：这棵树读的是真实 home，每台机器的目录数都不同。断言的是
    # **关系**（折叠少、展开多、可见数 ≤ 总数），而不是某个数字。
    print("tree_count_lazy:" +
          str(page.tree.visible_count < page.tree.count))
    print("tree_live_small:" + str(page.tree.live_rows < 20))
    print("tree_row_kind:" + str(page.tree.row_view(0).kind))

    # 展开全部之后可见行等于 items 条数：`count` 是数据条数、`visible_count`
    # 是「此刻真的能看见几行」，两者在折叠状态下不同，展开后重合。
    page.tree.expanded = True
    page.layout()
    print("tree_expanded:" +
          str(page.tree.visible_count == page.tree.count))
    page.tree.expanded = False
    page.layout()
    print("tree_folded:" + str(page.tree.visible_count < page.tree.count))
    # 让窗口开起来时树是展开的，观众一眼能看见层级。
    page.tree.expanded = True
    page.layout()

    # ── 懒加载：点开一个目录才读盘 ──
    #
    # 根在构造时已经看过一层，所以判据落在**还没读过的子目录**上。顺序是
    # 「折叠 → 点根展开 → 点子目录」：直接 `expanded = True` 会把已加载的
    # 目录全标成展开，那时点子目录是**折叠**，行数只会变少。
    page.tree.expanded = False
    page.layout()
    page.click_tree_row(0)
    page.layout()
    folder = page.files.first_subdir_line()
    rows_before = page.tree.visible_count
    if folder > 0 and page.click_tree_row(folder):
        page.layout()
        rows_after = page.tree.visible_count
        # 判据是「这个目录的子项真的插进来了」：`loaded` 记了读盘这件事，
        # 行数记了「插进去的行到达了可见行」。只看前者时，一个「读了却没重新
        # 赋 items」的实现照样通过——回调跑完画面不变。
        loaded = page.files.loaded.get(page.files.path_of(folder))
        print("tree_lazy_loaded:" + str(loaded and rows_after > rows_before))
        # 再点一次是折叠：可见行必须回到展开之前。这一条要求「上面真的展开
        # 过」——否则一个从不懒加载的实现（行数一直没变）也能通过。
        page.click_tree_row(folder)
        page.layout()
        print("tree_lazy_folded:" +
              str(loaded and rows_after > rows_before and
                  page.tree.visible_count == rows_before))
    else:
        # 一个可展开的子目录都没有的 home 不该让示例失败，但也不能假装通过。
        print("tree_lazy_loaded:none")
        print("tree_lazy_folded:none")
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

    # 找一个**文件**行，确认它的图标不是文件夹。
    #
    # 不取末行：真实目录里最后一个子项可能是目录、也可能被截断，而示例要
    # 验的是「文件走文件图标」。`FileTree` 每层都会列若干文件，所以从下往上
    # 找第一行非目录即可；一个都没有时明确打 `none`，不假装通过。
    file_line = page.files.first_file_line()
    if file_line >= 0:
        page.tree.selected = file_line
        page.layout()
        row = page.tree.row_view(page.tree_row_of(file_line))
        if row:
            print("tree_file_icon:" + row.find("icon").icon.source)
        else:
            print("tree_file_icon:none")
    else:
        print("tree_file_icon:none")
    page.tree.selected = -1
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
