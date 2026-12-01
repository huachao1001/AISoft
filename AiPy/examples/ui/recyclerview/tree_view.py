# `TreeView` 示例：缩进、折叠、懒加载。
#
# ── 这个文件要证明的四件事 ──
#
# 1. **树就是一个自定义的列表**：它与列表共用回收池、滚动、选中、悬停，
#    差别只有「行数从哪来」与「每行多画一段缩进」。
# 2. **折叠只改「哪几行可见」**：不改数据、不改每行对应哪一条。
# 3. **懒加载**：点开一个目录才读盘，插进子行，再重新赋 `items`。
# 4. **回收在树里同样生效**：不是「树就整棵建出来」。
#
# ── 树的数据为什么是「缩进 + 名字」的行 ──
#
# 树的 `items` 只是文本行，树自己不知道行以外的结构。所以「展开一个目录」
# 必须由数据这一侧完成：库里没有可懒加载的节点对象，也不该在 C++ 里调
# `os.listdir`（那会把文件系统塞进 `ui`）。
#
# 做法是**点开时才读盘**：展开某一行的瞬间读它的直接子项、插进 `items`，再
# 重新赋一次 `items`（树会按路径键恢复展开状态）。
#
# ── 为什么每层只列前几项 ──
#
# home 下（尤其 AppData、node_modules）动辄上万项，全列出来会让「展开」停住
# 好一会儿。示例要演的是「树能展开」，不是「把磁盘做成索引」。
#
# ── 这个窗口会一直开着 ──
#
# 不写 `after()` 自动关窗：窗口在用户关掉它之前就该一直开着。证据全部打在
# `show()` 之前——`show()` 阻塞在消息循环里，而那正是测试要读这些行的时刻。
import os
import os.path
import ui

from model import RecordStore


# ── 真实文件树：根是用户 home ──
class FileTree:
    MAX_DIRS = 12
    MAX_FILES = 6
    # 这些目录动辄几万项，且对「这是一棵树」毫无帮助。
    SKIP = [".git", "node_modules", "__pycache__", ".venv", "venv",
            ".cache", ".conda", ".nuget", ".rustup"]

    def __init__(self, root_path):
        self.root = root_path
        # 读过的目录（绝对路径）。避免同一个目录被反复扫盘。
        self.loaded = {}
        self.items = []
        self.paths = []
        self.append_line(0, self.basename(root_path), root_path, True)
        self.absorb(0, root_path)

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
        #   * 子项 > 1 —— 只多一行时「行数变多」太容易碰巧成立。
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


class TreePage:
    def __init__(self, win, root):
        self.win = win
        self.root = root
        self.status = root.find("status")
        self.counter = root.find("counter")
        self.plain = root.find("plain")
        self.tree = root.find("tree")
        self.expand = root.find("expand")
        self.fold = root.find("fold")

        # 对照列表：一列写死的文字。它与树共用同一个回收池，只是「行数从哪
        # 来」不同。
        store = RecordStore(400)
        rows = []
        for i in range(store.count()):
            rows.append(store.title(i))
        self.plain.items = rows

        # 右边那棵树读的是**真实的文件系统**：根是用户 home，点开一个目录才
        # 去读它的子项。所以它不是一份写死的数据，与左边那份恰好相反——这正
        # 说明树与列表共用的是回收机制，而不是数据来源。
        self.files = FileTree(os.path.expanduser("~"))
        self.tree.items = self.files.rows()
        # 项模板走 XML：左边一个 ImageView、右边一句标签。图标在绑定回调里
        # 按「是不是目录」换——目录走系统外壳的黄色文件夹，文件走关联图标。
        self.tree.row_factory = self.make_tree_row
        self.tree.on_bind = self.bind_tree_row
        self.tree.on_select = self.on_tree_pick
        # 点开目录才读盘：回调里插好子行、重新赋 `items`，树按路径键把展开
        # 状态与滚动位置恢复回来。
        self.tree.on_expand = self.on_tree_expand

        self.expand.on_click = self.on_expand_all
        self.fold.on_click = self.on_fold_all

    def make_tree_row(self, index):
        return ui.load("tree_row")

    def bind_tree_row(self, view, index, text):
        # `index` 是 items 下标（不是可见行号），所以它直接就是 `FileTree`
        # 那一行——两者的行序是同一个列表。
        view.find("label").text = self.files.label(index)
        view.find("icon").icon = ui.icon(self.files.icon_for(index))

    # ── 交互 ──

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

    def on_expand_all(self, ev):
        self.tree.expanded = True
        self.layout()

    def on_fold_all(self, ev):
        self.tree.expanded = False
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

    def layout(self):
        self.win.layout()


class TreeDemo:
    def __init__(self, title):
        self.title = title
        self.win = None
        self.root = None
        self.page = None

    def build(self):
        self.win = ui.window(self.title)
        self.win.width = 900
        self.win.height = 640
        self.root = ui.load("tree_view")
        self.page = TreePage(self.win, self.root)
        self.win.set_content(self.root)

    def shape(self):
        # ── 树与列表是同一个 RecyclerView ──
        #
        # 三条判据对应「树就是一个自定义的列表」这句话的三个部分：
        #
        #   * `count` 是**可见行**数，不是 items 条数——折叠会改变它；
        #   * `live` 远小于可见行数：回收池在树里同样生效，不是「整棵建出来」；
        #   * `row_kind` 是 group：树用的是 XML 项模板，不是库造的 Label。
        #
        # 行数不写死：这棵树读的是真实 home，每台机器的目录数都不同。断言的
        # 是**关系**（折叠少、展开多、可见数 ≤ 总数），而不是某个数字。
        page = self.page
        page.layout()
        page.counter.text = str(page.tree.visible_count) + " 行可见"
        print("tree_count_lazy:" +
              str(page.tree.visible_count < page.tree.count))
        print("tree_live_small:" + str(page.tree.live_rows < 20))
        print("tree_row_kind:" + str(page.tree.row_view(0).kind))

        # 展开全部之后可见行等于 items 条数：`count` 是数据条数、
        # `visible_count` 是「此刻真的能看见几行」，两者在折叠状态下不同，
        # 展开后重合。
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

    def lazy(self):
        # ── 懒加载：点开一个目录才读盘 ──
        #
        # 根在构造时已经看过一层，所以判据落在**还没读过的子目录**上。顺序是
        # 「折叠 → 点根展开 → 点子目录」：直接 `expanded = True` 会把已加载的
        # 目录全标成展开，那时点子目录是**折叠**，行数只会变少。
        page = self.page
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
            # 行数记了「插进去的行到达了可见行」。只看前者时，一个「读了却没
            # 重新赋 items」的实现照样通过——回调跑完画面不变。
            loaded = page.files.loaded.get(page.files.path_of(folder))
            print("tree_lazy_loaded:" + str(loaded and rows_after > rows_before))
            # 再点一次是折叠：可见行必须回到展开之前。这一条要求「上面真的
            # 展开过」——否则一个从不懒加载的实现（行数一直没变）也能通过。
            page.click_tree_row(folder)
            page.layout()
            print("tree_lazy_folded:" +
                  str(loaded and rows_after > rows_before and
                      page.tree.visible_count == rows_before))
        else:
            # 一个可展开的子目录都没有的 home 不该让示例失败，但也不能假装
            # 通过。
            print("tree_lazy_loaded:none")
            print("tree_lazy_folded:none")
        page.tree.expanded = True
        page.layout()

    def icons(self):
        # ── 目录与文件的图标 ──
        #
        # 判据是「图标来源是 bitmap」：资源管理器那个黄色文件夹是多色的，
        # 图标字体做不出来，只能问 shell 要一张位图。`source` 为 `glyph` 时
        # 说明退回了单色字形——那种情况下画面上是灰线条，而脚本侧完全看不出
        # 区别。
        #
        # 这一段必须在树**展开之后**：折叠时只有根节点可见，末行查不到。
        page = self.page
        tree_row0 = page.tree.row_view(0)
        print("tree_icon_source:" + tree_row0.find("icon").icon.source)
        # 图标必须带透明区：壳图标从 HICON 转过来，透明区一旦被写成不透光的
        # 黑，画面上就是「文件夹贴了一张黑底」，而 `source` 仍是 bitmap、
        # 尺寸也对。
        print("tree_icon_transparent:" +
              str(tree_row0.find("icon").icon.transparent))

        # 找一个**文件**行，确认它的图标不是文件夹。
        #
        # 不取末行：真实目录里最后一个子项可能是目录、也可能被截断，而示例
        # 要验的是「文件走文件图标」。`FileTree` 每层都会列若干文件，所以从
        # 下往上找第一行非目录即可；一个都没有时明确打 `none`，不假装通过。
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

    def finish(self):
        page = self.page
        page.status.text = "展开 " + str(page.tree.visible_count) + " 行"
        page.layout()
        print("status:" + page.status.text)

    def run(self):
        self.build()
        self.shape()
        self.lazy()
        self.icons()
        self.finish()
        print("show:" + str(self.win.show()))
        print("closed")


TreeDemo("树视图").run()
