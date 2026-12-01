# threading 示例：把工作分到后台线程，用锁保护共享状态。
#
# 演示 `src/libs/threading`。它与 `text` 一样是**独立静态库**，按脚本实际调用到
# 的函数链接：只用 `Thread` 和 `Lock` 时，`Event`/`waitAll` 的代码一个字节都
# 不会被链进来。
#
#   dist\pcc.exe --exe examples\threading\threads.py threads.exe ^
#       --build-dir build --lib-dir build
#
# ── 与标准库的写法对照 ──
#
# CPython：
#     t = threading.Thread(target=worker, args=(0, 25))
#     t.start(); t.join()
#
# AiPy 里函数不是值（`Value` 没有函数类型，`g = f` 编译不过），也不支持
# 关键字传参，所以 target 写**函数名**：
#     t = threading.Thread("worker", 0, 25)
#     t.start(); t.join()
#
# start/join/is_alive 的语义与标准库一致。
#
# ── 这个例子算的是什么 ──
#
# 四个后台任务各自累加一段区间，主线程等它们全部结束后校验总额。故意让每个
# 任务都要改同一个全局求和，以便演示 `with lock:`——它是唯一能保证「两个线程
# 不同时改同一个变量」的写法。
#
# ── 为什么线程入口只能留在模块级 ──
#
# 这是这份示例与其它几份不一样的地方：`add_chunk` 是**模块级函数**，不是
# 某个类的方法。原因是 `threading.Thread("名字", ...)` 在子线程里调的是
# `machine.callFunction(program, 名字, 参数)`——它按名字从函数表里找人，然后
# 只传脚本给的那几个参数。方法在表里叫 `类.方法`（比如 `Worker.add_chunk`），
# 接受一个 `self` 作为第一个参数，而这里没有实例可传：`Thread("Worker.add_chunk",
# 0, 25)` 会把 0 当 `self`、把 25 当 `start`、`count` 则缺失——`submitNamed`
# 的参数个数校验通不过，任务号返回 0，`start()` 静默变成 `False`，总额一直是 0。
#
# 那个失败**不报错**（返回值约定：失败给 False / 0），所以症状是「程序跑完了、
# 数字是 0」。这不是可以绕过去的写法问题，是「线程入口必须是模块级函数」这条
# 语言事实。
#
# 所以这里分工是：**`add_chunk` 做事，`ChunkSum` 管流程**——谁起几个线程、
# 覆盖哪些区间、怎么校验，都在类里；被并行的那个函数留在模块级。想把逻辑
# 收进类，就把类实例放模块级、再用一个薄的模块级函数转调（见 `batch.py`）。

import threading

# 每个任务负责的区间长度。
CHUNK = 25

# 汇总结果。多个任务都会写它，所以每次写都要持锁。
TOTAL = 0
lock = threading.Lock()


def add_chunk(start, count):
    """把 [start, start+count) 累加进 TOTAL。

    `with lock:` 在退出时一定调 __exit__ —— 包括提前 return、循环里 break
    或 continue。锁没释放的症状是「程序偶发卡死」，而卡死点离这里很远。
    """
    subtotal = 0
    cursor = start
    while cursor < start + count:
        subtotal = subtotal + cursor
        cursor = cursor + 1

    # 函数里改模块级变量必须写 global，这是编译期强制检查的。
    global TOTAL
    with lock:
        TOTAL = TOTAL + subtotal

    return subtotal


class ChunkSum:
    """起线程、等线程、校验结果。不碰累加本身（那是 `add_chunk` 的事）。"""

    def __init__(self, chunk, task_count):
        self.chunk = chunk
        self.task_count = task_count
        self.threads = []

    def before(self):
        # 报出当前线程数：此刻后台还没开始跑，应当只有主线程。
        print("启动前线程数: " + str(threading.active_count()))

    def dispatch(self):
        # 起 task_count 个线程，覆盖 0..(chunk*task_count-1) 各区间。
        index = 0
        while index < self.task_count:
            t = threading.Thread("add_chunk", index * self.chunk, self.chunk)
            self.threads.append(t)
            t.start()
            index = index + 1

    def wait(self):
        for t in self.threads:
            t.join()
        print("完成的任务数: " + str(len(self.threads)))
        print("汇总 TOTAL = " + str(TOTAL))

    def verify(self):
        # ── 自检：算对了没有 ──
        # 0+1+...+(chunk*n-1) 的和。打包成 exe 之后没人会读源码，所以关键结果
        # 自己验。期望值在这里现算，不是写死的常数——换 task_count 也不用改。
        expected = 0
        n = 0
        while n < self.chunk * self.task_count:
            expected = expected + n
            n = n + 1

        if TOTAL != expected:
            print("自检失败：TOTAL 应当是 " + str(expected))

        # join 之后线程都不在了，但主线程还能继续用这把锁——上面任何一次 with
        # 漏了释放，这里就会卡死。
        with lock:
            print("主线程仍能拿到锁")

        print("线程名: " + threading.current_thread())

    def run(self):
        self.before()
        self.dispatch()
        self.wait()
        self.verify()


ChunkSum(CHUNK, 4).run()
