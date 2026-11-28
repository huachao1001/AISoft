#!/usr/bin/env python3
"""`src/libs/time` 的基础测试：五个函数 + 边界输入 + 函数级按需 + 示例。

── 为什么不断言具体时间值 ──

钟表和时区是环境的属性，不是被测代码的属性。断言 `time.time() > 1600000000`
是「它确实在往前走」，断言具体数字只会让测试在别的机器上飘。

── 三个容易退化的点 ──

1. `sleep(0)` / `sleep(-1)`：CPython 当 0 处理。改成「负数报错」之后脚本
   里的 `sleep(max(0, x))` 就多余了，而退化时功能测试不一定踩到。
2. `localtime()` 返回 7 个字段的**列表**（不是 struct_time）。少一个字段、
   或者多一个字段，下标访问就会静默读到别的东西。
3. `strftime` 的缓冲区不够时要**扩容重试**，不能截断——被截断的时间字符串
   看起来完全正常，那种错最难发现。

用法：check_time.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


FUNCTIONS = '''import time

now = time.time()
print("time_ok " + str(now > 1600000000.0))

a = time.monotonic()
time.sleep(0.02)
b = time.monotonic()
print("sleep_ok " + str(b > a))
# monotonic 只能往前：再取一次不该变小。
print("monotonic " + str(time.monotonic() >= b))

parts = time.localtime()
print("fields " + str(len(parts)))
print("year_ok " + str(parts[0] > 2000))
print("month_ok " + str(parts[1] >= 1 and parts[1] <= 12))
print("day_ok " + str(parts[2] >= 1 and parts[2] <= 31))
print("hour_ok " + str(parts[3] >= 0 and parts[3] <= 23))

# %Y-%m-%d 一定是 10 个字符；只判长度，不断言具体日期。
print("strftime_len " + str(len(time.strftime("%Y-%m-%d")) == 10))
print("strftime_year " + str(len(time.strftime("%Y")) == 4))
'''

FUNCTIONS_EXPECTED = '''time_ok True
sleep_ok True
monotonic True
fields 7
year_ok True
month_ok True
day_ok True
hour_ok True
strftime_len True
strftime_year True
'''

# 零与负数 sleep 当 0 处理，不崩、不抛。
EDGE_SLEEP = '''import time

time.sleep(0)
time.sleep(-1)
time.sleep(-0.5)
print("edge_sleep_ok True")
'''

# 超长输出：格式串里的字面量比缓冲区初值长时必须扩容，不能截断。
# 用 40 个「年」当字面量，若实现按「格式串长度」分配就会溢出或截断。
LONG_FORMAT = '''import time

stamp = time.strftime("%Y" + "年" * 40)
print("long_ok " + str(stamp.endswith("年" * 40)))
print("non_empty " + str(len(stamp) > 40))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_time.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_time_')
    try:
        print('── time 功能 ──')
        exe = libtest.check_case(pcc, scratch, '时钟与格式化', 'functions',
                                 FUNCTIONS, FUNCTIONS_EXPECTED,
                                 build_dir, lib_dir)
        if exe:
            libtest.check_linked(
                pcc, '五个函数都用到了', exe,
                [('time', 'localtime'), ('time', 'monotonic'),
                 ('time', 'sleep'), ('time', 'strftime'), ('time', 'time')])

        print()
        print('── 边界输入 ──')
        libtest.check_case(pcc, scratch, '零与负数 sleep', 'edge', EDGE_SLEEP,
                           'edge_sleep_ok True\n', build_dir, lib_dir)
        libtest.check_case(pcc, scratch, '长格式串不截断', 'long', LONG_FORMAT,
                           'long_ok True\nnon_empty True\n',
                           build_dir, lib_dir)

        print()
        print('── 函数级按需 ──')
        probes = [
            ('time', 'import time\nprint(time.time() > 0)\n',
             [('time', 'time')]),
            ('sleep', 'import time\ntime.sleep(0)\nprint(True)\n',
             [('time', 'sleep')]),
            ('monotonic', 'import time\nprint(time.monotonic() > 0)\n',
             [('time', 'monotonic')]),
            # localtime 与 strftime 各占一个 .cpp：它们曾经同处
            # fn_format.cpp，而这条测试当时把「两个都链进来」写成了期望值
            # —— 等于把退化固化下来。共用逻辑现在在 clock_helper.h。
            ('localtime', 'import time\nprint(len(time.localtime()))\n',
             [('time', 'localtime')]),
            ('strftime', 'import time\nprint(len(time.strftime("%Y")))\n',
             [('time', 'strftime')]),
        ]
        for name, source, expected in probes:
            script = libtest.write_script(scratch, 'only_' + name, source)
            probe = os.path.join(scratch, 'only_%s.exe' % name)
            built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('只调 %s 的探针打包' % name, False,
                              built.stderr.strip() or built.stdout.strip())
            else:
                libtest.check_linked(pcc, '只调 %s' % name, probe, expected)

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'time', os.path.join(scratch, 'examples'), build_dir, lib_dir,
            {'clock.py': [
                '现在晚于 2020 年: True',
                '计时有效: True',
                '零与负数 sleep 安全: True',
                '字段数: 7',
                '年份合理: True',
                '日期长度: True',
                '自检通过: 4 / 4',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('time 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
