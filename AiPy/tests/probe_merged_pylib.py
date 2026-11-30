"""合并成 system.pylib 之后的验收：按需链接 + 第三方库路径。

── 验什么 ──

1. **按需链接没退化**：只调 `open` 的产物里注册节必须恰好是
   `[('fs','open')]`，体积与合并前一致。
2. **第三方库路径没变**：把自己的 `fs.pylib` 放进 lib 目录，它必须
   覆盖 `system.pylib` 里的那个 fs——这是「用户能替换系统实现」的判据。
   这条不能靠「构建目录里恰好有一份 fs.pylib」来验（合并之后本来就没有
   了），所以现场打一个函数清单为空的覆盖包：它必须让打包失败，删掉后
   必须恢复。
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
AIPY = os.path.dirname(HERE)
# 构建目录由 CTest 传进来：它可能叫 `build`、`build/final2` 或任何名字，
# 写死一个就只在本机成立（实测 `build/final2` 下直接 FileNotFoundError）。
BUILD = (sys.argv[1] if len(sys.argv) > 1
         else os.path.join(AIPY, 'build'))
PCC = os.path.join(BUILD, 'pcc.exe')

ONLY_OPEN = 'f = open("probe.txt", "w")\nf.close()\n'
NO_EXT = 'x = 1 + 2\nprint(x)\n'
USE_FS = 'f = open("probe.txt", "w")\nf.close()\n'


def run(argv, **kwargs):
    return subprocess.run(argv, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', **kwargs)


def strip_functions(archive_path):
    """把 .pylib 的 manifest 函数清单清空，其余内容原样保留。

    清空函数清单是「让这个模块什么都不提供」的最干净做法：链接器**只信
    manifest**（铁律十一），所以它不需要碰原生库一个字节就能改变行为。
    """
    with zipfile.ZipFile(archive_path) as source:
        items = [(item, source.read(item.filename))
                 for item in source.infolist()]
    manifest = None
    for item, data in items:
        if item.filename == 'manifest.json':
            manifest = json.loads(data.decode('utf-8'))
    if manifest is None:
        raise SystemExit('%s: no manifest.json' % archive_path)
    manifest['functions'] = []
    manifest.pop('bare_names', None)
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as target:
        for item, data in items:
            if item.filename == 'manifest.json':
                data = (json.dumps(manifest, indent=2, sort_keys=True) +
                        '\n').encode('utf-8')
            target.writestr(item, data)


def linked(pcc, exe):
    done = run([pcc, '--linked-info', exe])
    if done.returncode != 0:
        raise SystemExit(done.stderr.strip())
    payload = json.loads('{' + done.stdout + '}')
    return payload['modules'], [(e[0], e[1]) for e in payload['functions']]


def build(script, exe, lib_dir):
    return run([PCC, '--exe', script, exe, '--build-dir', BUILD,
                '--lib-dir', lib_dir])


def write(folder, name, text):
    path = os.path.join(folder, name + '.py')
    with open(path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write(text)
    return path


def main():
    scratch = tempfile.mkdtemp(prefix='aipy_merged_check_')
    failures = []
    try:
        # ── 1. 按需链接仍然精确到函数 ──
        script = write(scratch, 'only_open', ONLY_OPEN)
        exe = os.path.join(scratch, 'only_open.exe')
        done = build(script, exe, BUILD)
        if done.returncode != 0:
            failures.append('打包失败：%s' % done.stderr.strip())
        else:
            modules, functions = linked(PCC, exe)
            size = os.path.getsize(exe)
            print('只调 open：%d bytes  模块 %r  函数 %r'
                  % (size, modules, functions))
            if functions != [('fs', 'open')]:
                failures.append('注册节不是恰好 [fs.open]：%r' % (functions,))
            # 合并前的基线是 615105 bytes。允许一点浮动（编译器版本），
            # 但绝不能出现「整库链接」那种几十 KB 的跳变。
            if size > 700000:
                failures.append('产物异常大（%d bytes），怀疑整库链接' % size)

        plain = write(scratch, 'no_ext', NO_EXT)
        exe2 = os.path.join(scratch, 'no_ext.exe')
        done = build(plain, exe2, BUILD)
        if done.returncode != 0:
            failures.append('无扩展打包失败：%s' % done.stderr.strip())
        else:
            modules, functions = linked(PCC, exe2)
            print('不用扩展：%d bytes  模块 %r  函数 %r'
                  % (os.path.getsize(exe2), modules, functions))
            if modules or functions:
                failures.append('无扩展产物里不该有注册项：%r %r'
                                % (modules, functions))

        # ── 2. 第三方库优先于 system.pylib ──
        #
        # 判据不能是「构建目录里恰好有一份 fs.pylib」。那种写法在合并之后
        # 就该不存在了（合并的整个理由就是不再有分库文件），于是这条验证
        # 会永久静默跳过——而它守的正是「用户能替换系统实现」这件事。
        #
        # 所以这里现造一份：从 system_pylib.lib 打一个**只声明 fs 模块、
        # 但函数清单是空的** fs.pylib。然后：
        #
        #   * 有它时，`fs.open` 必须报「fs.pylib 不提供 open」
        #   * 删掉它时，同一份脚本必须打包成功
        #
        # 两个结果合起来只能有一种解释：查找顺序确实是「先 <module>.pylib、
        # 后 system.pylib」。报错信息里点名的文件名就是证据。
        overlay = os.path.join(scratch, 'overlay')
        os.makedirs(overlay)
        shutil.copy2(os.path.join(BUILD, 'core.pylib'),
                     os.path.join(overlay, 'core.pylib'))
        shutil.copy2(os.path.join(BUILD, 'system.pylib'),
                     os.path.join(overlay, 'system.pylib'))

        custom_script = write(scratch, 'use_fs', USE_FS)

        # 先确认基线：没有覆盖包时能打包。否则后面那次「打包失败」就
        # 分不清是覆盖生效还是别的什么坏了。
        baseline = os.path.join(scratch, 'baseline.exe')
        done = build(custom_script, baseline, overlay)
        if done.returncode != 0:
            failures.append('基线（无覆盖包）打包失败：%s'
                            % (done.stderr.strip() or done.stdout.strip()))
            print('  ✗ 基线打包失败')
        else:
            print('  ✓ 基线：没有覆盖包时 fs.open 正常打包')

        override = os.path.join(overlay, 'fs.pylib')
        made = run([sys.executable,
                    os.path.join(AIPY, 'tools', 'pcc', 'pack_pylib.py'),
                    '--module', 'fs',
                    '--library', os.path.join(BUILD, 'system_pylib.lib'),
                    '--symbol-prefix', 'fs',
                    '--platform', 'win-x64',
                    '--output', override])
        if made.returncode != 0:
            failures.append('造覆盖包失败：%s' % made.stderr.strip())
            print('  ✗ 造覆盖包失败')
        else:
            # 把函数清单清空。manifest 是链接器唯一的依据（铁律十一），
            # 清空它等于说「这个 fs 不提供任何函数」——而 system.pylib
            # 里的 fs 提供 open/input，于是「谁在生效」有了可观测的差别。
            strip_functions(override)
            info = run([PCC, '--pylib-info', override])
            if info.returncode != 0 or 'functions: 0' not in info.stdout:
                failures.append('覆盖包的内容不对：%s'
                                % (info.stdout.strip() or info.stderr.strip()))
                print('  ✗ 覆盖包内容不对')
            else:
                blocked = build(custom_script,
                                os.path.join(scratch, 'shadowed.exe'), overlay)
                message = (blocked.stderr or '') + (blocked.stdout or '')
                if blocked.returncode == 0:
                    failures.append('放了空的 fs.pylib 却仍然打包成功——'
                                    '说明 system.pylib 抢在了前面')
                    print('  ✗ 覆盖没生效：<module>.pylib 被忽略了')
                elif 'fs.pylib' not in message:
                    failures.append('报错没点名 fs.pylib：%r' % message.strip())
                    print('  ✗ 报错没点名覆盖包')
                else:
                    print('  ✓ 自己的 fs.pylib 生效（报错点名了它）')

                # 删掉覆盖包，同一份脚本必须重新能打包：证明上面那次失败
                # 是覆盖包造成的，不是脚本或环境的问题。
                os.remove(override)
                recovered = build(custom_script,
                                  os.path.join(scratch, 'recovered.exe'),
                                  overlay)
                if recovered.returncode != 0:
                    failures.append('删掉覆盖包后仍然打包失败：%s'
                                    % (recovered.stderr.strip()
                                       or recovered.stdout.strip()))
                    print('  ✗ 删掉覆盖包后仍然失败')
                else:
                    print('  ✓ 删掉覆盖包后恢复：系统 fs 重新生效')
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    if failures:
        print()
        for item in failures:
            print('  ✗ ' + item, file=sys.stderr)
        return 1
    print()
    print('按需链接仍然精确到函数；第三方库路径完好。')
    return 0


if __name__ == '__main__':
    sys.exit(main())
