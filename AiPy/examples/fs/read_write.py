# fs 示例 1：文件对象——写、读、追加、逐行遍历。
#
# 演示 `src/libs/fs` 提供的东西，**只用 fs**：这一份不 import 任何其它库，所以
# 产物里只会有 fs 的函数（`os.path` / `os` 是另外两个库）。
#
# `open` 是 Python 的**内建**，不是模块函数，所以脚本里直接写 `open(...)`：
# 它由 fs 这个 pylib 用 AIPY_PYLIB_BUILTIN 注册成裸名（与 `len` / `print`
# 一样不用 import）。
#
#   dist\pcc.exe --exe examples\fs\read_write.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 与 CPython 的对应关系 ──
#
#   CPython                    AiPy
#   ──────────────────────     ──────────────────────────────
#   open(p, "w")               open(p, "w")
#   f.read() / f.readline()    f.read() / f.readline()     同名同义
#   f.write(x) 返回字符数      同左
#   f.closed（属性）            f.closed()（本语言没有属性访问）
#
# 「属性变方法」是**语言层面**的差异，不是偷懒：AiPy 只认 `self.x` 与
# `模块.函数`，没有通用属性访问，所以文件状态只能做成方法。
#
# ── 为什么包成一个类、把路径放进字段 ──
#
# 原先 `PATH` 是模块级常量，四段 `with open(PATH)` 各自重复它。现在路径是
# `FileDemo` 的字段：换一个演示文件名只需要构造一次，不必改四处。
#
# 每一步仍然是一个方法，名字就是它演示的那件事（`write` / `read_all` /
# `append` / `read_lines` / `stdio_state` / `missing_file`）。它们**按顺序**
# 共享同一个文件，所以文件句柄这类中间结果放进 `self` 而不是在方法之间靠
# 参数传递——这正是「一串操作作用于同一个对象」的形态。

PATH = "aipy_fs_demo.txt"


class FileDemo:
    def __init__(self, path):
        self.path = path
        # `read_all` 读到的全文与 `stdio_state` 打开的句柄，都会被后面的
        # 自检用到，所以留成字段。
        self.text = ""
        # 名字不能叫 `handle`：`self.handle` 会被编成模块级槽 `handle`，
        # 而下面每一段 `with open(...) as handle` 也占这个名字。两者撞上时
        # 编译器按「函数里改了模块级变量却没写 global」报错。
        self.opened = None

    def write(self):
        # ── 1. 写入：with 退出时一定关闭（提前 return / 循环里 break 也一样）──
        # 用 "w" 而不是 "a"：示例重复运行时从这里重新开始，不累积旧内容。
        with open(self.path, "w") as handle:
            print("写入 alpha 返回字符数: " + str(handle.write("alpha\n")))
            print("写入 beta  返回字符数: " + str(handle.write("beta\n")))

    def read_all(self):
        # ── 2. 读全部 ──
        with open(self.path) as handle:
            self.text = handle.read()
        print("读回 " + str(len(self.text)) + " 个字符")

    def append(self):
        # ── 3. 追加：a 模式不截断原内容 ──
        with open(self.path, "a") as handle:
            handle.write("gamma\n")

    def read_lines(self):
        # ── 4. 逐行遍历 + readline ──
        # `for line in f` 走的是 Python 的迭代协议（VM 只认 `__iter__`，不认识
        # 「文件」这个概念），行尾的 `\n` 会保留，所以要自己 strip。
        names = []
        with open(self.path) as handle:
            for line in handle:
                names.append(line.strip())
        print("逐行读完: " + str(names))

        with open(self.path) as handle:
            print("readline: [" + handle.readline().strip() + "]")
        return names

    def stdio_state(self):
        # ── 5. 显式关闭：closed() 是方法而不是属性 ──
        # 句柄留在字段上：自检要读 `closed()`，而它必须在方法返回之后仍然
        # 有效——这正是「显式关闭」与 `with` 的区别。
        self.opened = open(self.path)
        print("关闭前 closed(): " + str(self.opened.closed()))
        self.opened.close()
        print("关闭后 closed(): " + str(self.opened.closed()))

    def missing_file(self):
        # ── 6. 打开不存在的文件：抛 FileNotFoundError，与 CPython 一致 ──
        # `except` 能接住，说明库层报的错类型与语言层是同一套。
        try:
            missing = open("aipy_fs_no_such_file.txt")
            print("不该走到这里")
        except FileNotFoundError as error:
            print("打开不存在的文件: FileNotFoundError")

    def self_check(self, names):
        # ── 7. 自检 ──
        checks = []
        checks.append(len(self.text) == 11)
        checks.append(names == ["alpha", "beta", "gamma"])
        checks.append(self.opened.closed())
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))

    def run(self):
        self.write()
        self.read_all()
        self.append()
        names = self.read_lines()
        self.stdio_state()
        self.missing_file()
        self.self_check(names)


FileDemo(PATH).run()
