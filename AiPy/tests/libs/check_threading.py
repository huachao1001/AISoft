#!/usr/bin/env python3
"""`src/libs/threading` 的基础测试：功能 + 函数级按需 + CPython 对齐 + 示例。

── 验什么 ──

线程是第一个「具体能力库」，它同时验证三件独立的事：

1. **功能**：脚本函数真的在后台线程执行，结果回到主线程。
2. **函数级按需**：只调 `threading.pending` 的产物里不该有 `Thread`/`start`
   的代码。这条是设计理念第二条的落点，也是与模块级链接的关键区别。
3. **标准库对齐**：`Thread` / `Lock` / `Event` 的方法名与语义和 CPython
   `threading` 一致（差别只有 target 写名字）。

第 2 条只能真的链接两次、再看链接器收到的符号来验——`/INCLUDE` 没点到名
的 obj 根本不会被抽出，而它「没被抽出」在源码层面看不出来。

── 为什么不与 CPython 逐行比对 ──

`Thread` 的第一个参数是**函数名**而不是 target 函数（语言里函数不是值），
所以同一份源码在 CPython 里跑不了。比对「输出」只能靠断言关键行；比对
「语义」靠逐条用例的期望值，每条都对应一句 CPython 的行为。

用法：check_threading.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check

# 两个函数分别在不同线程跑，用 waitAll 收结果。
# 结果顺序与完成顺序有关，所以脚本内排序后再打印，避免 flaky。
USE_THREAD = '''import threading


def square(n):
    return n * n


def greet(name):
    return "hello " + name


threading.start("square", 7)
threading.start("greet", "world")

values = threading.waitAll()
values.sort()
for item in values:
    print(item)
'''

EXPECTED = "49\nhello world\n"

# 只调 pending：不该需要 start/Thread/waitAll 的任何代码。
ONLY_PENDING = '''import threading

print(threading.pending())
'''

# 用到不存在的函数：必须在提交时就失败，返回 0 而不是静默排队。
BAD_FUNCTION = '''import threading

print(threading.start("no_such_function", 1))
'''

# with 的完整语义：return / break / continue 都必须调 __exit__。
# 漏一条的症状是「第二次进锁永久阻塞」，所以最后再进一次是核心断言。
WITH_EXIT = '''import threading

lock = threading.Lock()


def early_return():
    with lock:
        return "returned"


def early_break():
    for i in range(3):
        with lock:
            if i == 1:
                break
    return "broke"


print(early_return())
print(early_break())

with lock:
    print("still alive")
'''

EXPECTED_WITH = "returned\nbroke\nstill alive\n"

# current_thread：主线程叫 MainThread，worker 叫 Worker-N。
CURRENT_THREAD = '''import threading


def whoami():
    return threading.current_thread()


print(threading.current_thread())
threading.start("whoami")
names = threading.waitAll()
print(names[0])
'''

# Thread 对象：start/join/is_alive/name 与标准库同名同义。
THREAD_OBJECT = '''import threading

TOTAL = 0
lock = threading.Lock()


def bump(n):
    global TOTAL
    with lock:
        TOTAL = TOTAL + n


t = threading.Thread("bump", 5)
print(t.name())
print(t.is_alive())
t.start()
t.join()
print(t.is_alive())
print(TOTAL)
'''

EXPECTED_THREAD_OBJECT = "bump\nFalse\nFalse\n5\n"

# 两次 start 同一个 Thread 是无效的（CPython 会抛 RuntimeError，这里返回
# False 并保持线程只跑一次）。
THREAD_DOUBLE_START = '''import threading

COUNT = 0
lock = threading.Lock()


def once():
    global COUNT
    with lock:
        COUNT = COUNT + 1


t = threading.Thread("once")
t.start()
t.start()
t.join()
print(COUNT)
'''

# Event：set/is_set/wait 与标准库同义。
EVENT = '''import threading

ready = threading.Event()
print(ready.is_set())
ready.set()
print(ready.is_set())
ready.wait()
print("waited")
ready.clear()
print(ready.is_set())
'''

EXPECTED_EVENT = "False\nTrue\nwaited\nFalse\n"

# 提交时参数个数校验：Thread("bump") 少一个参数，start 返回 False，
# join 立刻返回，不阻塞、不崩溃。
THREAD_BAD_ARGS = '''import threading


def bump(n):
    return n


t = threading.Thread("bump")
t.start()
t.join()
print("done")
'''

# poll()：非阻塞取一个已完成的结果。先 waitAll 清空，再确认 poll 返回 None。
POLL = '''import threading


def one():
    return 1


threading.start("one")
values = threading.waitAll()
print("all " + str(values))
print("poll " + str(threading.poll() == None))
print("pending " + str(threading.pending()))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_threading.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_threading_')
    try:
        # ── 1. 功能：脚本函数真的在后台跑，结果正确 ──
        print('── 功能 ──')
        exe = libtest.check_case(pcc, scratch, '后台线程结果', 'use_thread',
                                 USE_THREAD, EXPECTED, build_dir, lib_dir,
                                 timeout=30)
        if exe:
            # 产物里应当只列真的调用到的函数。
            linked = set(libtest.linked_functions(pcc, exe))
            wanted = {('threading', 'start'), ('threading', 'waitAll')}
            check('产物注册项包含 start/waitAll', wanted.issubset(linked),
                  str(sorted(linked)))
            check('产物里没有多余函数（不该有 Thread/Event/Lock）',
                  linked == wanted, str(sorted(linked)))

        # ── 2. 函数级按需：只用 pending，别的函数不该进产物 ──
        print()
        print('── 函数级按需 ──')
        script = libtest.write_script(scratch, 'only_pending', ONLY_PENDING)
        probe = os.path.join(scratch, 'only_pending.exe')
        built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只调 pending 的打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            libtest.check_linked(pcc, '只调 pending', probe,
                                 [('threading', 'pending')])
            code, out, err = libtest.run_exe(probe)
            check('只调 pending 的运行', code == 0 and out.strip() == '0',
                  'rc=%d out=%r' % (code, out))

        # ── 3. 提交时校验：函数不存在必须立刻返回 0，不能静默排队 ──
        print()
        print('── 参数与调用校验 ──')
        libtest.check_case(pcc, scratch, '函数不存在返回 0', 'bad_function',
                           BAD_FUNCTION, '0\n', build_dir, lib_dir)
        libtest.check_case(pcc, scratch, '参数个数校验', 'thread_bad_args',
                           THREAD_BAD_ARGS, 'done\n', build_dir, lib_dir)

        # ── 4. with 的完整语义：return/break/continue 都调 __exit__ ──
        #
        # 漏一条的症状不是报错，是「第二次进锁永久阻塞」——所以最后再 with
        # 一次才是真正的断言。这条只能真的跑 exe，没法静态检查。
        print()
        print('── with 语义 ──')
        libtest.check_case(pcc, scratch, 'with 完整语义', 'with_exit',
                           WITH_EXIT, EXPECTED_WITH, build_dir, lib_dir,
                           timeout=20)

        # ── 5. Thread / Lock / Event 对齐 ──
        print()
        print('── 标准库对齐 ──')
        libtest.check_case(pcc, scratch, 'Thread 对象', 'thread_object',
                           THREAD_OBJECT, EXPECTED_THREAD_OBJECT,
                           build_dir, lib_dir)
        libtest.check_case(pcc, scratch, '重复 start 只跑一次',
                           'thread_double', THREAD_DOUBLE_START, '1\n',
                           build_dir, lib_dir)
        libtest.check_case(pcc, scratch, 'Event 语义', 'event', EVENT,
                           EXPECTED_EVENT, build_dir, lib_dir)

        # current_thread 的名字带 Worker-N 编号，逐个比对会绑死在实现细节上，
        # 所以单独断言前缀。
        script = libtest.write_script(scratch, 'current_thread',
                                      CURRENT_THREAD)
        exe = os.path.join(scratch, 'current_thread.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('current_thread 打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            lines = out.split()
            check('current_thread 名字',
                  code == 0 and len(lines) == 2
                  and lines[0] == 'MainThread'
                  and lines[1].startswith('Worker-'),
                  'rc=%d out=%r' % (code, out))

        # ── 6. poll / pending ──
        libtest.check_case(pcc, scratch, 'poll 取空返回 None', 'poll', POLL,
                           'all [1]\npoll True\npending 0\n',
                           build_dir, lib_dir)

        # ── 7. 示例 ──
        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'threading', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'threads.py': [
                '启动前线程数: 1',
                '完成的任务数: 4',
                '汇总 TOTAL = 4950',
                '主线程仍能拿到锁',
                '线程名: MainThread',
            ],
             'batch.py': [
                '提交后还在跑的任务数: True',
                '平方结果: [1, 1, 9, 16, 25]',
                "标签: ['item-0', 'item-1', 'item-2']",
                '提交不存在的函数: 0',
                '自检通过: 2 / 2',
            ]}, timeout=30)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('threading 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
