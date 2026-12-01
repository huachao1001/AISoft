# threading 示例 2：丢出去、收结果——AiPy 独有的三个函数。
#
# 标准库没有这三个，它们服务于「并行算一段、收回来」这种最常见的脚本写法：
#
#   threading.start("函数名", 参数...)   一行提交，不用自己管 Thread 对象
#   threading.waitAll()                 等全部结束，按完成顺序返回结果列表
#   threading.pending()                 还没完成的任务数（非阻塞）
#
#   dist\pcc.exe --exe examples\threading\batch.py batch.exe ^
#       --build-dir build --lib-dir build
#
# `waitAll()` 的结果顺序是**完成顺序**，不是提交顺序。所以脚本里要稳定输出
# 就自己 sort——这份示例正是这么做的。
#
# 提交时就会校验：函数不存在、参数个数不对，`start` 立刻返回 0（任务号），
# 而不是等到子线程里才炸。错误与脚本那一行不会脱钩。
#
# ── 被提交的函数必须是模块级，这是语言事实 ──
#
# `threading.start("名字", ...)` 在子线程里调的是「按名字从函数表里找人」，
# 只传脚本给的那些参数。类方法在表里叫 `类.方法`、第一个参数是 `self`，而
# 这里没有实例可传；参数个数一校验就通不过，`start` 返回 0（失败），任务
# 不会跑。**失败不报错**，所以症状是「结果列表是空的」。
#
# 所以 `square` / `label` 留在模块级。它们本来就是纯函数（输入一个数、输出
# 一个结论），那也正是适合并行的形状——需要携带状态的场景见 `threads.py`：
# 类实例放模块级，再用一个薄的模块级函数转调。

import threading


def square(n):
    return n * n


def label(n):
    return "item-" + str(n)


class BatchSquares:
    """一批平方：提交、等、排序。"""

    def __init__(self, numbers):
        self.numbers = numbers
        self.results = []

    def submit(self):
        # ── 1. 一次提交一批 ──
        for n in self.numbers:
            threading.start("square", n)
        print("提交后还在跑的任务数: " + str(threading.pending() >= 0))

    def collect(self):
        self.results = threading.waitAll()
        self.results.sort()
        print("平方结果: " + str(self.results))

    def run(self):
        self.submit()
        self.collect()


class BatchLabels:
    """一批标签：演示返回值不必是数字。"""

    def __init__(self, count):
        self.count = count
        self.names = []

    def run(self):
        # ── 2. 返回值可以是字符串，也可以是别的类型 ──
        index = 0
        while index < self.count:
            threading.start("label", index)
            index = index + 1

        self.names = threading.waitAll()
        self.names.sort()
        print("标签: " + str(self.names))


class SelfCheck:
    def __init__(self, results, names):
        self.results = results
        self.names = names

    def bad_target(self):
        # ── 3. 函数不存在：提交时就失败，返回 0 ──
        # 这正是「校验发生在提交时」的价值：错误指向下面这一行，而不是某个
        # 后来才跑起来的子线程。
        print("提交不存在的函数: " + str(threading.start("no_such_function", 1)))

    def run(self):
        # ── 4. 自检 ──
        checks = []
        checks.append(self.results == [1, 1, 9, 16, 25])
        checks.append(self.names == ["item-0", "item-1", "item-2"])
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))


squares = BatchSquares([3, 1, 4, 1, 5])
squares.run()

labels = BatchLabels(3)
labels.run()

checker = SelfCheck(squares.results, labels.names)
checker.bad_target()
checker.run()
