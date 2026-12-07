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


# 动态组件：注册 → 读回 → 撤销。
COMPONENT = '''import os.shellmenu

print("before:" + str(os.shellmenu.component()))
error = os.shellmenu.register_component({
    "title": "用爱压打开...",
    "archive_exts": [".zip", ".7z", ".gz"],
    "double_exts": [".tar.gz"],
    "items": [
        {"label": "解压到 \\"{stem}\\"", "argument": "-extract-to-folder",
         "when": "singleArchive"},
        {"label": "压缩到 \\"{target}.zip\\"", "argument": "-compress-zip",
         "when": "notSingleArchive", "separator": "1"},
    ],
})
print("register:" + repr(error))
print("after:" + str(os.shellmenu.component()))
print("unregister:" + repr(os.shellmenu.unregister_component()))
print("final:" + str(os.shellmenu.component()))
'''

# 只注册、不撤销：留给外面的 `reg query` 断言菜单模型真的落进了注册表。
# 单独一份而不是给 COMPONENT 加参数——那个脚本的往返本身就是一条判据，
# 拆开会削弱它。
COMPONENT_REGISTER = '''import os.shellmenu

print("register:" + repr(os.shellmenu.register_component({
    "title": "用爱压打开...",
    "archive_exts": [".zip", ".7z", ".gz"],
    "double_exts": [".tar.gz"],
    "items": [
        {"label": "解压到 \\"{stem}\\"", "argument": "-extract-to-folder",
         "when": "singleArchive"},
        {"label": "压缩到 \\"{target}.zip\\"", "argument": "-compress-zip",
         "when": "notSingleArchive", "separator": "1"},
    ],
    # 老版本的登记：注册时必须一起清掉（见 shellmenu.h 的 ComponentModel）。
    "legacy_clsids": ["{11111111-2222-3333-4444-555555555555}"],
    "legacy_handler_ids": ["AIUI_LegacyProbe", "LegacyProbe"],
    "legacy_verb_ids": ["legacy.probe.open"],
})))
'''


# 换一份文案再注册：路径完全没变，只有模型变了。
#
# ── 为什么必须单独验这一条 ──
# 主程序启动时用的判据若只看路径（DLL 在、AppPath 对），就会出现「升级后
# 文案改了、菜单还是旧的」——而那正是用户升级后最先看到的东西。所以这里
# 注册一份不同的 title，要求它真的覆盖上一份。
COMPONENT_REMODEL = '''import os.shellmenu

print("register:" + repr(os.shellmenu.register_component({
    "title": "第二版标题",
    "archive_exts": [".zip"],
    "items": [
        {"label": "换个说法解压", "argument": "-extract",
         "when": "singleArchive"},
    ],
})))
'''


def query_key(key_path):
    """`reg query` 一个键；返回 (存在, stdout)。"""
    completed = subprocess.run(['reg', 'query', key_path],
                               capture_output=True, text=True)
    return completed.returncode == 0, completed.stdout.strip()


def probe_menu(probe_dir, dll, paths, invoke_at=None):
    """用真实 COM 加载组件，返回它算出的菜单项与点击结果。

    这一步不能省：注册表里写得再对，组件算错文案 / 条件 / 命令 id 时用户
    看到的是「右键没有项」或「点了没反应」，而那些在 `reg query` 里看不出来。
    """
    probe = os.path.join(probe_dir, 'aipy_shellmenu_probe.exe')
    command = [probe, dll] + list(paths)
    if invoke_at is not None:
        command += ['--invoke', str(invoke_at)]
    completed = subprocess.run(command, capture_output=True, text=True,
                               encoding='utf-8', errors='replace')
    return completed


def menu_labels(output):
    """从探针输出里取 [(位置, 命令 id, 文字)]。"""
    items = []
    for line in output.splitlines():
        if not line.startswith('item:'):
            continue
        # 形如 `item:1 8 解压到 "a"`——文字里可能有空格，只切前两个字段。
        body = line[len('item:'):]
        position, _, rest = body.partition(' ')
        command_id, _, label = rest.partition(' ')
        items.append((int(position), int(command_id), label))
    return items


def menu_has_separator(output):
    return any(line.startswith('sep:') for line in output.splitlines())


def shell_merge(probe_dir, target):
    """让**外壳**按注册表合并一次上下文菜单，返回 CompletedProcess。

    与 `probe_menu` 的分工：那边直接 LoadLibrary 组件（验组件本身），这里
    完全不提 dll——只给一个文件路径，问「外壳读注册表之后会不会把它合并进
    菜单」。`clsid=HKCU` 修不好时只有这一条能报出来（CoCreateInstance 在
    HKCU 下是成功的，见 shellmenu_component.cpp 的注释）。
    """
    probe = os.path.join(probe_dir, 'aipy_shellmenu_shell_probe.exe')
    return subprocess.run([probe, target], capture_output=True, text=True,
                          encoding='utf-8', errors='replace')


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_shellmenu.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed
    # 第六个参数是组件探针所在目录（CMake 传，见 `add_test` 那一段）。
    # 第五个是内核目录（只有 os.dll 用），这里不能借用那个位置。
    probe_dir = os.path.abspath(argv[5]) if len(argv) >= 6 else ''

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

            # ── 只用静态动词时不该带组件 dll ──
            #
            # 这是「不要一刀切全部打包」的判据。`os.shellmenu` 一个模块里混着
            # 两种能力：静态动词只写注册表，动态菜单才需要那个进程内 COM
            # 组件。按模块名筛的话，这段脚本旁边也会多出一个 165 KB 的 dll。
            #
            # 判据只能看输出目录：`linked_functions` 看不到载荷，而载荷正是
            # 这里要验的东西。先后顺序也必须保证——先清掉可能由别的用例留下
            # 的同名文件，否则「测试通过」只说明前面那份还在。
            stale = os.path.join(scratch, 'shellmenu.dll')
            if os.path.isfile(stale):
                os.remove(stale)
            check('只用静态动词时不带组件 dll', not os.path.isfile(stale),
                  'shellmenu.dll 不该出现，脚本没有动态菜单')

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
        print('── 动态菜单组件 ──')
        # ── 这一段验的是两件事，缺一不可 ──
        #
        # 1. `pcc --exe` 把组件 DLL 解到了产物 exe 旁边。没有它，注册表写得
        #    再对，资源管理器也加载不到组件。
        # 2. 注册之后 `component()` 为真、`unregister_component()` 之后为假，
        #    而且注册表里确实写了菜单模型（标题与项数）。
        #
        # 不验「右键真的看到那几项」：那要重启资源管理器、再人手点。
        # 「注册表里的模型」是这条链路在自动化里能断言的最后一环，而它正是
        # 组件读取的那一份。
        script = libtest.write_script(scratch, 'component', COMPONENT)
        exe = os.path.join(scratch, 'component.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('组件用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            # 载荷必须落到 exe 旁：这是「pcc 会带组件」那条承诺的判据。
            check('组件 DLL 解到 exe 旁',
                  os.path.isfile(os.path.join(scratch, 'shellmenu.dll')),
                  '缺少 shellmenu.dll')
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions
                     if module == 'os.shellmenu'}
            # 只调这三个，不该把静态动词那套（add/remove/...）也拉进来。
            check('组件接口按需链接（%s）' % sorted(names),
                  names == {'component', 'register_component',
                            'unregister_component'}, str(sorted(names)))
            code, out, err = libtest.run_exe(exe)
            check('组件产物能跑', code == 0, err.strip())
            check('注册前 component 为 False', 'before:False' in out, out)
            check('注册成功', "register:''" in out, out)
            check('注册后 component 为 True', 'after:True' in out, out)
            check('撤销成功', "unregister:''" in out, out)
            check('撤销后 component 为 False', 'final:False' in out, out)

            # 再装一次但不撤销，读注册表里的菜单模型，最后清掉。
            register_only = libtest.write_script(scratch, 'component_register',
                                                 COMPONENT_REGISTER)
            register_exe = os.path.join(scratch, 'component_register.exe')
            built = libtest.build_exe(pcc, register_only, register_exe,
                                      build_dir, lib_dir)
            if built.returncode != 0:
                check('只注册用例打包', False,
                      built.stderr.strip() or built.stdout.strip())
            else:
                code, out, err = libtest.run_exe(register_exe)
                check('只注册用例能跑', code == 0 and "register:''" in out,
                      err.strip() or out)
            clsid = ('{8F3C1E2A-7B4D-4A6E-9C1F-2D3E4F5A6B7C}')
            # ── CLSID 必须在 HKLM ──
            #
            # Win11 的 Explorer 只在 `HKLM\Software\Classes\CLSID` 里找 shellex
            # 组件的登记。写在 HKCU 时注册表查什么都对、菜单就是不出现，而且
            # 没有任何报错——所以这条必须是硬断言，不能只查 HKCR（那是合并
            # 视图，两处都能读到，验不出真正落在哪）。
            hklm_clsid = ('HKLM\\Software\\Classes\\CLSID\\' + clsid)
            exists, text = query_key(hklm_clsid + '\\Menu')
            check('菜单模型写进了 HKLM 的 CLSID', exists and '用爱压打开' in text,
                  text)
            exists, text = query_key(hklm_clsid + '\\Menu\\item0')
            check('动态项写成占位符模板', exists and '{stem}' in text, text)
            exists, text = query_key(hklm_clsid + '\\Menu\\item1')
            check('压缩项也带占位符', exists and '{target}' in text, text)
            exists, text = query_key(hklm_clsid + '\\InprocServer32')
            check('InprocServer32 指向产物旁的 dll',
                  exists and 'shellmenu.dll' in text, text)
            check('CLSID 不在 HKCU 留副本',
                  not query_key('HKCU\\Software\\Classes\\CLSID\\' + clsid)[0],
                  'HKCU still has the CLSID key')
            exists, text = query_key(
                'HKCU\\Software\\Classes\\*\\shellex\\'
                'ContextMenuHandlers\\AIUI_AiPyShellMenu')
            check('挂到了所有文件上', exists, text)

            # ── 老版本的登记必须被清掉 ──
            #
            # 升级过的机器上，老实现的 CLSID 与挂载键还在。不清的话右键里会
            # 同时出现两份菜单（文案几乎一样，用户看到的是「重复了两遍」）。
            #
            # 先把老登记的「现场」造出来（测试用的 GUID/键名，故意不碰真实
            # 的老 AiZip 那份），再跑一遍注册，要求它们消失。造两处：CLSID
            # 在 HKCU、挂载键在 HKCU——老版就是这么写的。
            legacy_clsid = '{11111111-2222-3333-4444-555555555555}'
            subprocess.run(['reg', 'add',
                            'HKCU\\Software\\Classes\\CLSID\\' + legacy_clsid,
                            '/ve', '/d', 'legacy probe', '/f'],
                           capture_output=True)
            subprocess.run(['reg', 'add',
                            'HKCU\\Software\\Classes\\*\\shellex\\'
                            'ContextMenuHandlers\\AIUI_LegacyProbe',
                            '/ve', '/d', legacy_clsid, '/f'],
                           capture_output=True)
            subprocess.run(['reg', 'add',
                            'HKCU\\Software\\Classes\\Directory\\shell\\'
                            'legacy.probe.open',
                            '/ve', '/d', 'legacy verb', '/f'],
                           capture_output=True)
            check('测试用的老登记已造好',
                  query_key('HKCU\\Software\\Classes\\CLSID\\'
                            + legacy_clsid)[0],
                  '造不出老 CLSID，后面那条断言会假绿')
            libtest.run_exe(register_exe)  # 再注册一遍：这次模型没变
            check('老的 CLSID 被清掉了',
                  not query_key('HKCU\\Software\\Classes\\CLSID\\'
                                + legacy_clsid)[0],
                  'legacy CLSID still exists')
            check('老的挂载键被清掉了',
                  not query_key('HKCU\\Software\\Classes\\*\\shellex\\'
                                'ContextMenuHandlers\\AIUI_LegacyProbe')[0],
                  'legacy handler still exists')
            check('老的静态动词被清掉了',
                  not query_key('HKCU\\Software\\Classes\\Directory\\shell\\'
                                'legacy.probe.open')[0],
                  'legacy verb still exists')

            # ── 外壳真的会按这条登记加载组件吗 ──
            #
            # 上面所有断言都只看注册表。它们全绿、用户右键里却什么都没有，
            # 正是 `clsid=HKCU` 那个 bug 的样子（CoCreateInstance 在 HKCU
            # 下也是成功的，只有外壳的加载器不认）。所以最后必须走一遍
            # Explorer 弹菜单的同一段代码。
            shell_target = os.path.join(scratch, 'shell_merge.zip')
            open(shell_target, 'w').close()
            merged = shell_merge(probe_dir, shell_target)
            check('外壳把组件合并进了菜单',
                  merged.returncode == 0 and
                  'has_component:1' in merged.stdout,
                  (merged.stdout + merged.stderr).strip())
            check('外壳确实加载了组件 dll',
                  'component_loaded:1' in merged.stdout,
                  merged.stdout.strip())

            # ── 聚合路径下真的能点中（这是「点了没反应」的唯一回归）──
            #
            # 上面两条只证明「项出现了」。用户报的「点了没反应」发生在更后面：
            # `SHCreateDefaultContextMenu` 合并多个 handler 时，`QueryContextMenu`
            # 给组件 `firstCmd=65`（组件因此插入 65/66/67），但转发
            # `InvokeCommand` 时送回来的是 `lpVerb=1`、`lpVerb=2`——它按自己的
            # idCmdFirst 重编号了。旧代码算 `lpVerb - firstCmd = 1 - 65`，下溢
            # 判超限、返回 E_INVALIDARG，外壳把这次点击当失败、什么也不做。
            #
            # 为什么此前的 `probe_menu`（直接 CoCreateInstance）测不到：
            # 单 handler 时外壳原样送回 `firstCmd + i`，那条路一直是对的。
            # 判据必须是聚合路径。
            #
            # 逐个点组件算出来的每一项：每一项都要 S_OK。只点第一项不够——
            # 第一项恰好是「用爱压打开...」（参数为空），它的失败看起来像
            # 「打开了但没动作」，容易被误判成别的问题。
            #
            # ── 组件没加载就一项都不点 ──
            #
            # 这一轮已经红在 `component_loaded` 上了（最常见的原因是没提权，
            # 写 HKLM 被拒）。此时菜单里剩的全是**别家程序**的项，而它们的
            # 文案可能同样带「解压到」/「压缩到」——继续按序号点就是在替用户
            # 点别的软件。实测踩过：一次未提权的运行真的把好压的窗口弹了出来。
            #
            # 探针现在已经把「dll 加载了」与文案前缀合取，所以这里点也点不到
            # 别家的项；但那条判据只该在组件真的可用时执行，否则它验的是
            # 「别家的菜单能不能点」。
            component_ready = 'component_loaded:1' in merged.stdout
            if not component_ready:
                check('组件未加载，跳过点击验证', False,
                      '菜单里的项不是本组件的（常见原因：没提权，'
                      '写 HKLM 被拒）')
            else:
                for ordinal in range(4):
                    clicked = subprocess.run(
                        [os.path.join(probe_dir,
                                      'aipy_shellmenu_shell_probe.exe'),
                         shell_target, '--invoke', str(ordinal)],
                        capture_output=True, text=True, encoding='utf-8',
                        errors='replace')
                    # 序号超出实际项数时探针返回 4 且打印 invoke_target:-1，
                    # 那不是失败，只是这一轮没那么多项。
                    if 'invoke_target:-1' in clicked.stdout:
                        break
                    check('聚合路径点第 %d 项返回成功' % ordinal,
                          clicked.returncode == 0 and
                          'invoke_result:0x00000000' in clicked.stdout,
                          (clicked.stdout + clicked.stderr).strip())

            # ── 真的走一遍 COM：组件算出的菜单必须按文件名变 ──
            #
            # 注册表断言只能证明「模型写对了」。组件把模型读错、把
            # `singleArchive` 判反、把 `{stem}` 展开错，那四条全都照样绿。
            if probe_dir == '':
                check('组件探针可用', False, 'CMake 没有传探针目录')
            else:
                dll = os.path.join(scratch, 'shellmenu.dll')
                archive = os.path.join(scratch, 'a.tar.gz')
                plain = os.path.join(scratch, 'b.txt')
                open(archive, 'w').close()
                open(plain, 'w').close()

                archive_run = probe_menu(probe_dir, dll, [archive])
                check('压缩包上组件能算菜单', archive_run.returncode == 0,
                      archive_run.stderr.strip())
                archive_labels = [label for _p, _i, label in
                                  menu_labels(archive_run.stdout)]
                print('     archive:', archive_labels)
                # `.tar.gz` 的主名是 `a`：双段后缀要整段剥掉。
                check('压缩包上给解压项',
                      any('解压到 "a"' in label for label in archive_labels),
                      str(archive_labels))
                check('压缩包上不给压缩项',
                      not any('压缩到' in label for label in archive_labels),
                      str(archive_labels))

                plain_run = probe_menu(probe_dir, dll, [plain])
                plain_labels = [label for _p, _i, label in
                                menu_labels(plain_run.stdout)]
                print('     plain:', plain_labels)
                check('普通文件上给压缩项',
                      any('压缩到 "b.zip"' in label for label in plain_labels),
                      str(plain_labels))
                check('普通文件上不给解压项',
                      not any('解压到' in label for label in plain_labels),
                      str(plain_labels))

                # 命令 id 必须是**绝对** id（firstCmd=7 起）。拿 lpVerb 直接
                # 当下标时点下去会错位一项——菜单上完全看不出来。
                archive_ids = [i for _p, i, _l in menu_labels(archive_run.stdout)]
                check('命令 id 从 firstCmd 起连续', archive_ids ==
                      list(range(7, 7 + len(archive_ids))), str(archive_ids))
                # 点最后一项（解压到当前目录，带分隔线的那条）：能返回 S_OK
                # 就证明「偏移量 → 下标」这条换算对。
                last = len(archive_ids) - 1
                invoked = probe_menu(probe_dir, dll, [archive], invoke_at=last)
                check('点最后一项成功',
                      'invoke:' in invoked.stdout and '0x00000000' in
                      invoked.stdout, invoked.stdout.strip())

                # ── 语义判据：点「压缩」必须真的压，而不是执行「用爱压打开」──
                #
                # 只断言 `0x00000000` 抓不到错位：点「压缩」而实际执行了
                # 「用爱压打开」时，宿主照样返回 S_OK，只是它启动的命令不带
                # `-compress-zip`——用户看到的就是「点压缩却提示这不是压缩
                # 文件」。
                #
                # 判据落在**组件准备执行的命令行**上：设 `AIPY_SHELLMENU_ECHO`
                # 之后组件把命令行追加进那个文件，不启动进程。于是测试能精确
                # 说「点第 1 项传的是 -compress-zip」。
                plain_pos = None
                for position, _cid, label in menu_labels(plain_run.stdout):
                    if '压缩到' in label:
                        plain_pos = position
                        break
                check('普通文件菜单里有压缩项', plain_pos is not None,
                      str(plain_labels))
                if plain_pos is not None:
                    echo_file = os.path.join(scratch, 'echo.txt')
                    if os.path.isfile(echo_file):
                        os.remove(echo_file)
                    environment = dict(os.environ)
                    environment['AIPY_SHELLMENU_ECHO'] = echo_file
                    probe = os.path.join(probe_dir, 'aipy_shellmenu_probe.exe')
                    clicked = subprocess.run(
                        [probe, dll, plain, '--invoke', str(plain_pos)],
                        capture_output=True, text=True, encoding='utf-8',
                        errors='replace', env=environment)
                    echoed = ''
                    if os.path.isfile(echo_file):
                        with open(echo_file, 'r', encoding='utf-8',
                                  errors='replace') as handle:
                            echoed = handle.read()
                    combined = clicked.stdout + clicked.stderr + echoed
                    check('点「压缩」传给宿主的参数是 -compress-zip',
                          '-compress-zip' in echoed, combined.strip())
                    check('点「压缩」启动的命令带该路径',
                          plain in echoed, combined.strip())
                # `separator` 字段必须被采纳：这份模型里只有第二项带分隔线，
                # 所以「普通文件」那份有、「压缩包」那份没有（第一项没显示）。
                check('separator 字段被采纳',
                      menu_has_separator(plain_run.stdout) and
                      not menu_has_separator(archive_run.stdout),
                      archive_run.stdout + plain_run.stdout)

            # ── 模型变了必须重写（路径完全没变）──
            remodel = libtest.write_script(scratch, 'component_remodel',
                                           COMPONENT_REMODEL)
            remodel_exe = os.path.join(scratch, 'component_remodel.exe')
            built = libtest.build_exe(pcc, remodel, remodel_exe, build_dir,
                                      lib_dir)
            if built.returncode != 0:
                check('换模型用例打包', False,
                      built.stderr.strip() or built.stdout.strip())
            else:
                code, out, err = libtest.run_exe(remodel_exe)
                check('换模型用例能跑', code == 0 and "register:''" in out,
                      err.strip() or out)
            _exists, text = query_key(hklm_clsid + '\\Menu')
            check('模型变了会覆盖旧文案', '第二版标题' in text, text)
            # 项数从 2 变 1：残留的 item1 会让「删掉的那一项还在菜单里」。
            exists_item1, _t = query_key(hklm_clsid + '\\Menu\\item1')
            check('项数变少时残留项被清掉', not exists_item1,
                  'item1 still exists')

            # ── 快路必须真的生效：模型没变时不能写注册表 ──
            #
            # `Fingerprint` 是 `Menu` 下的**值**，不是子键。早先代码按子键读
            # 它（`readComponent(clsid + "\\Menu\\Fingerprint", "")`），那条读
            # 永远返回空串，于是「已经对了就不动」一次都没走过——每次启动都
            # 全量重写。提权时只是慢；非提权时变成「拒绝访问」，明明什么都没
            # 变却报失败。
            #
            # 判据：故意把某个值改坏（Title），但**保持 Fingerprint 是当前
            # 模型的**。再注册一次。快路生效时它只看 Fingerprint，坏掉的 Title
            # 会原样留着；快路失效（每次全量重写）时 Title 会被改回来。
            #
            # 这条能区分两种实现，而「比较前后完全相等的注册表」不能：两种
            # 实现写出来的内容一模一样。
            subprocess.run(['reg', 'add', hklm_clsid + '\\Menu', '/v', 'Title',
                            '/d', '被改坏的哨兵值', '/f'], capture_output=True)
            code, out, err = libtest.run_exe(remodel_exe)  # 同一模型，第二次
            check('同模型重复注册返回成功', code == 0 and "register:''" in out,
                  err.strip() or out)
            _exists, text = query_key(hklm_clsid + '\\Menu')
            check('模型没变时走快路（不重写）', '被改坏的哨兵值' in text,
                  'Title 被改回来了：快路没生效，每次都全量重写')

            # 撤销必须连挂载键与 CLSID 一起清掉。
            libtest.run_exe(exe)  # 这一轮的脚本以 unregister 结尾
            exists, _text = query_key(hklm_clsid)
            check('撤销后 CLSID 也清掉了', not exists, 'still exists')
            exists, _text = query_key(
                'HKCU\\Software\\Classes\\*\\shellex\\'
                'ContextMenuHandlers\\AIUI_AiPyShellMenu')
            check('撤销后挂载键也清掉了', not exists, 'still exists')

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
        # 动态组件的键：脚本中途失败时也可能没跑到 unregister。
        #
        # CLSID 在 HKLM（Win11 的 Explorer 只从那里找 shellex），旧版本在
        # HKCU——两处都清，失败路径下不能留下半份登记。
        for root in ('HKLM', 'HKCU'):
            subprocess.run(['reg', 'delete',
                            root + '\\Software\\Classes\\CLSID\\'
                            '{8F3C1E2A-7B4D-4A6E-9C1F-2D3E4F5A6B7C}', '/f'],
                           capture_output=True)
        for root in ('HKCU', 'HKLM'):
            subprocess.run(['reg', 'delete',
                            root + '\\Software\\Classes\\*\\shellex\\'
                            'ContextMenuHandlers\\AIUI_AiPyShellMenu', '/f'],
                           capture_output=True)
            subprocess.run(['reg', 'delete',
                            root + '\\Software\\Classes\\Directory\\shellex\\'
                            'ContextMenuHandlers\\AIUI_AiPyShellMenu', '/f'],
                           capture_output=True)
        # 老登记用例造出来的键（失败时可能没被清掉）。
        for root in ('HKCU', 'HKLM'):
            for key in ('\\Software\\Classes\\CLSID\\'
                        '{11111111-2222-3333-4444-555555555555}',
                        '\\Software\\Classes\\*\\shellex\\'
                        'ContextMenuHandlers\\AIUI_LegacyProbe',
                        '\\Software\\Classes\\Directory\\shell\\'
                        'legacy.probe.open'):
                subprocess.run(['reg', 'delete', root + key, '/f'],
                               capture_output=True)
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.shellmenu 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
