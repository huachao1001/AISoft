#!/usr/bin/env python3
"""`tests/libs/check_*.py` 共用的工具：打包、运行、读注册节、跑示例。

── 为什么共用 ──

每个库的测试都要做同样三件事：把脚本打成 exe、跑它、读产物里的 `.aipyfn`
节。这三步抄九遍之后，「按需链接」的判据就会在九个地方各写一种，而它恰好
是本项目最容易被写松的一条——退化成「整库链接」时功能测试全绿，只有读
注册节才看得出来。

所以只共用**动作**（怎么打包、怎么读节），不共用**判据**：每个库自己的
`check_*.py` 决定点哪个函数、期望产物里出现什么。

── 目录约定 ──

    examples/<模块>/            库的示例（`os.path` 这种点分名就是目录名）
    tests/libs/check_<库>.py    这个库的测试
    tests/libs/check_examples.py 把 examples/<模块>/ 全部打包并实跑

示例与测试都按「模块名」分目录，而不是按 `src/libs/` 下的目录名（`os_path`
与 `os.path` 两种写法都存在，混用必然出现一处找不到）。规则只有一条：
**目录名就是脚本里写的模块名**。

用法（每个 check_*.py 的 main）：

    sys.path.insert(0, HERE)
    import libtest
"""

import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
AIPY = os.path.normpath(os.path.join(HERE, '..', '..'))
EXAMPLES = os.path.join(AIPY, 'examples')

FAILURES = []


def check(label, ok, detail=''):
    """记一条断言。失败只记不抛，让一次跑完所有用例。"""
    if ok:
        print('  ✓ %s' % label)
    else:
        FAILURES.append('%s：%s' % (label, detail))
        print('  ✗ %s  %s' % (label, detail))
    return ok


def report(summary):
    """收尾：有失败就逐条列出来并返回 1。"""
    print()
    if FAILURES:
        print('%d 项失败：' % len(FAILURES), file=sys.stderr)
        for item in FAILURES:
            print('  - ' + item, file=sys.stderr)
        return 1
    print(summary)
    return 0


def parse_args(argv, script):
    """统一取三个位置参数：pcc、构建目录、.pylib 目录。

    多余的参数不在这里解释：它们只有特定库的测试用（`os.dll` 要内核目录、
    `os.shellmenu` 要组件探针目录），由各自的脚本按 `argv[4:]` 自行取用。
    """
    if len(argv) < 4:
        print('用法: %s <pcc.exe> <build 目录> <lib 目录>' % script,
              file=sys.stderr)
        return None
    pcc = os.path.abspath(argv[1])
    build_dir = os.path.abspath(argv[2])
    lib_dir = os.path.abspath(argv[3])
    if not os.path.isfile(pcc):
        print('找不到 %s' % pcc, file=sys.stderr)
        return None
    return pcc, build_dir, lib_dir


def build_exe(pcc, script, output, build_dir, lib_dir):
    """把脚本打成 exe。返回 CompletedProcess。"""
    command = [pcc, '--exe', script, output, '--build-dir', build_dir]
    if lib_dir:
        command += ['--lib-dir', lib_dir]
    return subprocess.run(command, capture_output=True, text=True,
                          encoding='utf-8', errors='replace')


def linked_functions(pcc, exe):
    """读产物 `.aipyfn` 节里真实的扩展函数清单，返回 [(模块, 函数)]。

    不用打包器打印的 `linked functions:` 摘要：那是打包器**自己说**它点了
    哪些名，不是链接器实际收下的。两者分叉时（比如误注入全点名）摘要照旧
    只列脚本用到的，测试会信了被告而不是证据。
    """
    completed = subprocess.run([pcc, '--linked-info', exe],
                               capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('读不到 %s 的注册节：%s'
                         % (os.path.basename(exe), completed.stderr.strip()))
    payload = json.loads('{' + completed.stdout + '}')
    return [(entry[0], entry[1]) for entry in payload['functions']]


def resources_of(pcc, exe):
    """读产物里真实的资源清单，返回 {名字: 字节数}。

    与 `linked_functions` 同一条理由：判据必须是**产物里真的有什么**，
    而不是打包器打印的那行摘要。资源没进去时的症状是「运行时说找不到
    main」，而这一条能直接区分「没收集到」与「收集到了但名字不对」。
    """
    completed = subprocess.run([pcc, '--resources', exe],
                               capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('读不到 %s 的资源：%s'
                         % (os.path.basename(exe), completed.stderr.strip()))
    found = {}
    for line in completed.stdout.splitlines():
        words = line.split()
        if len(words) == 2 and words[1].isdigit():
            found[words[0]] = int(words[1])
    return found


def resource_head(pcc, exe, name, count):
    """取产物里某份资源的前 count 个字节。

    与 `resources_of` 的分工：那个回答「有没有、多大」，这个回答「里面是
    什么格式」——布局编译成二进制之后，这两件事不再是一回事（XML 原文与
    编译后的布局大小相近、名字相同）。
    """
    completed = subprocess.run([pcc, '--resources', exe, '--head',
                                str(count)],
                               capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('读不到 %s 的资源内容：%s'
                         % (os.path.basename(exe), completed.stderr.strip()))
    for line in completed.stdout.splitlines():
        prefix = name + ' '
        if line.startswith(prefix):
            # 不可打印字节被打成点，所以这里只适合与 ASCII magic 比。
            return line[len(prefix):].encode('ascii', 'replace')
    return b''


def resource_bytes(pcc, exe, name):
    """取产物里某份资源的完整内容。

    与 `resource_head` 的分工：那个回答「前几个字节是什么」（判格式用），
    这个给完整字节——损坏产物的用例需要一份**真的**编译产物当作材料。
    """
    completed = subprocess.run([pcc, '--resources', exe, '--dump', name],
                               capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    if completed.returncode != 0:
        raise SystemExit('读不到 %s 的资源内容：%s'
                         % (os.path.basename(exe), completed.stderr.strip()))
    # `--dump` 打一行 "name <size>" 再打 base64，避免把二进制混进文本管道。
    lines = completed.stdout.splitlines()
    if not lines or not lines[0].startswith(name + ' '):
        return None
    body = ''.join(lines[1:])
    import base64
    return base64.b64decode(body)


def _child_env():
    env = os.environ.copy()
    # 测试窗口默认离屏：不弹到用户桌面、不抢焦点，也不占任务栏。
    env.setdefault("AIPY_UI_OFFSCREEN", "1")
    return env


def run_exe(exe, args=None, stdin_data='', cwd=None, timeout=60):
    """跑一个产物。返回 (rc, stdout, stderr)。

    stdin 默认给空串而不是继承：示例里可能调 `input()`，不给管道它会去读
    测试进程自己的控制台——自动化里那就是永久挂住。
    """
    try:
        completed = subprocess.run(
            [exe] + list(args or []), input=stdin_data, capture_output=True,
            text=True, encoding='utf-8', errors='replace', timeout=timeout,
            cwd=cwd or os.path.dirname(exe), env=_child_env())
    except subprocess.TimeoutExpired:
        return -1, '', '超时（可能的死锁）'
    return completed.returncode, completed.stdout, completed.stderr


def run_briefly(exe, seconds, args=None, stdin_data='', cwd=None):
    """启动一个产物，等 `seconds` 秒；还在跑就杀掉。

    返回 (still_running, returncode, stdout, stderr)。

    ── 为什么需要它，而不是给 run_exe 传个短 timeout ──

    `run_exe` 把超时当**失败**（那是死锁的信号）。这个函数把「还在跑」当
    期望结果：一个窗口程序在用户关掉它之前就该一直跑着。两者判据相反，
    混用会让「程序卡死」与「程序正常等用户操作」看起来一样。

    ── 这条判据是为一个真实 bug 而存在的 ──

    曾经 `examples/ui/` 的两份示例都写了 `win.after(2000, ...)` 自己关窗，
    理由是「自动化测试没法让它退出」。那等于为了测试方便改了示例的行为：
    人手双击看到的是窗口闪一下就没了，而示例本该演示「窗口一直开着」。

    正确的做法是反过来——示例保持真实行为，测试来验证「它还开着」。
    """
    process = subprocess.Popen(
        [exe] + list(args or []), stdin=subprocess.PIPE,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, encoding='utf-8', errors='replace',
        cwd=cwd or os.path.dirname(exe), env=_child_env())
    try:
        out, err = process.communicate(input=stdin_data, timeout=seconds)
        return False, process.returncode, out, err
    except subprocess.TimeoutExpired:
        # 还在跑：这正是图形程序正常的样子。杀掉再收一次管道，
        # 否则子进程会成为孤儿，测完还挂在任务管理器里。
        process.kill()
        out, err = process.communicate()
        return True, None, out, err


def write_script(folder, name, text):
    path = os.path.join(folder, name + '.py')
    with open(path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write(text)
    return path


def _imported_modules(script):
    """一份脚本里所有 `import a.b` / `from a.b import ...` 的模块名。

    词法级粗读，不建 AST：这要回答的只是「这个文件有没有被别人当模块用」，
    而 import 语句的形状足够固定。误判的代价只是多跳或漏跳一个文件。
    """
    names = []
    try:
        with open(script, 'r', encoding='utf-8', errors='replace') as handle:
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


def check_case(pcc, folder, label, name, text, expected, build_dir, lib_dir,
               args=None, stdin_data='', cwd=None, timeout=60):
    """打包一份脚本、实跑、逐行比对完整输出。返回产物路径（失败为 None）。"""
    script = write_script(folder, name, text)
    exe = os.path.join(folder, name + '.exe')
    built = build_exe(pcc, script, exe, build_dir, lib_dir)
    if built.returncode != 0:
        check(label, False, '打包失败：%s'
              % (built.stderr.strip() or built.stdout.strip()))
        return None
    code, out, err = run_exe(exe, args=args, stdin_data=stdin_data, cwd=cwd,
                             timeout=timeout)
    if code != 0 or out != expected:
        check(label, False, 'rc=%d\n    期望 %r\n    实际 %r\n    错误 %r'
              % (code, expected, out, err.strip()))
        return None
    check('%s（%d 行输出）' % (label, len(expected.splitlines())), True)
    return exe


def check_linked(pcc, label, exe, expected):
    """产物里实际链进来的扩展函数必须**恰好**是 expected。

    比集合而不是列表：注册节里函数的排列顺序由节的合并顺序决定（链接器
    的行为），它不是契约。曾经按列表比，`time` 的五个函数每次都因为顺序
    不同报失败，而产物完全正确——那种红是噪音，会训练人忽略这个测试。
    """
    linked = linked_functions(pcc, exe)
    return check('%s：产物里只有 %s' % (
        label, ', '.join('%s.%s' % entry for entry in expected)),
        set(linked) == set(expected), str(linked))


def check_module_available(pcc, module, lib_dir):
    """库里真的能拿到 `module`，并返回装它的归档路径（拿不到返回 None）。

    ── 为什么不能找 `<module>.pylib` ──

    九个系统模块合在 `system.pylib` 里，构建目录里**没有** `os.tray.pylib`
    这个文件。找文件名的写法在合并之后必然失败，而它想表达的其实是
    「这个模块有没有被打包出来」。

    判据因此改成问包自己：`--pylib-info` 读模块表（`<module>.pylib` 优先，
    没有就问 `system.pylib`）。这条路径与链接器用的是同一条，所以它通过
    就意味着打包器真能用。
    """
    candidates = [os.path.join(lib_dir, module + '.pylib'),
                  os.path.join(lib_dir, 'system.pylib')]
    for archive in candidates:
        if not os.path.isfile(archive):
            continue
        completed = subprocess.run([pcc, '--pylib-info', archive],
                                   capture_output=True, text=True,
                                   encoding='utf-8', errors='replace')
        if completed.returncode != 0:
            continue
        # 模块表每一行形如 `os.tray        7 functions, subsystem: gui`；
        # 单模块包则是 `module: os.tray`。两种都认。
        for line in completed.stdout.splitlines():
            words = line.split()
            if not words:
                continue
            if words[0] == 'module:' and len(words) > 1:
                if words[1] == module:
                    check('%s 可用（在 %s 里）'
                          % (module, os.path.basename(archive)), True)
                    return archive
            elif words[0] == module and 'functions' in line:
                check('%s 可用（在 %s 里）'
                      % (module, os.path.basename(archive)), True)
                return archive
    check('%s 可用' % module, False,
          '找不到提供 %s 的 .pylib：%r' % (module, candidates))
    return None


def check_examples(pcc, module, out_dir, build_dir, lib_dir, expectations,
                   stdin_data='', args=None, run_it=True, timeout=60,
                   stays_open=False):
    """把 `examples/<module>/` 下每份示例打包并实跑，断言关键输出。

    `module` 是脚本里写的模块名（`os.path`），也就是目录名——不传
    `src/libs/` 下的目录名（`os_path`），那两种写法混用必然有一处找不到。

    `expectations` 是 `{文件名: [必须出现的行]}`，而且**目录里每个 .py 都
    必须登记**：新加一份示例却忘了写期望值时，这里当场报出来，而不是静默
    跳过——跳过就等于「示例过时了没人知道」，而示例的受害者正是照着它写
    代码的新用户。

    `run_it=False` 只验打包成功（那种连消息循环都不该进的东西）。

    `stays_open=True` 是图形程序正确的判据：跑一会儿**仍然在运行**才算通过。
    这类程序在用户关窗之前就该一直开着，所以「它自己退出了」是 bug 而不是
    通过——曾经为了测试方便给示例加 `win.after(2000, close)`，结果人手
    双击看到窗口闪一下就消失。判据反过来了：先等 `timeout_seconds` 秒，
    还在跑就是对的。

    为什么普通示例仍然用「跑完比对输出」：命令行程序本来就该退出，而
    「没退出」在那里是死锁的信号。两类程序的期望恰好相反，所以是两个参数
    而不是一个。
    """
    source_dir = os.path.join(EXAMPLES, module)
    if not os.path.isdir(source_dir):
        check('examples/%s/ 存在' % module, False, source_dir)
        return
    os.makedirs(out_dir, exist_ok=True)
    # 递归：`examples/ui/recyclerview/` 这类把一组示例收进子目录的布局也要被
    # 扫到。不递归时它们既不会被打包、也不会被登记检查，而「静默跳过」看起来
    # 和通过一样。
    scripts = []
    for base, _, files in os.walk(source_dir):
        for entry in sorted(files):
            if not entry.endswith('.py'):
                continue
            rel = os.path.relpath(os.path.join(base, entry), source_dir)
            scripts.append(rel.replace('\\', '/'))
    scripts.sort()
    # 被别的示例 `import` 的文件是**模块**，不是示例入口。
    #
    # ── 判据必须与编译器一致：import 名相对**入口脚本所在目录** ──
    #
    # 编译器按入口那一层解析点分名（`shop/receipt.py` 里的
    # `from shop.money import ...` 也去入口层的 `shop/money.py` 找），所以
    # 这里对每个可能的名字，从本文件所在目录一路往上试到示例根目录。
    # 只按「导入方自身目录」判断会漏掉 `shop.money`（它拼成
    # `shop/shop/money.py`），症状是 `shop/money.py` 被当成入口去打包。
    #
    # 三种写法都要认：从示例根看（`shop.money`）、从 topic 根看
    # （`recyclerview.model`）、同目录直接写（`model`）。
    imported_paths = set()
    source_root = os.path.normpath(source_dir)
    for name in scripts:
        script = os.path.normpath(os.path.join(source_dir, name))
        base = os.path.dirname(script)
        for dotted in _imported_modules(script):
            suffix = dotted.replace('.', os.sep) + '.py'
            probe = base
            while True:
                candidate = os.path.normpath(os.path.join(probe, suffix))
                if os.path.isfile(candidate):
                    imported_paths.add(candidate)
                    break
                parent = os.path.dirname(probe)
                if parent == probe or len(parent) < len(source_root):
                    break
                probe = parent
    entry_scripts = []
    for name in scripts:
        script = os.path.normpath(os.path.join(source_dir, name))
        if script in imported_paths:
            continue
        entry_scripts.append(name)
    skipped = [name for name in scripts if name not in entry_scripts]
    if skipped:
        print('    （跳过 %d 份被 import 的模块文件：%s）'
              % (len(skipped), ', '.join(skipped)))
    unregistered = [name for name in entry_scripts if name not in expectations]
    if unregistered:
        check('examples/%s/ 的示例都登记了期望输出' % module, False,
              '未登记：%s' % ', '.join(unregistered))

    for name in entry_scripts:
        script = os.path.join(source_dir, name)
        # 产物保留相对子目录（`recyclerview/list_view` →
        # `recyclerview/list_view.exe`）：摊平会让不同子目录里的同名脚本
        # 互相覆盖。
        stem = os.path.splitext(name)[0].replace('/', os.sep)
        exe = os.path.join(out_dir, stem + '.exe')
        os.makedirs(os.path.dirname(exe), exist_ok=True)
        built = build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('%s/%s.exe 打包' % (module, stem), False,
                  built.stderr.strip() or built.stdout.strip())
            continue
        if not run_it:
            check('%s/%s.exe 打包成功（不实跑）' % (module, stem), True)
            continue

        if stays_open:
            # 观察窗口：够长到能确定「它没有自己退出」，又短到不拖慢测试。
            still_open, code, out, err = run_briefly(
                exe, max(1.5, timeout if timeout < 5 else 2.0),
                args=args, stdin_data=stdin_data)
            if not still_open:
                check('%s/%s.exe 关窗前不退出' % (module, stem), False,
                      'rc=%r（它自己退出了，界面会闪一下就没了）\n'
                      '    stdout %r\n    错误 %r'
                      % (code, out, err.strip()))
                continue
            missing = [line for line in expectations[name] if line not in out]
            check('%s/%s.exe 关窗前不退出，%d 条关键输出'
                  % (module, stem, len(expectations[name])),
                  not missing, '未找到 %r\n    实际 %r' % (missing, out))
            continue

        code, out, err = run_exe(exe, args=args, stdin_data=stdin_data,
                                 timeout=timeout)
        if code != 0:
            check('%s/%s.exe 执行' % (module, stem), False, err.strip())
            continue
        missing = [line for line in expectations[name] if line not in out]
        check('%s/%s.exe %d 条关键输出' % (module, stem,
                                          len(expectations[name])),
              not missing, '未找到 %r' % missing)
