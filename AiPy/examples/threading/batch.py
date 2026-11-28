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

import threading


def square(n):
    return n * n


def label(n):
    return "item-" + str(n)


# ── 1. 一次提交一批 ──
numbers = [3, 1, 4, 1, 5]
for n in numbers:
    threading.start("square", n)

print("提交后还在跑的任务数: " + str(threading.pending() >= 0))

results = threading.waitAll()
results.sort()
print("平方结果: " + str(results))

# ── 2. 返回值可以是字符串，也可以是别的类型 ──
index = 0
while index < 3:
    threading.start("label", index)
    index = index + 1

names = threading.waitAll()
names.sort()
print("标签: " + str(names))

# ── 3. 函数不存在：提交时就失败，返回 0 ──
# 这正是「校验发生在提交时」的价值：错误指向下面这一行，而不是某个
# 后来才跑起来的子线程。
print("提交不存在的函数: " + str(threading.start("no_such_function", 1)))

# ── 4. 自检 ──
checks = []
checks.append(results == [1, 1, 9, 16, 25])
checks.append(names == ["item-0", "item-1", "item-2"])
passed = 0
for ok in checks:
    if ok:
        passed = passed + 1
print("自检通过: " + str(passed) + " / " + str(len(checks)))
