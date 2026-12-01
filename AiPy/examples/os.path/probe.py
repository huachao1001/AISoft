# os.path 示例：只判存在性与大小，不碰目录遍历。
#
# 演示 `src/libs/os_path`。它提供四个函数，与 CPython 的 `os.path` 同名同义：
#
#   os.path.exists(p)    文件或目录存在
#   os.path.isfile(p)    存在且是文件
#   os.path.isdir(p)     存在且是目录
#   os.path.getsize(p)   字节数；失败返回 -1
#
#   dist\pcc.exe --exe examples\os.path\probe.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 为什么这四件事单独一个库 ──
#
# 只判「文件在不在」的脚本不该把 `os.listdir` 的目录遍历、`os.makedirs` 的
# 递归建目录一起拖进产物。分开打包之后，按需链接落在真正用得着的函数上。
#
# ── 与 CPython 的唯一差异：getsize 失败返回 -1 ──
#
# CPython 抛 FileNotFoundError。这里刻意返回 **-1 而不是 0**：0 是一个合法
# 的空文件大小，用 0 表示失败会让「空文件」与「读不到」分不开。
#
# ── 为什么探针是「准备、问、清理」三个类 ──
#
# 这份示例的每一段其实都在问同一个问题（这个路径在不在、多大），差别只在
# 问的对象：存在的文件、存在的目录、不存在的东西、`~` 展开后的路径。
#
# 所以抽出一个 `probe()`——它是唯一读 `os.path` 的地方。`Probe.run()` 里
# 列的是「问哪些问题」，名字就是那一段演示什么；要换一组路径来问，只改
# 对应的那个方法。原先这些 `print("exists 文件: " + ...)` 是一条直线，
# 加一个问题就得想「该插在第几行」。

import os
import os.path

DIR = "aipy_path_demo"
PATH = DIR + "/note.txt"


class Probe:
    """一次判断，结果由调用方打印。

    为什么不让它自己打印：同一组判断在「准备阶段」与「清理之后」都要跑一遍
    （第 1 段与第 4 段），而那两遍的**前缀文字不同**。所以它只回答值，措辞
    留在调用点上——那种「同一份逻辑、两处文案」的形态在示例里很常见。
    """

    def exists(self, path):
        return os.path.exists(path)

    def isfile(self, path):
        return os.path.isfile(path)

    def isdir(self, path):
        return os.path.isdir(path)

    def size(self, path):
        return os.path.getsize(path)


class PathDemo:
    def __init__(self, directory):
        self.dir = directory
        self.path = directory + "/note.txt"
        self.byte_count = 0
        self.probe = Probe()

    def prepare(self):
        # ── 0. 准备：建目录、写一个文件 ──
        # 文本模式落盘时换行变成 CRLF，所以下面 `getsize` 是 7 而不是 6。
        os.makedirs(self.dir)
        with open(self.path, "w") as handle:
            handle.write("hello\n")

    def kinds(self):
        # ── 1. 四种判断 ──
        print("exists 文件: " + str(self.probe.exists(self.path)))
        print("exists 目录: " + str(self.probe.exists(self.dir)))
        print("isfile 文件: " + str(self.probe.isfile(self.path)))
        print("isdir 文件: " + str(self.probe.isdir(self.path)))
        print("isdir 目录: " + str(self.probe.isdir(self.dir)))

    def byte_size(self):
        # ── 2. 大小：是字节数，不是字符数 ──
        #
        # 写入的是 "hello\n" 6 个字符，但文本模式落盘时换行变成 CRLF，所以
        # 磁盘上是 7 个字节。getsize 给的是**字节**数——这条差异正是
        # 「大小」与「长度」不能混用的原因。
        self.byte_count = self.probe.size(self.path)
        print("getsize: " + str(self.byte_count))
        print("非空: " + str(self.byte_count > 0))

    def absent(self):
        # ── 3. 不存在的东西：判断一律 False，大小是 -1 ──
        missing = self.dir + "/nope.txt"
        print("exists 不存在: " + str(self.probe.exists(missing)))
        print("isfile 不存在: " + str(self.probe.isfile(missing)))
        print("getsize 不存在: " + str(self.probe.size(missing)))

    def cleanup(self):
        # ── 4. 清理 ──
        os.remove(self.path)
        print("清理后 exists: " + str(self.probe.exists(self.path)))

    def home(self):
        # ── 5. expanduser：把开头的 `~` 换成用户主目录 ──
        #
        # 与 CPython 同义。`~foo` 是别人的主目录，Windows 上没有这个概念，所以
        # 原样返回——把它拼到当前用户下面会得到一个看起来合法、其实不存在的
        # 路径。
        home = os.path.expanduser("~")
        print("主目录存在: " + str(self.probe.isdir(home)))
        print("展开子路径: " + str(os.path.expanduser("~/x") == home + "/x"))
        print("别人的 home 原样: " + str(os.path.expanduser("~someone/x")))

    def self_check(self):
        # ── 6. 自检 ──
        # 注意这一句读的是 `size()`，与第 2 段那个字段不是同一件事：文件已经
        # 被删了，所以现在的答案是 -1。这两条断言一起说明「删掉之后大小是
        # -1」，那正是与 CPython 的差异所在。
        checks = []
        checks.append(self.probe.isdir(self.dir))
        checks.append(self.probe.size(self.path) == -1)
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))

    def run(self):
        self.prepare()
        self.kinds()
        self.byte_size()
        self.absent()
        self.cleanup()
        self.home()
        self.self_check()


PathDemo(DIR).run()
