# os 示例：目录操作——建目录、列目录、删文件。
#
# 演示 `src/libs/os`。它只提供三件事：`listdir` / `makedirs` / `remove`，
# 与 CPython 的 `os` 同名同义。判「路径在不在」是另一个库（`os.path`）的事，
# 分开打包是为了「只判存在性的脚本不该把目录遍历拖进产物」。
#
#   dist\pcc.exe --exe examples\os\directories.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 与 CPython 的唯一差异：失败返回 False / None，不抛异常 ──
#
#   os.makedirs(p)   成功 True；p 已存在且是目录也算 True（对齐 exist_ok=True）
#   os.remove(p)     成功 True；p 不存在返回 False
#   os.listdir(p)    返回名字列表（原样顺序，不排序）；失败返回 None
#
# 判断「失败了没有」要显式比对返回值。这不是偷懒：语言没有宽泛的异常通道，
# 库层用返回值表达失败，脚本里 `if not os.remove(p):` 就读得懂。
#
# ── 为什么把这几步收进一个类 ──
#
# 它们是一条**有顺序的流水线**：建目录 → 放文件 → 列 → 删 → 清理。收进类
# 的收益不是「更抽象」，而是**路径只在构造时拼一次**——原先 `ROOT + "/inbox"`
# 在七处重复，改一次演示目录名要全文搜。
#
# 参数名刻意不叫 `root`：`self.root = root` 里的 `self.root` 会被编成模块级
# 槽 `root`，而 `root` 同时是形参——两者撞上时编译器按「函数里改了模块级变量
# 却没写 global」报错。所以形参叫 `directory`，字段才叫 `root`。

import os

ROOT = "aipy_os_demo"


class DirectoryDemo:
    def __init__(self, directory):
        self.root = directory
        self.inbox = directory + "/inbox"

    def make_dirs(self):
        # ── 1. 递归建目录：父目录不存在也能一次建好 ──
        # 重复运行不出错——这正是对齐 exist_ok=True 的意义。
        print("建根目录: " + str(os.makedirs(self.root)))
        print("建子目录: " + str(os.makedirs(self.inbox)))
        print("重复建同一目录: " + str(os.makedirs(self.inbox)))

    def populate(self):
        # ── 2. 用 fs 往里放几个文件（os 自己不会写文件）──
        # 先写 b 再写 a：listdir 给的是文件系统的原始顺序，这一步刻意不按
        # 字母顺序写，好让下面那句 sort 真的有话可说。
        with open(self.inbox + "/b.txt", "w") as handle:
            handle.write("b\n")
        with open(self.inbox + "/a.txt", "w") as handle:
            handle.write("a\n")

    def list_entries(self):
        # ── 3. 列目录：返回的是名字，不是完整路径 ──
        entries = os.listdir(self.inbox)
        # listdir 刻意不排序（与 CPython 一致：给的是文件系统的原始顺序）。
        # 要稳定输出就自己 sort。
        entries.sort()
        print("目录内容: " + str(entries))
        print("条目数: " + str(len(entries)))

    def missing_dir(self):
        # ── 4. 不存在的目录：返回 None，而不是抛异常 ──
        print("列不存在的目录: " + str(os.listdir(self.root + "/nope")))

    def remove_files(self):
        # ── 5. 删文件：成功 True，再删一次 False（不是异常）──
        print("删 a.txt: " + str(os.remove(self.inbox + "/a.txt")))
        print("再删一次: " + str(os.remove(self.inbox + "/a.txt")))

    def remove_directory(self):
        # ── 6. remove 只删文件；传目录会被明确拒绝 ──
        # 这一条是故意的：`remove` 与 `rmdir` 在用法上经常被搞混，而删错一个
        # 目录的损失比删错一个文件大得多。
        print("对目录调 remove: " + str(os.remove(self.inbox)))

    def cleanup(self):
        # ── 7. 清理 ──
        os.remove(self.inbox + "/b.txt")

    def run(self):
        self.make_dirs()
        self.populate()
        self.list_entries()
        self.missing_dir()
        self.remove_files()
        self.remove_directory()
        self.cleanup()


DirectoryDemo(ROOT).run()
