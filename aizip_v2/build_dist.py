"""构建 dist/：AiZip.exe + AiZipKernel.dll（+ 安装包 AiZipSetup.exe）。

── dist/ 里放什么 ──
只放「拿到就能跑」的东西：

  AiZip.exe          打包好的程序（launcher + 脚本 + 六份布局 + 图标）
  AiZipKernel.dll    7z 引擎，必须与 exe 同目录
  AiZipConfig.dll    配置 ABI：安装时注册菜单/关联，卸载时清理
  AiZipSetup.exe     成品安装包（AiInstaller 打的）

不放 `.pylib`：那些是 pcc 打包时用的输入，用户不需要（也不需要 pcc 本身）。

── 为什么 exe 叫 AiZip.exe 而不是 aizip.exe ──
和其它 Windows 程序一样，看得出这是个应用。文件名也是右键菜单注册时用的
那个（`sys.executable()`），所以名字一旦改了，已经装好的菜单项会在下次
启动时自动覆盖。

用法：python build_dist.py
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = HERE


def find_vcvars():
    """找 MSVC 的环境脚本，用来编一个 40 行的 dll。"""
    from_env = os.environ.get('AIZIP_VCVARS', '')
    if from_env and os.path.exists(from_env):
        return from_env
    for candidate in (
            r'D:\vs2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
            r'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
            r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat',
            r'C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    ):
        if os.path.exists(candidate):
            return candidate
    return ''


def find_config_abi():
    """找 AiInstaller 的标准配置 ABI 头。

    ── 为什么不再复制一份到本工程 ──
    契约只有一份（`AiInstaller/include/AiInstaller/config_abi.h`）。曾在这里
    放过副本，结果是安装器加了 `AISETUP_CONFIG_INLINE` 而副本没有——编译
    直接失败，而错误指向「未声明的标识符」，看着像本工程写错了。
    """
    from_env = os.environ.get('AIINSTALLER_INCLUDE', '')
    if from_env and os.path.exists(os.path.join(from_env, 'AiInstaller',
                                                'config_abi.h')):
        return from_env
    candidate = os.path.abspath(
        os.path.join(ROOT, '..', 'AiInstaller', 'include'))
    return candidate if os.path.exists(os.path.join(candidate, 'AiInstaller',
                                                    'config_abi.h')) else ''


def build_config_dll(dist):
    """编译 config/ 下的三个源文件成 dist/AiZipConfig.dll。

    ── 三个文件各是什么 ──
      AiZipConfig.cpp       配置 ABI（安装器调它注册/卸载）+ 组件注册逻辑
      shell_menu_com.cpp    资源管理器进程内的 COM 外壳（IContextMenu）
      shell_menu_model.cpp  菜单内容：选中什么 → 显示哪几项

    ── 为什么直接调 cl.exe 而不是走 CMake ──
    整个工程只有这三个 C++ 文件，为它们建一个 CMake 工程要多一份
    CMakeLists 与构建目录。dll 只链接 shell32/shlwapi/ole32/uuid/advapi32，
    都是系统自带的。

    ── 失败返回 False，不抛 ──
    调用方把它当可选步骤：没有 MSVC 的机器仍然要能打出 exe。
    """
    vcvars = find_vcvars()
    if vcvars == '':
        print('  跳过 AiZipConfig.dll：找不到 vcvars64.bat')
        return False
    sources = [os.path.join(ROOT, 'config', name)
               for name in ('AiZipConfig.cpp', 'shell_menu_com.cpp',
                            'shell_menu_model.cpp')]
    for source in sources:
        if not os.path.exists(source):
            print('  跳过 AiZipConfig.dll：缺少 ' + source)
            return False
    include = find_config_abi()
    if include == '':
        print('  跳过 AiZipConfig.dll：找不到 AiInstaller 的 config_abi.h')
        return False

    target = os.path.join(dist, 'AiZipConfig.dll')
    # cl 的 /Fe 与 /Fo 都用反斜杠路径；在一个 cmd 里跑 vcvars + cl，
    # 这样环境变量能活到 cl 那一步（subprocess 每个进程各一份环境）。
    #
    # /LD 出 dll；三个源文件一起编，链接时才看得到彼此的符号。
    # SHELL32/SHLWAPI 给注册与外壳（PathFileExistsW / SHChangeNotify），
    # OLE32/UUID 给 COM（IID_IContextMenu / 类厂），ADVAPI32 给注册表。
    quoted = ' '.join('"{0}"'.format(s) for s in sources)
    def_file = os.path.join(ROOT, 'config', 'shell_menu.def')
    inner = ('call "{vcvars}" >nul && cl /nologo /LD /O2 /EHsc /W4 '
             '/DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX '
             '/I"{inc}" /I"{cfg}" {src} /link /DEF:"{deffile}" /OUT:"{out}" '
             'shell32.lib shlwapi.lib ole32.lib uuid.lib advapi32.lib '
             'user32.lib gdi32.lib'
             ).format(vcvars=vcvars, inc=include,
                      cfg=os.path.join(ROOT, 'config'), deffile=def_file,
                      src=quoted, out=target)
    result = subprocess.run('cmd /c "' + inner + '"', capture_output=True,
                            text=True, cwd=dist)
    # cl 会把 .obj / .exp / .lib 落在 cwd，一并清掉：dist 里只该有成品。
    for stem in ('AiZipConfig', 'shell_menu_com', 'shell_menu_model'):
        for suffix in ('.obj', '.exp', '.lib'):
            stale = os.path.join(dist, stem + suffix)
            if os.path.exists(stale):
                os.remove(stale)
    if result.returncode != 0 or not os.path.exists(target):
        print('  编译 AiZipConfig.dll 失败：')
        print(result.stdout)
        print(result.stderr)
        return False
    return True


def check_menu_model(vcvars, include):
    """直接调 `aiuiBuildShellMenu`，校验右键菜单的文案与顺序。

    ── 为什么在打包时验 ──
    菜单文字是纯字符串计算，跑起来只能靠「右键一下」看。而那要多一次安装、
    多一次资源管理器重启，还只能看一眼。这里把模型单独编成一个小程序（它
    不依赖任何外部头，见的 `shell_menu_model.cpp` 就是被编进 dll 的同一份
    源码），跑一遍断言。

    ── 判据是「第一项永远是用爱压打开」 ──
    用户的要求是「不管是否关联过的文件都要出现」。所以对压缩包、普通文件、
    目录、exe、混选五种选择各查一遍：第一项必须是它，而且旧文案
    「打开压缩文件」一个字都不能剩。只验压缩包那一种的话，一个「只在压缩包
    上显示」的实现也能通过。

    返回 (通过, 输出)。
    """
    probe = os.path.join(ROOT, '.stage', 'probe_menu.cpp')
    if os.path.exists(probe):
        os.remove(probe)
    os.makedirs(os.path.dirname(probe), exist_ok=True)
    # 探针正文放在这里而不是单独一个文件：它只在打包时用一次，多一个源文件
    # 反而让人以为它是交付物的一部分。
    body = (
        '#include <cstdio>\n'
        '#include <string>\n'
        '#include <vector>\n'
        '#include <windows.h>\n'
        'namespace AiUI {\n'
        'struct ShellSelectionItem { std::wstring path; bool isDirectory = false; };\n'
        'struct ShellMenuItem { std::wstring label; std::wstring arguments;\n'
        '                       bool separatorAfter = false; };\n'
        'struct ShellMenuResult { std::vector<ShellMenuItem> items; };\n'
        '}\n'
        'AiUI::ShellMenuResult aiuiBuildShellMenu(\n'
        '    const std::vector<AiUI::ShellSelectionItem>&);\n'
        'static void dump(const char* title,\n'
        '                 const std::vector<AiUI::ShellSelectionItem>& sel) {\n'
        '  const AiUI::ShellMenuResult r = aiuiBuildShellMenu(sel);\n'
        '  std::printf("[%s] %d\\n", title, static_cast<int>(r.items.size()));\n'
        '  for (const auto& it : r.items) {\n'
        '    char text[1024] = {};\n'
        '    ::WideCharToMultiByte(CP_UTF8, 0, it.label.c_str(), -1, text,\n'
        '                          sizeof(text), nullptr, nullptr);\n'
        '    std::printf("  %s|%ls|%s\\n", text, it.arguments.c_str(),\n'
        '                it.separatorAfter ? "sep" : "nosep");\n'
        '  }\n'
        '}\n'
        'int main() {\n'
        '  AiUI::ShellSelectionItem a; a.path = L"C:\\\\t\\\\a.zip";\n'
        '  dump("archive", {a});\n'
        '  AiUI::ShellSelectionItem f; f.path = L"C:\\\\t\\\\n.txt";\n'
        '  dump("plain", {f});\n'
        '  AiUI::ShellSelectionItem d; d.path = L"C:\\\\t\\\\dir";\n'
        '  d.isDirectory = true;\n'
        '  dump("dir", {d});\n'
        '  AiUI::ShellSelectionItem e; e.path = L"C:\\\\t\\\\s.exe";\n'
        '  dump("exe", {e});\n'
        '  AiUI::ShellSelectionItem a2; a2.path = L"C:\\\\t\\\\a.zip";\n'
        '  AiUI::ShellSelectionItem b2; b2.path = L"C:\\\\t\\\\b.txt";\n'
        '  dump("mixed", {a2, b2});\n'
        '  return 0;\n'
        '}\n'
    )
    handle = open(probe, 'w', encoding='utf-8')
    handle.write(body)
    handle.close()

    exe = os.path.join(ROOT, '.stage', 'probe_menu.exe')
    inner = ('call "{vcvars}" >nul && cl /nologo /EHsc /std:c++17 /utf-8 '
             '/DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX '
             '"{probe}" "{model}" /Fe:"{exe}"').format(
                 vcvars=vcvars, probe=probe,
                 model=os.path.join(ROOT, 'config', 'shell_menu_model.cpp'),
                 exe=exe)
    built = subprocess.run('cmd /c "' + inner + '"', capture_output=True,
                           text=True, cwd=os.path.join(ROOT, '.stage'))
    if built.returncode != 0 or not os.path.exists(exe):
        return (False, '探针编译失败：\n' + built.stdout + built.stderr)

    run = subprocess.run([exe], capture_output=True, text=True)
    output = run.stdout
    if run.returncode != 0:
        return (False, '探针运行失败：\n' + output + run.stderr)

    # ── 判据 ──
    problems = []
    if '打开压缩文件' in output:
        problems.append('旧文案「打开压缩文件」仍然存在')

    # ── 命令 id 必须减掉 firstCmd ──
    # 踩过的缺陷：`InvokeCommand` 把 `LOWORD(lpVerb)` 直接当 items 下标用，
    # 而它是**绝对命令 id**（`firstCmd + 下标`）。资源管理器给的 firstCmd 通常
    # 不是 0，于是每次点击都错位一项——点「压缩到 xxx.zip」执行的是第一项
    # 「用爱压打开...」，用户看到的是「这不是压缩文件」。
    #
    # 这条只能做源码级检查：真正点菜单要真资源管理器。判据是「外壳里出现了
    # firstCommand_ 的减法」，把那一行删掉就会被抓住。
    shell = os.path.join(ROOT, 'config', 'shell_menu_com.cpp')
    if os.path.exists(shell):
        text = open(shell, encoding='utf-8').read()
        if 'cmd - firstCommand_' not in text:
            problems.append('shell_menu_com.cpp 没有把绝对命令 id 减成下标'
                            '（InvokeCommand 会错位，点压缩却执行打开）')
        if 'firstCommand_ = firstCmd' not in text:
            problems.append('shell_menu_com.cpp 没有记录 firstCmd')
    else:
        problems.append('缺少 config/shell_menu_com.cpp')
    # 每一组的第二行（第一项）都必须是「用爱压打开...」
    groups = ('archive', 'plain', 'dir', 'exe', 'mixed')
    for name in groups:
        marker = '[' + name + ']'
        if marker not in output:
            problems.append('缺少分组 ' + name)
            continue
        after = output.split(marker, 1)[1].splitlines()
        # 第一行是条目数，第二行是第一项
        first_item = ''
        for line in after[1:]:
            if line.strip().startswith('用爱压') or line.strip():
                first_item = line.strip()
                break
        if not first_item.startswith('用爱压打开...'):
            problems.append(name + ' 的第一项不是「用爱压打开...」：' + first_item)
        # ── 第一项后面不能有分隔线 ──
        # 用户报的是「用爱压打开被一条线隔开了、像另一个程序的菜单项」。
        # `separatorAfter` 就是那条线；漏了这一项时，一个「文案对、但把第一
        # 项单独分组」的实现也能通过前面的判据。
        elif not first_item.endswith('|nosep'):
            problems.append(name + ' 的「用爱压打开...」后面不该有分隔线：' +
                            first_item)
    if problems:
        return (False, '\n'.join(problems) + '\n\n完整输出：\n' + output)
    return (True, output)


def check_menu_invoke(vcvars, dist):
    """用真实 dll 走一遍 COM：点「压缩到 xxx.zip」必须真的产出 zip。

    ── 为什么必须这一条 ──
    命令 id 错位在菜单上完全看不出来：文案对、分组对、图标对。实测过的那一版
    把绝对 id 当下标，`firstCmd=7` 时点压缩项得到 id=8，而列表只有 3 项，于是
    `InvokeCommand` 直接 E_INVALIDARG——用户看到的是「点了没反应」或「找不到
    要压缩的文件」。

    ── 为什么不用资源管理器 ──
    那要重启 shell、还要人手点。这里直接 `LoadLibrary` 取类厂、自己喂一个
    CF_HDROP 的 IDataObject，然后按 `firstCmd + 下标` 调 InvokeCommand——
    这正是外壳的行为，而且 firstCmd 用 7（非 0），错位的实现必然露馅。

    返回 (通过, 输出)。
    """
    probe = os.path.join(ROOT, 'config', 'probe_com.cpp')
    if not os.path.exists(probe):
        return (False, '缺少 config/probe_com.cpp')
    dll = os.path.join(dist, 'AiZipConfig.dll')
    exe = os.path.join(dist, 'AiZip.exe')
    for path in (dll, exe):
        if not os.path.exists(path):
            return (False, '缺少 ' + path)

    work = os.path.join(ROOT, '.stage', 'com_probe')
    if not os.path.isdir(work):
        os.makedirs(work)
    target = os.path.join(work, 'payload.txt')
    handle = open(target, 'w', encoding='utf-8')
    handle.write('menu invoke probe\n')
    handle.close()
    produced = os.path.join(work, 'payload.zip')
    if os.path.exists(produced):
        os.remove(produced)

    built = os.path.join(work, 'probe_com.exe')
    inner = ('call "{vcvars}" >nul && cl /nologo /EHsc /std:c++17 /utf-8 '
             '/DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX '
             '"{probe}" /Fe:"{out}" ole32.lib oleaut32.lib uuid.lib '
             'shell32.lib shlwapi.lib user32.lib advapi32.lib').format(
                 vcvars=vcvars, probe=probe, out=built)
    result = subprocess.run('cmd /c "' + inner + '"', capture_output=True,
                            text=True, cwd=work)
    if result.returncode != 0 or not os.path.exists(built):
        return (False, '探针编译失败：\n' + result.stdout + result.stderr)

    # 「压缩到 xxx.zip」是清单里的索引 1（0 是「用爱压打开...」）。
    # 先起一次 _blank 看一眼菜单，确认索引没变；再真点。
    #
    # ── 为什么要临时改 AppPath ──
    # 组件启动的是注册表 CLSID\AppPath 指的那个 exe。测试期间那可能指向已安装
    # 的旧版本（甚至一个不存在的路径），那样测的就不是这次打出来的产物。
    # 临时把 HKCU 那份指到 dist 的 exe，测完恢复——只动 HKCU，不碰 HKLM，
    # 也不需要管理员。
    import winreg
    app_key = ('Software\\Classes\\CLSID\\'
               '{7B1F2C3A-5D4E-4F60-9A8B-1C2D3E4F5A6B}\\AppPath')
    previous = None
    had_key = False
    try:
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, app_key) as key:
                previous, _kind = winreg.QueryValueEx(key, '')
                had_key = True
        except OSError:
            had_key = False
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER, app_key) as key:
            winreg.SetValueEx(key, '', 0, winreg.REG_SZ, exe)

        listing = subprocess.run([built, dll, target, '-1'], capture_output=True,
                                text=True)
        text = listing.stdout
        index = -1
        for line in text.splitlines():
            if '压缩到' in line:
                head = line.split(']')[0].strip().lstrip('[')
                if head.isdigit():
                    index = int(head)
                break
        if index < 0:
            return (False, '菜单里找不到「压缩到」，完整输出：\n' + text)

        invoke = subprocess.run([built, dll, target, str(index)],
                                capture_output=True, text=True)
        print('    ' + invoke.stdout.replace('\n', '\n    ').rstrip())

        # 外挂进程是异步起的，给它一点时间落盘。轮询而不是死等：大多数时候
        # 几十毫秒就好了。
        import time
        deadline = time.monotonic() + 15.0
        while time.monotonic() < deadline and not os.path.exists(produced):
            time.sleep(0.2)

        if not os.path.exists(produced):
            return (False, '点了「压缩到」但没有产出 payload.zip'
                           '（命令 id 很可能错位）。输出：\n' + invoke.stdout +
                           invoke.stderr)
        return (True, invoke.stdout)
    finally:
        # 恢复原来的 AppPath：测试不该改变用户的安装状态。
        try:
            with winreg.CreateKey(winreg.HKEY_CURRENT_USER, app_key) as key:
                if had_key and previous is not None:
                    winreg.SetValueEx(key, '', 0, winreg.REG_SZ, previous)
                else:
                    winreg.DeleteValue(key, '')
        except OSError:
            pass


def find_pcc():
    from_env = os.environ.get('AIPY_PCC', '')
    if from_env and os.path.exists(from_env):
        return from_env
    for candidate in (
            os.path.join(ROOT, '..', 'AiPy', 'build', 'demo', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'dist', 'pcc.exe'),
    ):
        resolved = os.path.abspath(candidate)
        if os.path.exists(resolved):
            return resolved
    return ''


def find_packer():
    """找 aiinstaller_pack.exe（AiInstaller 的打包器）。

    发布形态是它与 AiSetup.exe 并排放在 `AiInstaller/dist/`，所以只找那一个
    目录就够；`--installer` 由打包器自己补成同目录的 AiSetup.exe。
    """
    from_env = os.environ.get('AIINSTALLER_PACK', '')
    if from_env and os.path.exists(from_env):
        return from_env
    candidate = os.path.abspath(
        os.path.join(ROOT, '..', 'AiInstaller', 'dist', 'aiinstaller_pack.exe'))
    return candidate if os.path.exists(candidate) else ''


def build_setup(dist, packer):
    """用 AiInstaller 把 dist/ 里的成品打成安装包。

    ── 为什么要先 staging 再打包 ──
    清单里的路径相对「软件包目录」，而 `setup\\aizip.png` 这一项按清单要求
    保留 `setup\\` 这一层（它同时是 [ui] icon 的值）。所以不能直接拿 dist
    当 --root（那里 png 是平放的），要摆一份带子目录的暂存目录。

    ── 为什么把安装包也放进 dist ──
    用户拿到的就是 dist：程序 + 安装包在一起，不必再去别处找。
    """
    manifest = os.path.join(ROOT, 'setup.ini')
    if not os.path.exists(manifest):
        print('  跳过安装包：缺少 ' + manifest)
        return False

    # 清单要的文件都在 dist 里备好了才打；缺一个就说明上游构建没跑完。
    required = ('AiZip.exe', 'AiZipKernel.dll', 'AiZipConfig.dll')
    missing = [name for name in required
               if not os.path.exists(os.path.join(dist, name))]
    if missing:
        print('  跳过安装包：dist 里缺少 ' + ', '.join(missing))
        return False

    stage = os.path.join(ROOT, '.stage', 'setup')
    if os.path.isdir(stage):
        shutil.rmtree(stage)
    os.makedirs(os.path.join(stage, 'setup'))
    for name in required:
        shutil.copy2(os.path.join(dist, name), os.path.join(stage, name))
    shutil.copy2(os.path.join(ROOT, 'setup', 'aizip.png'),
                 os.path.join(stage, 'setup', 'aizip.png'))
    shutil.copy2(manifest, os.path.join(stage, 'setup.ini'))

    output = os.path.join(dist, 'AiZipSetup.exe')
    command = [packer, '--root', stage, '--out', output]
    # 安装包自己的 exe 图标与程序图标一致，用户在资源管理器里一眼认得出。
    icon = os.path.join(ROOT, 'assets', 'aizip.ico')
    if os.path.exists(icon):
        command = command + ['--icon', icon]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        print('  打包安装包失败：')
        print(result.stdout)
        print(result.stderr)
        return False
    return True


def main():
    pcc = find_pcc()
    if pcc == '':
        print('找不到 pcc.exe。设 AIPY_PCC 环境变量，或先构建 AiPy。')
        return 2
    lib_dir = os.path.dirname(pcc)

    # 入口必须在仓库根（`assets/` 与它同级，见 pcc 的资源约定）。
    entry = os.path.join(ROOT, 'aizip.py')
    if not os.path.exists(entry):
        print('找不到入口脚本：' + entry)
        return 2

    dist = os.path.join(ROOT, 'dist')
    if os.path.isdir(dist):
        shutil.rmtree(dist)
    os.makedirs(dist)

    # ── 图标与版本信息 ──
    #
    # 交给 pcc 写进产物的 `.rsrc` 节：没有图标时，每个 AiPy 产物在任务栏与
    # 资源管理器里都是同一个通用 exe 图标，用户分不清哪个是哪个程序。
    #
    # 版本号是四段（`a.b.c.d`）——那是 Windows 的版本资源格式，少于四段
    # pcc 会明确报错而不是猜。
    icon = os.path.join(ROOT, 'assets', 'aizip.ico')
    command = [pcc, '--exe', entry, os.path.join(dist, 'AiZip.exe'),
               '--build-dir', lib_dir, '--lib-dir', lib_dir,
               '--version', '2.0.0.0', '--description', 'AiZip']
    if os.path.exists(icon):
        command = command + ['--icon', icon]
    exe = os.path.join(dist, 'AiZip.exe')
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        print('打包失败：')
        print(result.stdout)
        print(result.stderr)
        return 1

    # 内核 dll 必须与 exe 同目录：`os.dll.load("AiZipKernel")` 按 exe 目录找。
    source_dll = os.path.join(ROOT, 'build', 'AiZipKernel.dll')
    if not os.path.exists(source_dll):
        source_dll = os.path.join(ROOT, 'dist', 'AiZipKernel.dll')
    if not os.path.exists(source_dll):
        print('找不到 AiZipKernel.dll（先构建 kernel/）')
        return 1
    shutil.copy2(source_dll, os.path.join(dist, 'AiZipKernel.dll'))

    # ── 配置 dll：卸载入口 ──
    #
    # 安装器的卸载路径只能调 [config] module 的 `AiSetupConfigRemove`，
    # 而它最终起一个 `AiZip.exe --uninstall`。没有这个 dll，卸载时右键菜单
    # 与文件关联会留在注册表里。
    #
    # 失败只警告不中断：这个 dll 只影响「用安装器卸载」这一条路，而 exe
    # 本身（以及手动 `--uninstall`）仍然可用。为了让打包在没装 MSVC 的
    # 机器上也能跑，缺编译器时跳过它。
    if not build_config_dll(dist):
        print('提示：未能生成 AiZipConfig.dll（卸载入口），其余产物已就绪。')
    else:
        # 菜单文案是纯字符串计算，这里花一秒编个小探针跑一遍：等用户右键
        # 才发现「文案没改」的代价高得多。
        ok, detail = check_menu_model(find_vcvars(), find_config_abi())
        print('  右键菜单文案：' + ('ok' if ok else 'FAIL'))
        if not ok:
            print(detail)
            return 1
        # 文案对不代表点下去对。真的按外壳的方式调一次 InvokeCommand。
        ok, detail = check_menu_invoke(find_vcvars(), dist)
        print('  右键菜单动作：' + ('ok' if ok else 'FAIL'))
        if not ok:
            print(detail)
            return 1

    # ── 安装包 ──
    #
    # 用 AiInstaller 的打包器合成：清单 + dist 里的成品，产出一个自带安装器
    # 的 exe。打包器与 AiSetup.exe 并排放在 AiInstaller\dist\，所以它自己
    # 就能找到安装器本体，这里只给软件包目录与产物路径。
    #
    # 失败只警告不中断：dist 里的程序本身是可用的，安装包只是交付形态之一。
    packer = find_packer()
    if packer == '':
        print('提示：找不到 aiinstaller_pack.exe（先构建 AiInstaller），未生成安装包。')
    elif not build_setup(dist, packer):
        print('提示：未能生成 AiZipSetup.exe，其余产物已就绪。')

    print('dist:')
    for name in sorted(os.listdir(dist)):
        size = os.path.getsize(os.path.join(dist, name))
        print('  ' + name + '  ' + str(size) + ' bytes')
    return 0


sys.exit(main())

