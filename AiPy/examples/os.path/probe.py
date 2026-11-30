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

import os
import os.path

DIR = "aipy_path_demo"
PATH = DIR + "/note.txt"

os.makedirs(DIR)
with open(PATH, "w") as handle:
    handle.write("hello\n")

# ── 1. 四种判断 ──
print("exists 文件: " + str(os.path.exists(PATH)))
print("exists 目录: " + str(os.path.exists(DIR)))
print("isfile 文件: " + str(os.path.isfile(PATH)))
print("isdir 文件: " + str(os.path.isdir(PATH)))
print("isdir 目录: " + str(os.path.isdir(DIR)))

# ── 2. 大小：是字节数，不是字符数 ──
#
# 写入的是 "hello\n" 6 个字符，但文本模式落盘时换行变成 CRLF，所以磁盘上
# 是 7 个字节。getsize 给的是**字节**数——这条差异正是「大小」与「长度」
# 不能混用的原因。
size = os.path.getsize(PATH)
print("getsize: " + str(size))
print("非空: " + str(size > 0))

# ── 3. 不存在的东西：判断一律 False，大小是 -1 ──
print("exists 不存在: " + str(os.path.exists(DIR + "/nope.txt")))
print("isfile 不存在: " + str(os.path.isfile(DIR + "/nope.txt")))
print("getsize 不存在: " + str(os.path.getsize(DIR + "/nope.txt")))

# ── 4. 清理 ──
os.remove(PATH)
print("清理后 exists: " + str(os.path.exists(PATH)))

# ── 5. expanduser：把开头的 `~` 换成用户主目录 ──
#
# 与 CPython 同义。`~foo` 是别人的主目录，Windows 上没有这个概念，所以原样
# 返回——把它拼到当前用户下面会得到一个看起来合法、其实不存在的路径。
home = os.path.expanduser("~")
print("主目录存在: " + str(os.path.isdir(home)))
print("展开子路径: " + str(os.path.expanduser("~/x") == home + "/x"))
print("别人的 home 原样: " + str(os.path.expanduser("~someone/x")))

# ── 6. 自检 ──
checks = []
checks.append(os.path.isdir(DIR))
checks.append(os.path.getsize(PATH) == -1)
passed = 0
for ok in checks:
    if ok:
        passed = passed + 1
print("自检通过: " + str(passed) + " / " + str(len(checks)))
