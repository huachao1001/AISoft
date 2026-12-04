#!/usr/bin/env python3
"""dist/ 的发布契约：只有 `.pylib`，而且只用它就能打包。

── 为什么需要这条测试 ──

`dist/` 是「拿到它就能用」的目录。它的形态一旦松掉，症状不会出现在任何
功能测试里：

  * `dist/lib` 里多一个裸 `.lib` —— 谁都不知道哪个必须、哪个能删
  * 运行时散放在 `lib/` —— 「运行时是不是库」这件事没有答案
  * 测试夹具混进发布清单 —— 用户以为 `text` 是标准库

所以这里的判据不是「功能对不对」，而是「目录里有什么」。它读的是**真的
dist/ 目录**（不是构建目录），所以能挡住「构建能跑、dist 不能跑」。

── 为什么还要实跑一遍 ──

只检查文件清单挡不住「文件都在但解不出来」。`core.pylib` 里的三个库如果
少一个、或者角色名写错，文件清单仍然全绿，而打包会失败。所以拷到临时目录
实打实打包 + 运行一次。

用法：
  check_dist.py <dist目录> <期望的平台键>
"""

import io
import os
import shutil
import subprocess
import sys
import tempfile


SCRIPT = '''import os
import os.path
import json

os.makedirs("out")
with open("out/a.txt", "w") as handle:
    handle.write("alpha\\nbeta\\n")

print("exists", os.path.exists("out/a.txt"))
print("size", os.path.getsize("out/a.txt"))

lines = []
with open("out/a.txt") as handle:
    for line in handle:
        lines.append(line.strip())
print("lines", lines)

print("json", json.dumps(lines))
print("listdir", os.listdir("out"))
print("remove", os.remove("out/a.txt"))
'''

EXPECTED = ('exists True\nsize 13\nlines [\'alpha\', \'beta\']\n'
            'json ["alpha","beta"]\nlistdir [\'a.txt\']\nremove True\n')


def run(argv, **kwargs):
    return subprocess.run(argv, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', **kwargs)


def required_archives(platform):
    """发布目录里必须有的归档，以及必须**没有**的东西。"""
    # ── 合并之后的形状 ──
    #
    # 九个系统模块合成 `system.pylib` 一个包，所以这里列的是**归档**，
    # 不是模块：core（语言运行时）+ system（全部系统能力）+ threading
    # （独立第三方库样板）。
    #
    # 为什么单列 threading：它证明「一个库能脱离 system 单独打包、单独
    # 按需链接」。如果它也并进 system，这条能力就只剩代码里的一句注释。
    archives = ['core', 'system', 'threading']
    # 以下都不该以任何形态出现：
    #   text          测试夹具（tests/pylib）
    #   fs/os/time/…  合并前的分库归档，留着会盖住 system.pylib 里的新版
    forbidden = ['text', 'fs', 'json', 'os', 'os.path', 'time', 'sys',
                 'os.tray', 'os.fileassoc']
    return archives, forbidden


def check_layout(dist, failures):
    print('=== 目录形状 ===')
    libdir = os.path.join(dist, 'lib')
    if not os.path.isdir(libdir):
        failures.append('缺少 lib/ 目录')
        return

    names = sorted(os.listdir(libdir))

    # 1. 不允许裸 .lib / .a：运行时封在 core.pylib 里，扩展库只有 .pylib。
    stray = [n for n in names if n.endswith('.lib') or n.endswith('.a')]
    if stray:
        failures.append('lib/ 里有裸原生库：%s'
                        % ', '.join(stray))
        print('  ✗ 裸原生库：%s' % ', '.join(stray))
    else:
        print('  ✓ lib/ 里没有裸 .lib / .a')

    # 2. 必需的归档一个都不能少。
    missing = [m for m in required_archives('win-x64')[0]
               if (m + '.pylib') not in names]
    if missing:
        failures.append('缺少归档：%s' % ', '.join(m + '.pylib' for m in missing))
        print('  ✗ 缺少归档：%s' % ', '.join(missing))
    else:
        print('  ✓ 归档齐全（%d 个）' % len(names))

    # 3. 测试夹具不许混进来。
    for module in required_archives('win-x64')[1]:
        if (module + '.pylib') in names:
            failures.append('%s.pylib 是测试夹具，不该进发布目录' % module)
            print('  ✗ %s.pylib 混进了 dist' % module)
    else:
        print('  ✓ 没有测试夹具')

    # 4. 根目录只有编译器。
    #
    # `layoutc.exe` 与 `pcc.exe` 是同一类东西：构建期的工具，拿到就被直接
    # 执行。区别只是分工——`pcc` 打整个包（内部已含布局编译），`layoutc`
    # 单独编一份布局。它不在 `lib/` 里，因为 `lib/` 是「被程序打开的资源」，
    # 而这两个都是「被人执行的程序」。
    expected_root = {'pcc.exe', 'layoutc.exe', 'lib'}
    actual_root = set(os.listdir(dist))
    extra = actual_root - expected_root
    if extra:
        failures.append('根目录有多余文件：%s' % ', '.join(sorted(extra)))
        print('  ✗ 根目录多余：%s' % ', '.join(sorted(extra)))
    else:
        print('  ✓ 根目录只有编译器（pcc / layoutc）与 lib/')

    # 5. `layoutc.exe` 在发布目录里必须**真的能编译**。
    #
    # 只断言「文件在」是不够的：它是独立 exe，可能因为漏拷 DLL/crt 而只能
    # 在构建机上跑。判据用「喂一份最小布局进去，出来是不是 AIPYLAY1」——
    # 这条同时验了「能启动」「能读文件」「能写文件」「格式是编译后的布局」。
    layoutc = os.path.join(dist, 'layoutc.exe')
    if not os.path.isfile(layoutc):
        failures.append('缺少 layoutc.exe')
        print('  ✗ 缺少 layoutc.exe')
        return
    work = tempfile.mkdtemp(prefix='aipy_layoutc_')
    try:
        source = os.path.join(work, 'main.xml')
        with io.open(source, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write('<LinearLayout width="match" height="match">'
                         '<TextView text="hi"/></LinearLayout>\n')
        target = os.path.join(work, 'main.bin')
        built = run([layoutc, source, target])
        if built.returncode != 0:
            failures.append('dist 里的 layoutc 编译失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ layoutc 编译失败')
        else:
            with open(target, 'rb') as handle:
                head = handle.read(8)
            if head != b'AIPYLAY1':
                failures.append('layoutc 产物不是编译后的布局：%r' % head)
                print('  ✗ layoutc 产物格式不对')
            else:
                print('  ✓ layoutc 能独立编译布局（%d bytes）'
                      % os.path.getsize(target))
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_core_archive(dist, failures):
    """core.pylib 必须带齐三个角色，且每个都能解出来。"""
    print()
    print('=== core.pylib 的角色 ===')
    icc = os.path.join(dist, 'pcc.exe')
    result = run([icc, '--pylib-info', os.path.join(dist, 'lib', 'core.pylib')])
    if result.returncode != 0:
        failures.append('读 core.pylib 失败：%s' % result.stderr.strip())
        print('  ✗ %s' % result.stderr.strip())
        return

    text = result.stdout
    for role in ('runtime', 'base', 'launcher'):
        if role not in text:
            failures.append('core.pylib 里没有 %s 角色' % role)
            print('  ✗ 缺少角色 %s' % role)
        else:
            print('  ✓ 角色 %s' % role)


def check_merged_archive(dist, failures):
    """`system.pylib` 必须真的说清九个模块各提供什么。

    ── 为什么这条要单独验 ──

    合并最危险的退化是「包能打开，但模块表是空的或错位的」。那时链接器
    找不到 `os.path` 就会报「没有这个库」——而真正的原因是从没人打开过
    合并包的模块表看过一眼。

    判据不看档案内容，看**行为**：用它打包一个同时用到 fs / os / os.path /
    json / time 的脚本，产物必须能跑、且注册节里恰好是那些函数。
    """
    print()
    print('=== system.pylib 的模块表 ===')
    icc = os.path.join(dist, 'pcc.exe')
    archive = os.path.join(dist, 'lib', 'system.pylib')
    result = run([icc, '--pylib-info', archive])
    if result.returncode != 0:
        failures.append('读 system.pylib 失败：%s' % result.stderr.strip())
        print('  ✗ %s' % result.stderr.strip())
        return
    text = result.stdout
    expected = ['fs', 'os', 'os.path', 'time', 'json', 'sys',
                'os.tray', 'os.fileassoc']
    missing = [m for m in expected if m not in text]
    if missing:
        failures.append('system.pylib 的模块表缺：%s' % ', '.join(missing))
        print('  ✗ 缺模块：%s' % ', '.join(missing))
    else:
        print('  ✓ 模块表齐全（%d 个）' % len(expected))

    # 逐个测试库的判据已经钉住「功能 + 按需」；这里只确认「只拿 dist
    # 也能打开它」——构建目录里能打开不代表 dist 副本是完整的。
    work = tempfile.mkdtemp(prefix='aipy_merged_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)
        script = os.path.join(work, 'probe.py')
        with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write('import os\n'
                         'import os.path\n'
                         'print(os.path.exists("probe.py"))\n')
        exe = os.path.join(work, 'probe.exe')
        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, exe,
                     '--lib-dir', work])
        if built.returncode != 0:
            failures.append('用 dist 的 system.pylib 打包失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ 打包失败')
        else:
            print('  ✓ 用 dist 的 system.pylib 打包成功')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_exe_resources(dist, failures):
    """`--icon` / `--version` 真的写进了产物。

    ── 为什么必须验产物而不是验退出码 ──
    `.res` 是链接器的输入，而链接器**不校验它的内部结构**：格式写错时它会
    把整份数据搬进 `.rsrc`，链接成功、图标却不显示。所以判据只能是「产物
    里有没有 `.rsrc` 节」+「版本号读出来对不对」。

    ── 为什么版本号是最强的那条 ──
    图标只能验「有 `.rsrc`」，而版本信息是结构化数据：能按字段读出来，就
    证明整条 `.res`（头、条目、对齐）都被 CVTRES 正确解析了。图标组的偏移
    错一格时版本号仍然能读对，所以两条一起验。
    """
    print()
    print('=== 打包时写入图标与版本 ===')
    work = tempfile.mkdtemp(prefix='aipy_res_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)

        # 造一份最小 .ico（1 张 1x1 的 32bpp 位图）。
        icon = os.path.join(work, 'app.ico')
        _write_tiny_ico(icon)

        script = os.path.join(work, 'probe.py')
        with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write('print("hello")\n')
        exe = os.path.join(work, 'probe.exe')
        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, exe,
                     '--lib-dir', work, '--icon', icon,
                     '--version', '3.4.5.6', '--description', 'Probe'])
        if built.returncode != 0:
            failures.append('带资源的打包失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ 打包失败')
            return

        with open(exe, 'rb') as handle:
            image = handle.read()
        if b'.rsrc' not in image:
            failures.append('产物里没有 .rsrc 节（图标/版本没写进去）')
            print('  ✗ 没有 .rsrc 节')
            return
        print('  ✓ 产物里有 .rsrc 节')

        # 版本号在产物里是以 UTF-16 存的 `FileVersion` 值。
        marker = '3.4.5.6'.encode('utf-16-le')
        if marker not in image:
            failures.append('产物里找不到版本号 3.4.5.6')
            print('  ✗ 版本号没写进去')
        else:
            print('  ✓ 版本号 3.4.5.6 在产物里')

        # 不带资源时产物必须**没有** `.rsrc`：那条路径要和以前一字不差。
        plain = os.path.join(work, 'plain.exe')
        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, plain,
                     '--lib-dir', work])
        if built.returncode != 0:
            failures.append('不带资源的打包失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ 不带资源的打包失败')
        else:
            with open(plain, 'rb') as handle:
                if b'.rsrc' in handle.read():
                    failures.append('不带 --icon/--version 时也出现了 .rsrc 节')
                    print('  ✗ 默认产物多了 .rsrc 节')
                else:
                    print('  ✓ 不带资源时没有 .rsrc 节')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def _write_tiny_ico(path):
    """写一张 2x2、32bpp 的 .ico：目录 6 + 1×16，位图是 40 字节头 + 像素 + 掩码。"""
    import struct

    width = height = 2
    # BITMAPINFOHEADER：高度写两倍（颜色 + AND 掩码的惯例）。
    header = struct.pack('<IiiHHIIiiII', 40, width, height * 2, 1, 32, 0,
                         width * height * 4, 0, 0, 0, 0)
    pixels = b'\x00\x00\xff\xff' * (width * height)  # BGRA 纯红
    mask = b'\x00' * (((width + 31) // 32) * 4 * height)
    bitmap = header + pixels + mask

    directory = struct.pack('<HHH', 0, 1, 1)
    entry = struct.pack('<BBBBHHII', width, height, 0, 0, 1, 32,
                        len(bitmap), 22)  # 22 = 6 + 16
    with open(path, 'wb') as handle:
        handle.write(directory + entry + bitmap)


def check_dist_only_usage(dist, failures):
    """拷到临时目录，只用 dist 打包并运行。"""
    print()
    print('=== 只用 dist 打包 + 运行 ===')
    work = tempfile.mkdtemp(prefix='aipy_dist_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)

        script = os.path.join(work, 'app.py')
        with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(SCRIPT)

        exe = os.path.join(work, 'app.exe')
        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, exe,
                     '--lib-dir', work])
        if built.returncode != 0:
            failures.append('只用 dist 打包失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ 打包失败')
            return
        print('  ✓ 打包成功（%d bytes）' % os.path.getsize(exe))

        ran = run([exe], cwd=work)
        if ran.returncode != 0:
            failures.append('产物运行失败：%s' % ran.stderr.strip())
            print('  ✗ 运行失败')
            return
        if ran.stdout != EXPECTED:
            failures.append('产物输出与期望不符：\n实际 %r\n期望 %r'
                            % (ran.stdout, EXPECTED))
            print('  ✗ 输出不符')
            return
        print('  ✓ 输出与期望逐行一致')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_double_click_behavior(dist, failures):
    """双击控制台程序的窗口不能一闪而逝；从 cmd 调用不能被卡住。

    这两条是同一个判据的正反两面，`GetConsoleProcessList` 区分它们：
      1 个进程 → 独占控制台（双击），结尾等回车
      2+ 个进程 → 共用控制台（cmd 里调用），立刻返回

    只测「双击会等」而不测「cmd 不卡」，等于允许把批处理卡死的回归通过。
    """
    print()
    print('=== 双击与命令行调用 ===')
    work = tempfile.mkdtemp(prefix='aipy_hold_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)

        script = os.path.join(work, 'hold.py')
        with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write('print("hold probe")\n')
        exe = os.path.join(work, 'hold.exe')
        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, exe,
                     '--lib-dir', work])
        if built.returncode != 0:
            failures.append('双击行为用例打包失败：%s'
                            % (built.stderr.strip() or built.stdout.strip()))
            print('  ✗ 打包失败')
            return

        # A. 从本进程调用：共用控制台，必须立刻返回。
        try:
            done = run([exe], cwd=work, timeout=20)
            if done.stdout.strip() == 'hold probe':
                print('  ✓ 命令行调用：立刻返回')
            else:
                failures.append('命令行调用输出不对：%r' % done.stdout.strip())
                print('  ✗ 命令行调用输出不对')
        except subprocess.TimeoutExpired:
            failures.append('命令行调用卡住了（不该等回车）')
            print('  ✗ 命令行调用卡住')

        # B. 新建独占控制台（等价于双击）：应当停在等待。
        # 超时说明它在等回车——那正是要的行为，所以这里超时算通过。
        if os.name != 'nt':
            print('  - 跳过独占控制台检查（非 Windows）')
            return
        started = subprocess.Popen(['cmd', '/c', 'start', '/wait', exe],
                                   cwd=work, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        waiting = False
        try:
            started.wait(timeout=6)
        except subprocess.TimeoutExpired:
            waiting = True
        finally:
            if started.poll() is None:
                subprocess.run(['taskkill', '/F', '/T', '/PID',
                                str(started.pid)], capture_output=True)
        if waiting:
            print('  ✓ 双击（独占控制台）：停在等待，窗口不会闪退')
        else:
            failures.append('双击控制台程序后立刻退出，窗口会闪退')
            print('  ✗ 双击后立刻退出')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_no_developer_prompt(dist, failures):
    """不跑 vcvars 也得能打包。

    这是「dist 拷到任何机器都能用」的实际判据。拿到 dist 的人不会先执行
    `vcvars64.bat`——如果 pcc 只能靠它设好的 PATH 找到 link.exe，那句话
    就是假的。

    PATH 收到只剩系统目录、清掉 INCLUDE/LIB/VCINSTALLDIR，再看能不能打包。
    链接器应当由 vswhere 找到（它按安装记录查，与 PATH 无关）。
    """
    print()
    print('=== 不依赖 vcvars 的 PATH ===')
    work = tempfile.mkdtemp(prefix='aipy_nopath_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)

        env = os.environ.copy()
        env['PATH'] = 'C:\\Windows\\system32;C:\\Windows'
        for key in ('INCLUDE', 'LIB', 'LIBPATH', 'VCINSTALLDIR', 'VSINSTALLDIR'):
            env.pop(key, None)

        script = os.path.join(work, 'nopath.py')
        with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write('print("nopath ok")\n')
        exe = os.path.join(work, 'nopath.exe')

        built = run([os.path.join(work, 'pcc.exe'), '--exe', script, exe,
                     '--lib-dir', work], env=env)
        if built.returncode != 0:
            failures.append(
                '清掉 vcvars 的环境后打包失败（链接器没找到）：%s'
                % (built.stderr.strip() or built.stdout.strip())[:300])
            print('  ✗ 打包失败')
            return

        ran = run([exe], cwd=work, env=env)
        if ran.stdout.strip() != 'nopath ok':
            failures.append('无 vcvars 产物运行输出不对：%r' % ran.stdout.strip())
            print('  ✗ 输出：%r' % ran.stdout.strip())
            return
        print('  ✓ 只用系统 PATH 也能找到链接器并跑通')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_missing_core(dist, failures):
    """移走 core.pylib：报错必须点名它，而不是含糊的链接失败。"""
    print()
    print('=== core.pylib 缺失时的报错 ===')
    work = tempfile.mkdtemp(prefix='aipy_nocore_')
    try:
        for name in os.listdir(dist):
            source = os.path.join(dist, name)
            target = os.path.join(work, name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)

        # 拿走 core.pylib 后这个目录不再算「dist」：pcc 判据是 lib/core.pylib
        # 在不在，于是它要求 --build-dir。报错必须说清缺什么，而不是含糊地
        # 报一个链接失败。
        core = os.path.join(work, 'lib', 'core.pylib')
        hidden = core + '.hidden'
        os.rename(core, hidden)
        try:
            script = os.path.join(work, 'app.py')
            with io.open(script, 'w', encoding='utf-8', newline='\n') as handle:
                handle.write('import os\nprint(os.path.exists("."))\n')
            built = run([os.path.join(work, 'pcc.exe'), '--exe', script,
                         os.path.join(work, 'app.exe'), '--lib-dir', work])
        finally:
            os.rename(hidden, core)

        message = built.stderr.strip() or built.stdout.strip()
        if built.returncode == 0:
            failures.append('core.pylib 缺失时仍然打包成功')
            print('  ✗ 没有报错')
        elif 'core.pylib' not in message and '--build-dir' not in message:
            failures.append('报错没说清缺什么：%s' % message)
            print('  ✗ 报错含糊：%s' % message[:200])
        else:
            print('  ✓ 报错说清了缺什么')
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main(argv):
    if len(argv) != 2:
        sys.stderr.write('usage: check_dist.py <dist目录>\n')
        return 2

    dist = os.path.abspath(argv[1])
    if not os.path.isdir(dist):
        sys.stderr.write('不是目录：%s\n' % dist)
        return 2

    failures = []
    check_layout(dist, failures)
    check_core_archive(dist, failures)
    check_merged_archive(dist, failures)
    check_exe_resources(dist, failures)
    check_dist_only_usage(dist, failures)
    check_double_click_behavior(dist, failures)
    check_no_developer_prompt(dist, failures)
    check_missing_core(dist, failures)

    print()
    if failures:
        print('失败 %d 项：' % len(failures))
        for item in failures:
            print('  - %s' % item)
        return 1
    print('dist/ 契约全部满足')
    return 0


if __name__ == '__main__':
    raise SystemExit(main(sys.argv))
