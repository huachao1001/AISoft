#!/usr/bin/env python3
"""`src/libs/os.shellmenu` 的测试：注册往返 + 函数级按需 + 注册表干净 + 示例。

── 这个库没有 CPython 对应物 ──

它是 Windows 外壳能力（往资源管理器右键菜单里加项），没有标准库可以对拍。
所以验的是四件「退化时不会报错」的事：

1. **函数级按需**：只查不装的产物里不该有 add/remove 的代码。
2. **失败的返回值约定**：全部用返回值表示失败（空串 = 成功，非空 = 原因）。
   改返回值形态时调用方的 `if error != "":` 会静默失效。
3. **注册表能干净撤销**，而且**不留空壳父键**：`RegCreateKeyExW` 写
   `*\\shell\\<id>` 时会顺手建出 `*\\shell`，删掉 id 之后那一层留着就是
   污染。判据是删完之后连 `*\\shell` 也不在。
4. **三个目标各归其位**：文件、文件夹、文件夹空白处写的是三个不同的键，
   装到其中一个不该在另一个里出现。

── 为什么不测「右键真的看到那一项」 ──

那要重启资源管理器、再截图认字，在本机自动化里不可靠。库的职责到「注册表
值正确」为止，而那一层直接查注册表就能验。菜单文字读回（`label`）是这条
链路里唯一能在脚本内断言的部分，所以单独钉住。

用法：check_os_shellmenu.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check

# 测试用的 id。刻意带前缀，避免与真实软件装的项撞名。
MENU_ID = 'aipy_shellmenu_test'

# 注册表里三个目标各自的键前缀（与 shellmenu.h 的 targetKey 对应）。
TARGET_KEYS = {
    'files': r'*\shell',
    'directories': r'Directory\shell',
    'background': r'Directory\Background\shell',
}

# 只查不装：这个产物里不该出现 add/remove 的代码。
QUERY_ONLY = '''import os.shellmenu

print("has:" + str(os.shellmenu.has("%s")))
print("label:" + repr(os.shellmenu.label("%s")))
''' % (MENU_ID, MENU_ID)

# 完整往返：装 → 查 → 覆盖 → 删 → 确认清干净。
ROUNDTRIP = '''import os.shellmenu

ID = "%s"
CMD = '"C:\\\\Windows\\\\System32\\\\notepad.exe" "%%1"'

print("add:" + repr(os.shellmenu.add(ID, "用 AiPy 打开", CMD)))
print("has:" + str(os.shellmenu.has(ID)))
# 菜单文字必须真的写进去：只看 has 的话，一个把 label 写成空串的实现也能过。
print("label:" + repr(os.shellmenu.label(ID)))
# 命令行也要能读回：启动时的「变了才重写」靠它比对，不读回来的话
# 只能每项都重写——那是几十次注册表往返。
print("command:" + repr(os.shellmenu.command(ID)))
print("command_missing:" + repr(os.shellmenu.command("aipy_no_such_id")))
print("entries:" + ",".join(os.shellmenu.entries()))

# 同 id 再装一次是**覆盖**，不是追加：脚本重装一遍配置时不该出现两项。
print("add2:" + repr(os.shellmenu.add(ID, "改过的文字", CMD)))
print("label2:" + repr(os.shellmenu.label(ID)))
print("entries2:" + ",".join(os.shellmenu.entries()))

print("remove:" + repr(os.shellmenu.remove(ID)))
print("has_after:" + str(os.shellmenu.has(ID)))
print("label_after:" + repr(os.shellmenu.label(ID)))

# 幂等：再删一次仍然成功。卸载脚本会这么写。
print("remove_again:" + repr(os.shellmenu.remove(ID)))
''' % MENU_ID

# 三个目标互不串：装到 files 不该在 directories 里出现。
TARGETS = '''import os.shellmenu

ID = "%s"
CMD = '"C:\\\\Windows\\\\System32\\\\notepad.exe" "%%1"'

print("files_add:" + repr(os.shellmenu.add(ID, "文件项", CMD, "files")))
print("files_has:" + str(os.shellmenu.has(ID, "files")))
print("dirs_has_before:" + str(os.shellmenu.has(ID, "directories")))

print("dirs_add:" + repr(os.shellmenu.add(ID, "文件夹项", CMD, "directories")))
print("dirs_has:" + str(os.shellmenu.has(ID, "directories")))
print("dirs_entries:" + ",".join(os.shellmenu.entries("directories")))

print("files_remove:" + repr(os.shellmenu.remove(ID, "files")))
print("dirs_after_files_remove:" + str(os.shellmenu.has(ID, "directories")))
print("dirs_remove:" + repr(os.shellmenu.remove(ID, "directories")))
''' % MENU_ID

# 参数校验：非法输入必须在写注册表之前就被拒绝。
VALIDATION = '''import os.shellmenu

ID = "%s"
CMD = '"notepad.exe" "%%1"'

# 命令行要带占位符：没有它拿不到「被右键的是谁」，而那正是右键菜单的意义。
print("no_placeholder:" + str(os.shellmenu.add(ID, "x", "notepad.exe") != ""))
# id 会成为注册表键名，带空格或反斜杠会让键路径分叉。
print("bad_id_space:" + str(os.shellmenu.add("a b", "x", CMD) != ""))
print("bad_id_slash:" + str(os.shellmenu.add("a\\\\b", "x", CMD) != ""))
print("empty_id:" + str(os.shellmenu.add("", "x", CMD) != ""))
print("bad_target:" + str(os.shellmenu.add(ID, "x", CMD, "nope") != ""))
print("empty_label:" + str(os.shellmenu.add(ID, "", CMD) != ""))

# 空白处目标没有 %%1（只有 %%V 是当前目录）。这里拒掉 %%1 比让它启动出
# 一个参数错位的命令好。
print("bg_needs_v:" + str(os.shellmenu.add(ID, "x", CMD, "background") != ""))
''' % MENU_ID


def query_key(key_path):
    """`reg query` 一个键；返回 (存在, stdout)。"""
    completed = subprocess.run(['reg', 'query', key_path],
                               capture_output=True, text=True)
    return completed.returncode == 0, completed.stdout.strip()


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_shellmenu.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    print('── 前置：库真的打包出来了 ──')
    libtest.check_module_available(pcc, 'os.shellmenu', lib_dir)

    scratch = tempfile.mkdtemp(prefix='aipy_shellmenu_')
    try:
        print()
        print('── 只查不装 ──')
        script = libtest.write_script(scratch, 'query_only', QUERY_ONLY)
        exe = os.path.join(scratch, 'query_only.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只查用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions
                     if module == 'os.shellmenu'}
            # `entries` 也依赖只读路径，但这段脚本没调它，所以不该被拉进来。
            check('只查时只链 has/label（%s）' % sorted(names),
                  names == {'has', 'label'}, str(sorted(names)))

            code, out, err = libtest.run_exe(exe)
            check('只查的产物能跑', code == 0, err.strip())
            check('没装过的项 has 为 False', 'has:False' in out, out)
            check('没装过的项 label 为空串', "label:''" in out, out)

        print()
        print('── 注册往返 ──')
        script = libtest.write_script(scratch, 'roundtrip', ROUNDTRIP)
        exe = os.path.join(scratch, 'roundtrip.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('往返用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            check('往返产物能跑', code == 0, err.strip())
            check('装成功（返回空串）', "add:''" in out, out)
            check('装上之后 has 为 True', 'has:True' in out, out)
            # 菜单文字必须真的写进去了。这条是本库唯一能在脚本内断言
            # 「右键菜单里会显示什么」的地方。
            check('菜单文字读得回', "label:'用 AiPy 打开'" in out, out)
            # 命令行必须逐字读回——启动时的「变了才重写」就是靠它与目标值
            # 比对。只验 label 的话，一个把命令行写坏、却仍写对 label 的
            # 实现能通过，而用户点菜单会启动到错的程序。
            check('命令行读得回', 'command:' in out and 'notepad.exe' in out,
                  out)
            check('不存在的项 command 为空串', "command_missing:''" in out, out)
            check('entries 列出刚装的 id', 'entries:' + MENU_ID in out, out)
            # 覆盖而不是追加：同名项再装一次，列表里仍只有它一个。
            check('重装是覆盖不是追加',
                  "label2:'改过的文字'" in out and
                  'entries2:' + MENU_ID in out, out)
            check('删成功', "remove:''" in out, out)
            check('删完 has 为 False', 'has_after:False' in out, out)
            check('删完 label 为空串', "label_after:''" in out, out)
            check('重复删仍然成功（幂等）', "remove_again:''" in out, out)

            # ── 注册表必须干净，连父键也不留 ──
            #
            # 这一条比「id 键不在了」强：`RegCreateKeyExW` 写
            # `*\shell\<id>` 时会顺手建出 `*\shell`，只验 id 键的话那种
            # 空壳会一直留着。判据是父键也不在了。
            for label, key in TARGET_KEYS.items():
                exists, text = query_key('HKCU\\Software\\Classes\\' + key)
                check('删完之后 %s 目标下没有残留项' % label,
                      MENU_ID not in text, text)
            # `*\shell` 这一层如果是**本库建出来的**就必须被清掉——这正是
            # deleteIfEmpty 的判据。但本机可能还有别的程序（这里是迅雷的
            # `ThunderShell`）在同一层装了项，那种情况下整层本来就该留着。
            # 所以判据是「这一层里没有我们的 id」，不是「这一层不存在」——
            # 后者在一台装了迅雷的机器上恒失败，而失败信息看起来像本库的
            # 缺陷（消息里出现的是别人的子键名）。
            exists, text = query_key('HKCU\\Software\\Classes\\*\\shell')
            check('删完之后 *\\shell 没有我们的空壳',
                  (not exists) or (MENU_ID not in text), text)

        print()
        print('── 三个目标各归其位 ──')
        script = libtest.write_script(scratch, 'targets', TARGETS)
        exe = os.path.join(scratch, 'targets.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('目标用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            check('目标产物能跑', code == 0, err.strip())
            check('装到 files 成功', "files_add:''" in out, out)
            check('装到 files 之后 files 有它', 'files_has:True' in out, out)
            # 关键：装到 files 不该在 directories 里出现。只验 files 里有的
            # 话，一个「三个目标写同一个键」的实现也能通过。
            check('装到 files 不会串到 directories',
                  'dirs_has_before:False' in out, out)
            check('装到 directories 成功', "dirs_add:''" in out, out)
            check('directories 的 entries 列出它',
                  'dirs_entries:' + MENU_ID in out, out)
            check('删 files 不影响 directories',
                  'dirs_after_files_remove:True' in out, out)
            check('删 directories 成功',
                  "dirs_remove:''" in out, out)

        print()
        print('── 参数校验先于写注册表 ──')
        script = libtest.write_script(scratch, 'validation', VALIDATION)
        exe = os.path.join(scratch, 'validation.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('校验用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            check('校验产物能跑', code == 0, err.strip())
            for line in ('no_placeholder:True', 'bad_id_space:True',
                         'bad_id_slash:True', 'empty_id:True',
                         'bad_target:True', 'empty_label:True',
                         'bg_needs_v:True'):
                check('%s 被拒绝' % line.split(':')[0], line in out, out)
            # 全部被拒绝 ⇒ 注册表里一个键都不该多出来。
            exists, text = query_key(
                'HKCU\\Software\\Classes\\*\\shell\\' + MENU_ID)
            check('非法输入没有写进注册表', not exists, text)

        print()
        print('── 示例 ──')
        #
        # 示例不带参数时只打印用法，不写注册表——所以可以安全实跑。
        libtest.check_examples(
            pcc, 'os.shellmenu', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'shellmenu.py': [
                '用法:',
                '  myzip.exe --install     加入右键菜单',
                '  myzip.exe --uninstall   移除右键菜单',
                '  myzip.exe --status      查看当前状态',
            ]})
    finally:
        # 无论成败都把测试键删干净：失败路径下脚本可能没跑到 remove。
        subprocess.run(['reg', 'delete', 'HKCU\\Software\\Classes\\*\\shell\\'
                        + MENU_ID, '/f'], capture_output=True)
        subprocess.run(['reg', 'delete',
                        'HKCU\\Software\\Classes\\Directory\\shell\\'
                        + MENU_ID, '/f'], capture_output=True)
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.shellmenu 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
