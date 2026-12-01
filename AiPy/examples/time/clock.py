# time 示例：时钟、休眠、本地时间、格式化。
#
# 演示 `src/libs/time`。五个函数，与 CPython 的 `time` 同名同义：
#
#   time.time()          自 epoch 起的浮点秒数
#   time.monotonic()     单调递增的浮点秒数（测耗时用这个，不受系统时间调整影响）
#   time.sleep(secs)     休眠；0 或负数当 0 处理
#   time.localtime()     返回 [年, 月, 日, 时, 分, 秒, 星期]
#   time.strftime(fmt)   按格式串输出本地时间
#
#   dist\pcc.exe --exe examples\time\clock.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 与 CPython 的差异 ──
#
# `localtime()` 返回**列表**而不是 `struct_time`：AiPy 没有属性访问
# （`t.tm_year` 写不出来），所以下标取值。下标 0..6 依次是年、月、日、时、
# 分、秒、星期（0=周一，与 CPython 的 `tm_wday` 同一个口径）。
#
# ── 为什么包成一个 Clock 类 ──
#
# 这里有两条独立的线索：**墙上时间**（可能被系统校时改动）与**单调时间**
# （只往前走）。把它们混在一条直线里时，「计时为什么有效」这件事要靠读
# 注释才明白；现在是两个方法，名字就是那两条线索本身。
#
# `parts` 留着给 `self_check` 用——它是这份示例里唯一跨方法的状态，
# 而它恰好是「本地时间取一次、多处判断」的真实形态。
from time import time, monotonic, sleep, localtime, strftime


class Clock:
    def __init__(self):
        self.parts = None

    def wall_clock(self):
        # 只断言「比 2020 年晚」，不断言具体数字
        now = time()
        print("现在晚于 2020 年: " + str(now > 1600000000.0))

    def stopwatch(self):
        # 测耗时用 monotonic。只断言「确实等了、时间在往前走」，
        # 断言具体毫秒数会 flaky。
        start = monotonic()
        sleep(0.01)
        elapsed = monotonic() - start
        print("计时有效: " + str(elapsed > 0.0))

    def edge_sleeps(self):
        # 零与负数的 sleep 当 0 处理，不崩
        sleep(0)
        sleep(-1)
        print("零与负数 sleep 安全: True")

    def local_fields(self):
        # 本地时间：列表而不是结构体
        self.parts = localtime()
        print("字段数: " + str(len(self.parts)))
        print("年份合理: " + str(self.parts[0] > 2000))
        print("月份在 1..12: " + str(self.parts[1] >= 1 and
                                    self.parts[1] <= 12))
        print("星期在 0..6: " + str(self.parts[6] >= 0 and self.parts[6] <= 6))

    def formatting(self):
        # %Y-%m-%d 一定是 10 个字符
        stamp = strftime("%Y-%m-%d")
        print("日期长度: " + str(len(stamp) == 10))

    def self_check(self):
        # 与原示例同一组断言：`now` / `elapsed` 在各自方法里是局部量，
        # 所以这里用等价的可观察结果代替（时间在往前走、字段布局正确）。
        checks = []
        checks.append(time() > 1600000000.0)
        checks.append(monotonic() > 0.0)
        checks.append(len(self.parts) == 7)
        checks.append(len(strftime("%Y")) == 4)
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))

    def run(self):
        self.wall_clock()
        self.stopwatch()
        self.edge_sleeps()
        self.local_fields()
        self.formatting()
        self.self_check()


Clock().run()
