#!/usr/bin/env python3
"""`examples/` 的可执行验证：只验**语言本身**，不验任何库。

── 这里验的是什么 ──

`examples/` 只放「最基础的 Python 语法与内建」——变量、算术、条件、循环、
函数、列表、字典、切片、字符串方法、内建函数。这些东西不需要任何 pylib，
所以它们**都能在 CPython 里跑，且输出必须逐字节相同**。

这是「AiPy 实现的是 Python 子集」这句话唯一的证据：如果 `01_basics.py`
的输出与 CPython 不一致，那说明语义有偏差；如果它跑不起来，那说明语言本身
坏了。这两条都不该由某个库的测试来担保。

── 库的示例去哪了 ──

`examples/<模块>/`。每个库自己的 `tests/libs/check_<库>.py` 负责打包并
实跑自己的示例。这样加一个库不用改这里的任何一行，也不会出现「一个库的示例混在
语言示例里，读者以为它也是基础语法」。

── 怎么判「一致」──

期望值**不是人写的**，而是 CPython 现场跑出来的。手写的期望值写错就永远
绿，保护不了任何东西。

── 为什么还要打包成 exe 实跑 ──

第 2 条不是重复劳动：尾部索引写错时字节码本身完全正确，坏的是「怎么读
回来」，只有真的跑一次 exe 才发现。而示例正是交付形态的最小样本。

用法：check_examples.py <pcc.exe> <aipy_run.exe> <build 目录> [lib 目录]
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
AIPY = os.path.normpath(os.path.join(HERE, '..'))


def run_vm(pcc, aipy_run, script, out_dir):
    """编译脚本、用 AiPy 跑，返回 stdout。"""
    os.makedirs(out_dir, exist_ok=True)
    stem = os.path.splitext(os.path.basename(script))[0]
    path = os.path.join(out_dir, stem + '.bc')
    compiled = subprocess.run([pcc, script, path], capture_output=True,
                              text=True, encoding='utf-8', errors='replace')
    if compiled.returncode != 0:
        raise SystemExit('%s 编译失败：%s'
                         % (os.path.basename(script), compiled.stderr.strip()))

    completed = subprocess.run([aipy_run, path], capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('%s 执行失败：%s' % (os.path.basename(script),
                                            completed.stderr.strip()))
    return completed.stdout


def run_cpython(script):
    completed = subprocess.run([sys.executable, script], capture_output=True,
                               text=True, encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('%s 在 CPython 里跑不起来：%s'
                         % (os.path.basename(script), completed.stderr.strip()))
    return completed.stdout


def compare_with_cpython(pcc, aipy_run, script, out_dir):
    """逐行比对：两个实现的输出必须完全一致。"""
    expected = run_cpython(script)
    actual = run_vm(pcc, aipy_run, script, out_dir)
    if expected == actual:
        return None

    name = os.path.basename(script)
    expected_lines = expected.splitlines()
    actual_lines = actual.splitlines()
    problems = ['%s 的输出与 CPython 不一致：' % name]
    for index in range(max(len(expected_lines), len(actual_lines))):
        want = expected_lines[index] if index < len(expected_lines) else '<没有这一行>'
        got = actual_lines[index] if index < len(actual_lines) else '<没有这一行>'
        if want != got:
            problems.append('  第 %d 行' % (index + 1))
            problems.append('    CPython: %r' % want)
            problems.append('    AiPy   : %r' % got)
    return problems


def check_only_aipy(pcc, aipy_run, script, out_dir, required):
    """CPython 跑不了（用了独有内建）时，只校验关键行存在。"""
    actual = run_vm(pcc, aipy_run, script, out_dir)
    missing = [line for line in required if line not in actual]
    if not missing:
        return None
    return ['%s 缺少预期输出：' % os.path.basename(script)] + \
           ['  未找到: %r' % line for line in missing]


def bundle(pcc, script, out_dir, build_dir, lib_dir):
    """打包成 exe。返回 (产物路径, 错误说明)。"""
    os.makedirs(out_dir, exist_ok=True)
    stem = os.path.splitext(os.path.basename(script))[0]
    app = os.path.join(out_dir, stem + '.exe')
    completed = subprocess.run(
        [pcc, '--exe', script, app,
         '--build-dir', build_dir, '--lib-dir', lib_dir],
        capture_output=True, text=True, encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        return None, completed.stderr.strip() or completed.stdout.strip()
    return app, None


def check_bundle_matches(pcc, script, out_dir, expected, build_dir, lib_dir):
    """打包后的 exe 输出必须与给定期望一致。"""
    app, error = bundle(pcc, script, out_dir, build_dir, lib_dir)
    if app is None:
        stem = os.path.splitext(os.path.basename(script))[0]
        return ['%s 打包失败：%s' % (stem, error)]

    # 从产物所在目录启动：验证它靠 GetModuleFileName 而不是 argv[0] 找自己。
    ran = subprocess.run([app], input='', capture_output=True, text=True,
                         encoding='utf-8', errors='replace', cwd=out_dir)
    if ran.returncode != 0:
        stem = os.path.splitext(os.path.basename(script))[0]
        return ['%s.exe 执行失败：%s' % (stem, ran.stderr.strip())]
    if ran.stdout == expected:
        return None

    stem = os.path.splitext(os.path.basename(script))[0]
    problems = ['%s.exe 的输出与脚本不一致：' % stem]
    want = expected.splitlines()
    got = ran.stdout.splitlines()
    for index in range(max(len(want), len(got))):
        a = want[index] if index < len(want) else '<没有这一行>'
        b = got[index] if index < len(got) else '<没有这一行>'
        if a != b:
            problems.append('  第 %d 行' % (index + 1))
            problems.append('    期望: %r' % a)
            problems.append('    实际: %r' % b)
    return problems


# ── 每个示例的判据 ──
#
# 只有两种：与 CPython 逐字节一致（纯 Python 子集），或者「用了 AiPy 独有
# 内建」（CPython 跑不了，只能断言关键行）。
CPYTHON_EXAMPLES = ('01_basics.py', '02_wordcount.py', '04_tool.py')

# `03_builtins.py` 用了 AiPy 独有的内建（format_text / char_from_code），
# CPython 里没有，所以只能断言关键结果。
ONLY_AIPY = {
    '03_builtins.py': [
        "int 解析失败: invalid literal for int() with base 10: 'not a number'",
        '除零: division by zero',
        '坐标 (10, 20)',
        '1 + 2 = 3',
        '自检通过: 5 / 5',
        '注意 round(2.5) = 2 （银行家舍入）',
    ],
}


def main(argv):
    if len(argv) < 4:
        print('用法: check_examples.py <pcc.exe> <aipy_run.exe> '
              '<build 目录> [lib 目录]', file=sys.stderr)
        return 2
    pcc = os.path.abspath(argv[1])
    aipy_run = os.path.abspath(argv[2])
    build_dir = os.path.abspath(argv[3])
    lib_dir = os.path.abspath(argv[4]) if len(argv) > 4 else build_dir
    for path in (pcc, aipy_run):
        if not os.path.isfile(path):
            print('找不到 %s' % path, file=sys.stderr)
            return 2
    out_dir = os.path.join(os.environ.get('TEMP', '.'), 'aipy_examples')

    examples = os.path.join(AIPY, 'examples')
    failures = []

    scripts = sorted(name for name in os.listdir(examples)
                     if name.endswith('.py'))
    known = set(CPYTHON_EXAMPLES) | set(ONLY_AIPY)
    unregistered = [name for name in scripts if name not in known]
    if unregistered:
        # 新加一份示例却忘了登记判据时当场报出来。静默跳过等于「示例过时了
        # 没人知道」，而示例的受害者正是照着它写代码的新用户。
        failures.append('examples/ 里有未登记判据的示例：%s'
                        % ', '.join(unregistered))

    # ── 1. 与 CPython 逐字节比对 ──
    for name in CPYTHON_EXAMPLES:
        script = os.path.join(examples, name)
        if not os.path.isfile(script):
            failures.append('缺少示例 %s' % name)
            continue
        problems = compare_with_cpython(pcc, aipy_run, script, out_dir)
        if problems:
            failures.extend(problems)
        else:
            print('ok   %-17s 与 CPython 输出完全一致' % name)

    # ── 2. AiPy 独有内建：断言关键行 ──
    for name, required in ONLY_AIPY.items():
        script = os.path.join(examples, name)
        if not os.path.isfile(script):
            failures.append('缺少示例 %s' % name)
            continue
        problems = check_only_aipy(pcc, aipy_run, script, out_dir, required)
        if problems:
            failures.extend(problems)
        else:
            print('ok   %-17s %d 条关键输出' % (name, len(required)))

    # ── 3. 每份示例都打包成 exe 实跑 ──
    #
    # 期望值：能对拍 CPython 的用它，其余用 VM 跑出来的（那一层上面已经
    # 验过与预期一致）。
    for name in scripts:
        script = os.path.join(examples, name)
        if name in CPYTHON_EXAMPLES:
            expected = run_cpython(script)
        elif name in ONLY_AIPY:
            expected = run_vm(pcc, aipy_run, script, out_dir)
        else:
            continue
        problems = check_bundle_matches(pcc, script, out_dir, expected,
                                       build_dir, lib_dir)
        if problems:
            failures.extend(problems)
        else:
            print('ok   %-17s 打包成 exe 后输出一致'
                  % (os.path.splitext(name)[0] + '.exe'))

    if failures:
        for line in failures:
            print(line, file=sys.stderr)
        return 1
    print()
    print('%d 份语言示例全部通过（CPython 对拍 + 打包实跑）。' % len(scripts))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
