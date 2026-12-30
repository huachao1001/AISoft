#!/usr/bin/env python3
"""本地模块 import 的端到端验证。

── 这里验的是什么 ──

`import pkg.mod` / `from pkg.mod import X` 这两条写法在 **AiPy 里指的是
本地源文件**（`pkg/mod.py`），而不是 pylib。这一层有三处会静默出错的地方，
每一处都真的编一遍、跑一遍来钉住：

1. **名字绑定**：`from m import X` 之后 `X` 要指到 `m` 里的那个全局槽。
   绑错时症状是运行期报「扩展函数 X 没有链接进来」——那条错误会把排查
   引向按需链接，而真正的问题是别名没建立。
2. **类与函数的编法不同**：`X(...)` 在 X 是类时走 INSTANTIATE、是函数时
   走 CALL。走错不会崩，只会报一句莫名其妙的「没有链接进来」。
3. **模块级变量**：`import m` 之后 `m.CONST` 要读得到。漏了这条的症状是
   `'NoneType' object has no attribute '...'`——因为属性链被当成普通
   属性访问，而模块名在运行期根本不是对象。

── 为什么还要验「单文件产物一字不变」 ──

这个功能最容易伤到的不是它自己，而是**不用它的人**。所以最后一条用例
编一份没有任何 import 的脚本，断言它仍然能跑、且与 CPython 输出一致。

── 为什么不用 CPython 对拍全部用例 ──

AiPy 的本地模块是**编译期静态拼接**，语义与 CPython 的运行期 import 在
边界情形（循环 import、部分初始化）上刻意不同，那些差异本身是要断言的
对象。所以只有「顺带证明没退化」的那几条用 CPython 对拍。

用法：check_import.py <pcc.exe> <aipy_run.exe>
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
AIPY = os.path.normpath(os.path.join(HERE, '..'))

FAILURES = []


def check(label, ok, detail=''):
    if ok:
        print('  ✓ %s' % label)
    else:
        FAILURES.append('%s：%s' % (label, detail))
        print('  ✗ %s  %s' % (label, detail))
    return ok


def run(argv, **kwargs):
    return subprocess.run(argv, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', **kwargs)


def write(root, relative, text):
    """按相对路径写一个源文件，自动建目录。"""
    path = os.path.join(root, relative.replace('/', os.sep))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write(text)
    return path


def compile_and_run(pcc, aipy_run, script, scratch, name):
    """编一份脚本并跑起来，返回 (退出码, stdout, stderr)。

    正常路径跑字节码；打包形态另有一条用例。这里只走路字节码——本地模块
    的解析发生在**编译期**，与打包方式无关，所以验一次就够。
    """
    bc = os.path.join(scratch, name + '.bc')
    built = run([pcc, script, bc])
    if built.returncode != 0:
        return built.returncode, '', built.stderr.strip() + built.stdout.strip()
    done = run([aipy_run, bc])
    return done.returncode, done.stdout, done.stderr.strip()


def expect_output(pcc, aipy_run, scratch, name, files, main_body, expected):
    """在临时目录里摆好 files、写主脚本、编、跑、比对输出。"""
    root = os.path.join(scratch, 'case_' + name)
    if os.path.isdir(root):
        shutil.rmtree(root)
    os.makedirs(root)
    for relative, text in files:
        write(root, relative, text)
    script = write(root, 'main.py', main_body)

    code, out, err = compile_and_run(pcc, aipy_run, script, scratch, name)
    if code != 0:
        return check(name, False, err[:300])
    if out != expected:
        return check(name, False, '期望 %r，实际 %r' % (expected, out))
    return check(name, True)


def expect_failure(pcc, scratch, name, files, main_body, needle):
    """编译必须失败，且错误里要出现 needle。"""
    root = os.path.join(scratch, 'case_' + name)
    if os.path.isdir(root):
        shutil.rmtree(root)
    os.makedirs(root)
    for relative, text in files:
        write(root, relative, text)
    script = write(root, 'main.py', main_body)

    bc = os.path.join(scratch, name + '.bc')
    built = run([pcc, script, bc])
    if built.returncode == 0:
        return check(name, False, '本该编译失败，却通过了')
    text = built.stderr + built.stdout
    if needle not in text:
        return check(name, False, '错误里没有 %r：%s' % (needle, text[:300]))
    return check(name, True)


def main(argv):
    if len(argv) < 3:
        print('用法: check_import.py <pcc.exe> <aipy_run.exe>', file=sys.stderr)
        return 2
    pcc = os.path.abspath(argv[1])
    aipy_run = os.path.abspath(argv[2])
    for path in (pcc, aipy_run):
        if not os.path.isfile(path):
            print('找不到 %s' % path, file=sys.stderr)
            return 2

    scratch = tempfile.mkdtemp(prefix='aipy_import_')
    try:
        print('── from-import：函数 ──')
        expect_output(pcc, aipy_run, scratch, 'from_function', [
            ('mathx.py',
             'def double(n):\n'
             '    return n * 2\n'
             '\n'
             'def triple(n):\n'
             '    return n * 3\n'),
        ],
            'from mathx import double\n'
            'print(double(21))\n',
            '42\n')

        print('── from-import：类 ──')
        expect_output(pcc, aipy_run, scratch, 'from_class', [
            ('shapes.py',
             'class Point:\n'
             '    def __init__(self, x, y):\n'
             '        self.x = x\n'
             '        self.y = y\n'
             '    def norm(self):\n'
             '        return self.x * self.x + self.y * self.y\n'),
        ],
            'from shapes import Point\n'
            'p = Point(3, 4)\n'
            'print(p.norm())\n',
            '25\n')

        print('── from-import：模块级常量 ──')
        expect_output(pcc, aipy_run, scratch, 'from_constant', [
            ('config.py',
             'NAME = "AiPy"\n'
             'VERSION = 3\n'),
        ],
            'from config import NAME, VERSION\n'
            'print(NAME + " v" + str(VERSION))\n',
            'AiPy v3\n')

        print('── from-import：别名 ──')
        expect_output(pcc, aipy_run, scratch, 'from_alias', [
            ('util.py',
             'def shout(s):\n'
             '    return s.upper() + "!"\n'),
        ],
            'from util import shout as yell\n'
            'print(yell("hi"))\n',
            'HI!\n')

        print('── import：属性链调用与常量 ──')
        expect_output(pcc, aipy_run, scratch, 'import_chain', [
            ('pkg/__placeholder__.py', ''),
            ('pkg/calc.py',
             'BASE = 100\n'
             '\n'
             'def add(a, b):\n'
             '    return a + b + BASE\n'
             '\n'
             'class Box:\n'
             '    def __init__(self, n):\n'
             '        self.n = n\n'
             '    def twice(self):\n'
             '        return self.n * 2\n'),
        ],
            'import pkg.calc\n'
            'print(pkg.calc.add(1, 2))\n'
            'print(pkg.calc.BASE)\n'
            'b = pkg.calc.Box(7)\n'
            'print(b.twice())\n',
            '103\n'
            '100\n'
            '14\n')

        print('── import：模块别名 ──')
        # `import X as Y` 之后通过 Y 取类/函数/常量。早先这条路径把别名
        # 记成一个不存在的全局槽（本地模块没有「模块对象」），运行期读出来
        # 是 None，症状是「这个类型没有方法 Point（接收者是 None）」。
        expect_output(pcc, aipy_run, scratch, 'module_alias', [
            ('shapes.py',
             'SIDES = 4\n'
             '\n'
             'def area(n):\n'
             '    return n * n\n'
             '\n'
             'class Point:\n'
             '    def __init__(self, x, y):\n'
             '        self.x = x\n'
             '        self.y = y\n'
             '    def norm(self):\n'
             '        return self.x * self.x + self.y * self.y\n'),
        ],
            'import shapes as sh\n'
            'print(sh.SIDES)\n'
            'print(sh.area(5))\n'
            'p = sh.Point(3, 4)\n'
            'print(p.norm())\n',
            '4\n'
            '25\n'
            '25\n')

        print('── 本地模块函数与类的关键字实参 ──')
        expect_output(pcc, aipy_run, scratch, 'keyword_args', [
            ('mathx.py',
             'def add(a, b=2, c=3):\n'
             '    return a * 100 + b * 10 + c\n'
             '\n'
             'class Box:\n'
             '    def __init__(self, x=1, y=2):\n'
             '        self.x = x\n'
             '        self.y = y\n'
             '    def total(self, k=0):\n'
             '        return self.x + self.y + k\n'),
        ],
            'from mathx import add, Box\n'
            'import mathx\n'
            'print(add(c=9, a=1))\n'
            'print(mathx.add(b=5, a=2))\n'
            'b = Box(y=8, x=3)\n'
            'print(b.x, b.y)\n'
            'print(b.total(k=4))\n'
            'print(mathx.Box(x=7).total())\n',
            '129\n'
            '253\n'
            '3 8\n'
            '15\n'
            '9\n')

        print('── import 后 from-import 同一个模块 ──')
        expect_output(pcc, aipy_run, scratch, 'mixed', [
            ('lib.py',
             'def one():\n'
             '    return 1\n'
             '\n'
             'def two():\n'
             '    return 2\n'),
        ],
            'import lib\n'
            'from lib import two\n'
            'print(lib.one() + two())\n',
            '3\n')

        print('── 传递依赖：A 依赖 B，主脚本依赖 A ──')
        expect_output(pcc, aipy_run, scratch, 'transitive', [
            ('base.py',
             'def origin():\n'
             '    return 10\n'),
            ('mid.py',
             'from base import origin\n'
             '\n'
             'def scaled(n):\n'
             '    return origin() * n\n'),
        ],
            'from mid import scaled\n'
            'print(scaled(4))\n',
            '40\n')

        print('── 两个模块的同名函数互不干扰 ──')
        expect_output(pcc, aipy_run, scratch, 'same_name', [
            ('one.py',
             'def value():\n'
             '    return "one"\n'),
            ('two.py',
             'def value():\n'
             '    return "two"\n'),
        ],
            'from one import value as a\n'
            'from two import value as b\n'
            'print(a())\n'
            'print(b())\n',
            'one\n'
            'two\n')

        print('── 两个模块的同名变量互不干扰 ──')
        expect_output(pcc, aipy_run, scratch, 'slide_names', [
            ('left.py',
             'counter = "left"\n'
             'def bump():\n'
             '    return counter\n'),
            ('right.py',
             'counter = "right"\n'
             'def bump():\n'
             '    return counter\n'),
        ],
            'from left import bump as lb\n'
            'from right import bump as rb\n'
            'print(lb())\n'
            'print(rb())\n',
            'left\n'
            'right\n')

        print('── 错误：模块没有这个导出名 ──')
        expect_failure(pcc, scratch, 'missing_name', [
            ('only.py',
             'def present():\n'
             '    return 1\n'),
        ],
            'from only import absent\n'
            'print(absent())\n',
            "has no name 'absent'")

        print('── 错误：循环 import ──')
        expect_failure(pcc, scratch, 'cycle', [
            ('cyc/a.py',
             'from cyc.b import bval\n'
             'aval = 1\n'),
            ('cyc/b.py',
             'from cyc.a import aval\n'
             'bval = 2\n'),
        ],
            'from cyc.a import aval\n'
            'print(aval)\n',
            'import each other in a cycle')

        print('── 错误：本地模块里的语法错误带文件与行号 ──')
        expect_failure(pcc, scratch, 'module_syntax', [
            ('broken.py',
             'def ok():\n'
             '    return 1\n'
             'def bad(:\n'
             '    return 2\n'),
        ],
            'from broken import ok\n'
            'print(ok())\n',
            'broken.py:')

        print('── pylib 的 from-import：短名要绑到限定名 ──')
        # 这一条曾经是个真实缺陷：`from os.fileassoc import register` 只把
        # 模块名记进 import 表，短名 `register` 被当成**裸名**，打包时报
        # 「不是内建、也没有库声明它」——而库明明声明了 os.fileassoc.register。
        # 判据是「打包成功且产物里链接的是限定名」，不是编译通过。
        root = os.path.join(scratch, 'case_pylib_from')
        os.makedirs(root, exist_ok=True)
        script = write(root, 'main.py',
                       'from sys import argv\n'
                       'print(len(argv()) > 0)\n')
        app = os.path.join(scratch, 'pylib_from.exe')
        built = run([pcc, '--exe', script, app,
                     '--build-dir', os.path.dirname(pcc),
                     '--lib-dir', os.path.dirname(pcc)])
        if built.returncode != 0:
            check('pylib_from_import', False,
                  (built.stderr + built.stdout).strip()[:300])
        else:
            linked = run([pcc, '--linked-info', app])
            has_argv = 'sys' in linked.stdout and 'argv' in linked.stdout
            done = run([app], input='')
            check('pylib_from_import',
                  has_argv and done.returncode == 0
                  and done.stdout == 'True\n',
                  'linked=%r out=%r err=%r'
                  % (linked.stdout[:120], done.stdout, done.stderr[:160]))

        print('── 系统库 import 不受影响 ──')
        # 必须走打包形态：`aipy_run.exe` 是开发工具，不链接任何 pylib，
        # 直接用它会得到「扩展函数 json.dumps 没有链接进来」——那是它本来的
        # 形态，与 import 无关。判据是「本地模块机制没有把 pylib 导入当成
        # 本地文件」，所以要真的打一次包再看输出。
        root = os.path.join(scratch, 'case_system_lib')
        os.makedirs(root, exist_ok=True)
        script = write(root, 'main.py',
                       'import json\n'
                       'print(json.dumps({"a": 1}))\n')
        app = os.path.join(scratch, 'system_lib.exe')
        built = run([pcc, '--exe', script, app,
                     '--build-dir', os.path.dirname(pcc),
                     '--lib-dir', os.path.dirname(pcc)])
        if built.returncode != 0:
            check('system_lib', False,
                  (built.stderr + built.stdout).strip()[:300])
        else:
            done = run([app], input='')
            # AiPy 的 json.dumps 用紧凑格式（无空格），与 CPython 不同——
            # 那是 json 库自己的取舍（见 examples/json/roundtrip.py），
            # 这里只验「本地模块机制没有拦住 pylib 导入」。
            check('system_lib',
                  done.returncode == 0 and done.stdout == '{"a":1}\n',
                  'exit=%d out=%r err=%r' % (done.returncode, done.stdout,
                                             done.stderr[:200]))

        print('── 单文件产物：没有 import 的脚本一字不变地能跑 ──')
        root = os.path.join(scratch, 'case_plain')
        os.makedirs(root, exist_ok=True)
        body = (
            'total = 0\n'
            'for i in range(5):\n'
            '    total += i\n'
            'print(total)\n'
        )
        script = write(root, 'main.py', body)
        code, out, err = compile_and_run(pcc, aipy_run, script, scratch,
                                         'plain')
        check('plain（无 import）', code == 0 and out == '10\n',
              err[:200] if code == 0 else err[:200])

        print('── 无 import 的输出与 CPython 逐字节一致 ──')
        cpython = run([sys.executable, script])
        if cpython.returncode != 0:
            check('cpython_parity', False, cpython.stderr.strip()[:200])
        else:
            check('cpython_parity', cpython.stdout == out,
                  'CPython %r vs AiPy %r' % (cpython.stdout, out))

    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    print()
    if FAILURES:
        print('%d 项失败：' % len(FAILURES), file=sys.stderr)
        for item in FAILURES:
            print('  - ' + item, file=sys.stderr)
        return 1
    print('本地模块 import 全部通过。')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
