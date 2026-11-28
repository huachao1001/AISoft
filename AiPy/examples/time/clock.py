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

import time

# ── 1. 墙上时间：只断言「比 2020 年晚」，不断言具体数字 ──
now = time.time()
print("现在晚于 2020 年: " + str(now > 1600000000.0))

# ── 2. 测耗时用 monotonic ──
start = time.monotonic()
time.sleep(0.01)
elapsed = time.monotonic() - start
# 只断言「确实等了、时间在往前走」。断言具体毫秒数会 flaky。
print("计时有效: " + str(elapsed > 0.0))

# ── 3. 零与负数的 sleep 当 0 处理，不崩 ──
time.sleep(0)
time.sleep(-1)
print("零与负数 sleep 安全: True")

# ── 4. 本地时间：列表而不是结构体 ──
parts = time.localtime()
print("字段数: " + str(len(parts)))
print("年份合理: " + str(parts[0] > 2000))
print("月份在 1..12: " + str(parts[1] >= 1 and parts[1] <= 12))
print("星期在 0..6: " + str(parts[6] >= 0 and parts[6] <= 6))

# ── 5. 格式化：%Y-%m-%d 一定是 10 个字符 ──
stamp = time.strftime("%Y-%m-%d")
print("日期长度: " + str(len(stamp) == 10))

# ── 6. 自检 ──
checks = []
checks.append(now > 1600000000.0)
checks.append(elapsed > 0.0)
checks.append(len(parts) == 7)
checks.append(len(time.strftime("%Y")) == 4)
passed = 0
for ok in checks:
    if ok:
        passed = passed + 1
print("自检通过: " + str(passed) + " / " + str(len(checks)))
