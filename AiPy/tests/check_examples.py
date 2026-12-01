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
#
# ── 语言示例为什么全在 `basics/` 里 ──
#
# `examples/` 顶层只留**目录**，不留散落的 `.py`：每一份示例都属于某个话题，
# 而顶层散文件会让人以为「这就是全部」。`basics/` 里是四份基础示例（三份讲
# 语法与内建，一份讲多文件交付），其余目录是各库自己的示例。
CPYTHON_EXAMPLES = ('basics/basics.py', 'basics/wordcount.py')

# ── 多文件本地模块：`basics/multi_scripts.py` + `shop/` 四个模块 ──
#
# 演示「交付形态 + 本地 import」。它也是**语言示例**（不 import 任何 pylib），
# 所以与 `basics.py` 同一套判据：与 CPython 逐字节对拍、打包实跑。
#
# 为什么它与基础语法示例同目录而不是单开 `multi_scripts/`：它演示的是
# 「`import` 旁边的一个 `.py` 会被编进同一个产物」这条语言事实，与
# `basics.py` 讲循环属于同一层。单开一个目录会让它看起来像一个库的示例
# （像 `examples/fs/`、`examples/json/` 那样），而它不属于任何库。
MULTI_FILE_EXAMPLES = ('basics/multi_scripts.py',)

# `basics/builtins.py` 用了 AiPy 独有的内建（format_text / char_from_code），
# CPython 里没有，所以只能断言关键结果。
ONLY_AIPY = {
    'basics/builtins.py': [
        "int 解析失败: invalid literal for int() with base 10: 'not a number'",
        '除零: division by zero',
        '坐标 (10, 20)',
        '1 + 2 = 3',
        '自检通过: 5 / 5',
        '注意 round(2.5) = 2 （银行家舍入）',
    ],
}


def imported_modules(script):
    """一份脚本里所有 `import a.b` / `from a.b import ...` 的模块名。

    词法级粗读，不建 AST：这里要回答的只是「这个文件有没有被当模块用」，
    而 import 语句的形状足够固定。
    """
    names = []
    try:
        with open(script, encoding='utf-8', errors='replace') as handle:
            for line in handle:
                line = line.strip()
                if line.startswith('import '):
                    for part in line[len('import '):].split(','):
                        name = part.strip().split(' as ')[0].strip()
                        if name:
                            names.append(name)
                elif line.startswith('from ') and ' import ' in line:
                    name = line[len('from '):].split(' import ')[0].strip()
                    if name and name != '.':
                        names.append(name)
    except OSError:
        return names
    return names


def imported_paths(entries, examples_root):
    """哪些文件被别的文件 import 了（真实路径集合）。

    ── 为什么按「上级目录一路往上试」而不是按导入方自身目录 ──

    编译器解析 `import` 用的是**入口脚本所在目录**，不是导入方所在目录：
    `shop/receipt.py` 里的 `from shop.money import ...` 也按入口那一层的
    `shop/money.py` 找。所以导入名要从每个上级目录一路试到话题根目录，
    命中即算——`shop.money` 在 `basics/` 下命中，`model` 在
    `recyclerview/` 下命中。

    按「导入方自身目录」判断会漏掉 `shop.money`（它拼成 `shop/shop/money.py`），
    症状是 `shop/money.py` 被当成入口去打包、然后报错。
    """
    found = set()
    for rel in entries:
        script = os.path.join(examples_root, rel)
        base = os.path.dirname(script)
        for dotted in imported_modules(script):
            suffix = dotted.replace('.', os.sep) + '.py'
            probe = base
            while True:
                candidate = os.path.normpath(os.path.join(probe, suffix))
                if os.path.isfile(candidate):
                    found.add(candidate)
                    break
                parent = os.path.dirname(probe)
                if parent == probe or len(parent) < len(examples_root):
                    break
                probe = parent
    return found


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

    # ── 0. 目录形状 ──
    #
    # `examples/` 顶层只留**目录**，不留散落的 `.py`：每一份示例都归入某个
    # 话题目录。散文件在顶层会让人以为「这就是全部示例」，而实际上每个库
    # 都有自己的目录。
    stray = sorted(name for name in os.listdir(examples)
                   if name.endswith('.py'))
    if stray:
        failures.append('examples/ 顶层不该有散落的脚本（放进话题目录）：%s'
                        % ', '.join(stray))

    # 本脚本只负责**语言示例**目录（`basics/`）：
    # 它们不 import 任何 pylib，所以能与 CPython 对拍。库里那些示例目录由
    # 各自的 `tests/libs/check_<库>.py` 负责——混进这里会让「红了是语义偏了
    # 还是库坏了」分不清。
    #
    # 判据是「每份入口脚本都登记了」。被别的脚本 import 的文件是模块，不是
    # 入口（`shop/*` 就是模块，规则一样）。
    registered = set(CPYTHON_EXAMPLES) | set(ONLY_AIPY) | \
        set(MULTI_FILE_EXAMPLES)
    language_dirs = {rel.split('/')[0] for rel in registered}
    for topic in sorted(language_dirs):
        topic_dir = os.path.join(examples, topic)
        if not os.path.isdir(topic_dir):
            failures.append('缺少示例目录 examples/%s/' % topic)
            continue
        entries = []
        for base, _, files in os.walk(topic_dir):
            for entry in sorted(files):
                if entry.endswith('.py'):
                    rel = os.path.relpath(os.path.join(base, entry), examples)
                    entries.append(rel.replace('\\', '/'))
        imported = imported_paths(entries, examples)
        missing = [rel for rel in entries
                   if os.path.normpath(os.path.join(examples, rel))
                   not in imported and rel not in registered]
        if missing:
            # 新加一份示例却忘了登记判据时当场报出来。静默跳过等于「示例过时
            # 了没人知道」，而示例的受害者正是照着它写代码的新用户。
            failures.append('examples/%s/ 里有未登记判据的示例：%s'
                            % (topic, ', '.join(missing)))

    # ── 1. 与 CPython 逐字节比对 ──
    #
    # `basics/` 那四份里只有 `builtins.py` 走另一条判据，其余都
    # 不 import 任何 pylib。
    cpython_scripts = [os.path.join(examples, name)
                       for name in CPYTHON_EXAMPLES]
    cpython_scripts += [os.path.join(examples, rel)
                        for rel in MULTI_FILE_EXAMPLES]
    for script in cpython_scripts:
        rel = os.path.relpath(script, examples).replace('\\', '/')
        if not os.path.isfile(script):
            failures.append('缺少示例 %s' % rel)
            continue
        problems = compare_with_cpython(pcc, aipy_run, script, out_dir)
        if problems:
            failures.extend(problems)
        else:
            print('ok   %-17s 与 CPython 输出完全一致' % rel)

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
    bundle_targets = [os.path.join(examples, name) for name in CPYTHON_EXAMPLES]
    bundle_targets += [os.path.join(examples, rel) for rel in MULTI_FILE_EXAMPLES]
    bundle_targets += [os.path.join(examples, name) for name in ONLY_AIPY]
    for script in bundle_targets:
        rel = os.path.relpath(script, examples).replace('\\', '/')
        if not os.path.isfile(script):
            failures.append('缺少示例 %s' % rel)
            continue
        if rel in MULTI_FILE_EXAMPLES or rel in CPYTHON_EXAMPLES:
            expected = run_cpython(script)
        else:
            expected = run_vm(pcc, aipy_run, script, out_dir)
        problems = check_bundle_matches(pcc, script, out_dir, expected,
                                       build_dir, lib_dir)
        if problems:
            failures.extend(problems)
        else:
            print('ok   %-17s 打包成 exe 后输出一致'
                  % (os.path.splitext(rel)[0].replace('/', '_') + '.exe'))

    if failures:
        for line in failures:
            print(line, file=sys.stderr)
        return 1
    print()
    print('%d 份语言示例全部通过（CPython 对拍 + 打包实跑）。'
          % len(bundle_targets))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
