#!/usr/bin/env python3
"""每份示例的实际链接都是按需的：调什么就链什么，不多不少。

── 为什么单独一条，而不是塞进 aipy_examples ──

`aipy_examples` 只验**语言示例**（`examples/*.py`），而且判据是「输出与
CPython 一致」。这一条的判据完全不同：把 `examples/` 下**每一份**脚本的
扩展表与产物注册节逐条对齐。混进那边会让「红了是语义偏了还是按需坏了」
分不清。

── 为什么需要它 ──

「按实际调用的接口链接」是这个项目的核心承诺（设计理念第二条）。它退化时
症状很轻：功能全对、测试全绿，只有产物偏大。所以判据必须是**恰好**而不是
**包含**——断言「产物里有 greet」在整库链接时也成立。

── 裸名必须按链接器的方式解析 ──

脚本写 `open(...)` / `input()` 时，扩展表里记的是裸名 `open` / `input`；
链接器把它们解析成 `fs.open` / `fs.input` 再写进注册节。所以比对前要做同
一次映射，否则这条检查会对着**正确**的产物报 6 项失败——把测试写成噪音，
人就开始忽略它。

用法：check_example_linking.py <pcc.exe> <build 目录> <lib 目录>
"""

import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
# 这个文件在 tests/libs/ 下，所以仓库根在上两级。少退一级会让 EXAMPLES
# 指向 tests/examples——不存在，os.walk 一份也收不到，然后「全部通过」。
AIPY = os.path.normpath(os.path.join(HERE, '..', '..'))
EXAMPLES = os.path.join(AIPY, 'examples')

FAILURES = []


def check(label, ok, detail=''):
    if ok:
        print('  ✓ %s' % label)
    else:
        FAILURES.append('%s：%s' % (label, detail))
        print('  ✗ %s  %s' % (label, detail))
    return ok


def run(argv):
    return subprocess.run(argv, capture_output=True, text=True,
                          encoding='utf-8', errors='replace')


def bare_name_map(lib_dir):
    """从每个 .pylib 的 manifest 读出「裸名 → 模块.函数」。

    合并包（`system.pylib`）用 `modules` 表；单模块包用顶层 `bare_names`。
    两种都要认，因为 `open` 在 system 里、而第三方的裸名只会在自己的包里。
    """
    mapping = {}
    for base in (lib_dir, os.path.join(lib_dir, 'lib')):
        if not os.path.isdir(base):
            continue
        for name in sorted(os.listdir(base)):
            if not name.endswith('.pylib'):
                continue
            with zipfile.ZipFile(os.path.join(base, name)) as archive:
                manifest = json.loads(
                    archive.read('manifest.json').decode('utf-8'))
            entries = manifest.get('modules') or [{
                'module': manifest['module'],
                'bare_names': manifest.get('bare_names') or [],
            }]
            for entry in entries:
                for bare in entry.get('bare_names') or []:
                    mapping[bare] = '%s.%s' % (entry['module'], bare)
    return mapping


def whole_archive_functions(lib_dir):
    """整库链接的库：`{模块: {函数, ...}}`。

    ── 为什么这条判据必须先问 manifest ──

    「调什么链什么」在按函数抽取的库上是对的：`/INCLUDE` 点名一个符号，
    只有一个 `.obj` 被抽出来。而整库链接（`/WHOLEARCHIVE`）按**库文件**
    生效——脚本调 `archive7z.version` 一个函数，产物里也会出现全部六个。

    那不是退化，是「格式 handler 靠全局对象注册，那些对象没人引用」的
    唯一解法（见 `pack_pylib.py` 的 `--whole-archive`）。所以判据要按库的
    声明分两种：这里的模块，期望集合是它的**全部**函数。

    不这样分时的症状是这条测试对**正确**的产物报失败，然后人去把判据改成
    「包含」——而那会让整库链接之外的每个库都失去保护。
    """
    out = {}
    for base in (lib_dir, os.path.join(lib_dir, 'lib')):
        if not os.path.isdir(base):
            continue
        for name in sorted(os.listdir(base)):
            if not name.endswith('.pylib'):
                continue
            with zipfile.ZipFile(os.path.join(base, name)) as archive:
                manifest = json.loads(
                    archive.read('manifest.json').decode('utf-8'))
            if not manifest.get('wholeArchive'):
                continue
            entries = manifest.get('modules') or [{
                'module': manifest['module'],
                'functions': manifest.get('functions') or [],
            }]
            for entry in entries:
                module = entry['module']
                out[module] = set('%s.%s' % (module, function)
                                  for function in entry.get('functions') or [])
    return out


def extensions_of(pcc, script, scratch):
    """字节码里的扩展表：编译器记下的「真的调用到的模块.函数」。"""
    bc = os.path.join(scratch, 'probe.bc')
    done = run([pcc, script, bc])
    if done.returncode != 0:
        return None, done.stderr.strip()
    info = run([pcc, '--info', bc])
    if info.returncode != 0:
        return None, info.stderr.strip()
    return json.loads(info.stdout)['extensions'], None


def linked_of(pcc, exe):
    """产物注册节：链接器实际合并出来的。"""
    info = run([pcc, '--linked-info', exe])
    if info.returncode != 0:
        return None
    payload = json.loads('{' + info.stdout + '}')
    return sorted('%s.%s' % (entry[0], entry[1])
                  for entry in payload['functions'])


def _import_names(script):
    """一份脚本里所有 `import a.b` / `from a.b import ...` 的模块名。

    只做词法级的粗读，不建 AST：这份测试要判断的是「这个文件有没有被
    别人当模块用」，而 import 语句的形状足够固定。误判的代价只是多跳一个
    文件或漏跳一个，而漏跳会让那条用例变成噪音——所以这里认两种写法。
    """
    names = []
    try:
        with io.open(script, 'r', encoding='utf-8', errors='replace') as handle:
            for line in handle:
                stripped = line.strip()
                if stripped.startswith('import '):
                    for part in stripped[len('import '):].split(','):
                        name = part.strip().split(' as ')[0].strip()
                        if name:
                            names.append(name)
                elif stripped.startswith('from ') and ' import ' in stripped:
                    name = stripped[len('from '):].split(' import ')[0].strip()
                    if name and name != '.':
                        names.append(name)
    except OSError:
        return names
    return names


def _module_name_of(script, examples_root):
    """一个文件如果被 import，脚本里会写成的点分名。

    `examples/shop/money.py` → `shop.money`；`examples/money.py` → `money`。
    与编译器侧的规则同一条：点分名直接对应目录层级。
    """
    rel = os.path.relpath(script, examples_root).replace('\\', '/')
    if rel.endswith('.py'):
        rel = rel[:-3]
    return rel.replace('/', '.')


def main(argv):
    if len(argv) < 4:
        print('用法: check_example_linking.py <pcc.exe> <build> <libdir>',
              file=sys.stderr)
        return 2
    pcc = os.path.abspath(argv[1])
    build_dir = os.path.abspath(argv[2])
    lib_dir = os.path.abspath(argv[3])
    if not os.path.isfile(pcc):
        print('找不到 %s' % pcc, file=sys.stderr)
        return 2

    bares = bare_name_map(lib_dir)
    print('裸名解析表：%s'
          % ', '.join('%s → %s' % item for item in sorted(bares.items())))
    # 整库链接的库：它们的期望集合是 manifest 里的**全部**函数，不是脚本
    # 实际调到的那几个。理由见 `whole_archive_functions`。
    whole = whole_archive_functions(lib_dir)
    if whole:
        print('整库链接的库：%s'
              % ', '.join('%s（%d 个函数）' % (module, len(functions))
                          for module, functions in sorted(whole.items())))
    print()

    scratch = tempfile.mkdtemp(prefix='aipy_link_check_')
    try:
        if not os.path.isdir(EXAMPLES):
            print('找不到 %s' % EXAMPLES, file=sys.stderr)
            return 2
        scripts = []
        for base, _, files in os.walk(EXAMPLES):
            for name in sorted(files):
                if name.endswith('.py'):
                    scripts.append(os.path.join(base, name))
        scripts.sort()
        # 一份都没扫到就是路径算错了，不是「全部通过」。空集合上的全称命题
        # 恒真，这条测试会绿得毫无意义——比红更难发现。
        if not scripts:
            print('%s 下一份示例都没有：路径算错了' % EXAMPLES, file=sys.stderr)
            return 2

        # ── 参与 import 的模块文件不是「示例入口」 ──
        #
        # ── 判据必须与编译器一致：import 名相对**入口脚本所在目录** ──
        #
        # 编译器按入口那一层解析点分名（`shop/receipt.py` 里的
        # `from shop.money import ...` 也去入口层的 `shop/money.py` 找），
        # 所以这里对每个可能的名字，从本文件所在目录一路往上试到示例根。
        # 只按「导入方自身目录」判断会漏掉 `shop.money`，症状是
        # `shop/money.py` 被当成入口去打包、然后报错。
        imported_paths = set()
        for script in scripts:
            base = os.path.dirname(script)
            for dotted in _import_names(script):
                suffix = dotted.replace('.', os.sep) + '.py'
                probe = base
                while True:
                    candidate = os.path.normpath(os.path.join(probe, suffix))
                    if os.path.isfile(candidate):
                        imported_paths.add(candidate)
                        break
                    parent = os.path.dirname(probe)
                    if parent == probe or len(parent) < len(EXAMPLES):
                        break
                    probe = parent
        scripts = [s for s in scripts
                   if os.path.normpath(s) not in imported_paths]
        if imported_paths:
            print('（跳过 %d 份被 import 的模块文件：%s）'
                  % (len(imported_paths),
                     ', '.join(sorted(os.path.relpath(m, EXAMPLES)
                                      .replace('\\', '/')
                                      for m in imported_paths))))

        print('── %d 份示例：调用的 == 链入的 ──' % len(scripts))

        linked_any = False
        for script in scripts:
            rel = os.path.relpath(script, EXAMPLES).replace('\\', '/')
            expected, error = extensions_of(pcc, script, scratch)
            if expected is None:
                check('%s 编译' % rel, False, error)
                continue
            # 与链接器做同一次裸名解析。
            expected = sorted(bares.get(item, item) for item in expected)
            # 整库链接的库：期望集合换成它的全部函数。脚本调了其中任何一个，
            # 整库就进产物——这是那条链接方式本身的语义。
            for module, functions in whole.items():
                if any(item.startswith(module + '.') for item in expected):
                    expected = sorted(set(expected) | functions)
            linked_any = linked_any or bool(expected)

            exe = os.path.join(scratch, os.path.basename(script) + '.exe')
            built = run([pcc, '--exe', script, exe,
                         '--build-dir', build_dir, '--lib-dir', lib_dir])
            if built.returncode != 0:
                check('%s 打包' % rel, False,
                      built.stderr.strip() or built.stdout.strip())
                continue

            actual = linked_of(pcc, exe)
            if actual is None:
                check('%s 读注册节' % rel, False, '--linked-info 失败')
                continue
            check('%s（%d 个，%d bytes）'
                  % (rel, len(actual), os.path.getsize(exe)),
                  actual == expected,
                  '调用了 %r，产物里是 %r' % (expected, actual))
        # 一份用到扩展的都没有，说明裸名表或扩展表两头都空了——那种情况下
        # 「调什么链什么」从未被真正检验过。
        if not linked_any:
            check('至少一份示例用到扩展', False,
                  '全部为空，比对没有约束力')
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    print()
    if FAILURES:
        print('%d 项失败：' % len(FAILURES), file=sys.stderr)
        for item in FAILURES:
            print('  - ' + item, file=sys.stderr)
        return 1
    print('全部示例都按实际调用的接口链接：调什么链什么，不多不少。')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
