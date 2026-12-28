"""构建 dist/：AiZip.exe + shellmenu.dll（+ 安装包）。

── dist/ 里放什么 ──
只放「拿到就能跑」的东西：

  AiZip.exe       打包好的程序（launcher + 脚本 + 六份布局 + 图标 + 7z 内核）
  shellmenu.dll   右键菜单组件（AiPy 自带的通用 COM），pcc 自动解到这里
  AiZipSetup.exe  成品安装包（AiInstaller 打的）

不放 `.pylib`：那些是 pcc 打包时用的输入，用户不需要（也不需要 pcc 本身）。

── 为什么没有 AiZipKernel.dll 了 ──

7-Zip 内核现在静态链在 exe 里（`archive7z` 系统库），所以交付形态从
「exe + 一个必须同目录的 dll」回到「一个 exe」。少一个文件不是目的，真正的
收益是「丢了那个 dll」这一类故障——它以前只会表现为「启动后什么包都打不开」，
而且安装器漏拷一次就中招。

── 为什么 exe 叫 AiZip.exe 而不是 aizip.exe ──
和其它 Windows 程序一样，看得出这是个应用。文件名也是右键菜单 AppPath 指向
的那个（`sys.executable()`），所以名字一旦改了，已经装好的菜单项会在下次
启动时自动覆盖。

── 为什么不再自己编一个配置 dll ──
右键菜单与文件关联全部走 AiZip 自己的 Python（`src/shellsetup.py`），DLL 只是
AiPy 自带的那份通用 COM 组件，由 `pcc --exe` 随载荷解出。安装器的系统集成
改写成清单里的 `[commands]` / `[uninstall]`，所以本工程一个 C++ 文件都没有。

用法：python build_dist.py
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = HERE


def find_pcc():
    from_env = os.environ.get('AIPY_PCC', '')
    if from_env and os.path.exists(from_env):
        return from_env
    # 当前 CMake 构建目录是 `AiPy/build`（`pcc.exe` 就在根下）；`build/demo`
    # 是更早的输出目录，只作为旧环境的兜底。放在它前面，否则会拿到一份
    # 没有本次 ui 改动的旧库，打出来的产物在运行期报「属性不存在」。
    for candidate in (
            os.path.join(ROOT, '..', 'AiPy', 'build', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'dist', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'build', 'demo', 'pcc.exe'),
    ):
        resolved = os.path.abspath(candidate)
        if os.path.exists(resolved):
            return resolved
    return ''


def find_packer():
    """找 AiInstaller 的打包器（`aiinstaller_pack.py`）。

    ── 为什么它是脚本、不是 exe ──
    AiInstaller 已经零 C++：打包器在构建机上跑，那里一定有解释器。所以这里
    找的是 `.py`，用当前解释器去调它——`subprocess` 直接执行 `.py` 会报
    `WinError 193`（不是有效的 Win32 应用程序）。
    """
    from_env = os.environ.get('AIINSTALLER_PACK', '')
    if from_env and os.path.exists(from_env):
        return from_env
    candidate = os.path.abspath(
        os.path.join(ROOT, '..', 'AiInstaller', 'dist', 'aiinstaller_pack.py'))
    return candidate if os.path.exists(candidate) else ''


def packer_command(packer, arguments):
    """拼出「用解释器跑打包脚本」的命令行。

    `packer` 已经是 `.py`（见 find_packer），所以前面要带上 `sys.executable`。
    写成单独一个函数而不是内联：以后打包器若真做成 exe，只改这一处。
    """
    if packer.lower().endswith('.py'):
        return [sys.executable, packer] + list(arguments)
    return [packer] + list(arguments)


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
    required = ('AiZip.exe', 'shellmenu.dll')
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
    arguments = ['--root', stage, '--out', output]
    # 安装包自己的 exe 图标与程序图标一致，用户在资源管理器里一眼认得出。
    icon = os.path.join(ROOT, 'assets', 'aizip.ico')
    if os.path.exists(icon):
        arguments = arguments + ['--icon', icon]
    result = subprocess.run(packer_command(packer, arguments),
                            capture_output=True, text=True,
                            encoding='utf-8', errors='replace')
    if result.returncode != 0:
        print('  打包安装包失败：')
        print(result.stdout)
        print(result.stderr)
        return False
    # ── 安装器要跟安装包放在一起吗 ──
    #
    # 不要。`AiSetup.exe` 是打包时用的**输入**，已经打进 `AiZipSetup.exe` 里
    # 了；把它也放进 dist 等于让用户多拿一个能装别的东西的通用安装器。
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
    # ── 清空 dist ──
    #
    # 以前这里要先把 `AiZipKernel.dll` 挪出去，因为 kernel/ 的 CMake 直接把
    # 产物写进 dist、而这里马上要 rmtree。内核静态链进来之后没有这个文件了，
    # 那一段也一起删掉——留着一个「为了保住一个不存在的文件」的步骤，下次
    # 读这段代码的人会以为内核还在外面。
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

    # ── 右键菜单组件：pcc 已经把它解到 exe 旁边 ──
    #
    # 以前这里要编一个 AiZipConfig.dll（配置 ABI + 菜单组件合一）。现在菜单
    # 组件是 AiPy 自带的通用那份（`os.shellmenu.register_component` 用它），
    # 由 `pcc --exe` 从 system.pylib 的载荷里解出来，落在 AiZip.exe 同级目录。
    # 所以这里只确认它在，不再编译任何东西。
    #
    # 缺了就是打包链路坏了（组件没进 system.pylib，或 pcc 版本太旧），必须
    # 报错而不是跳过：没有它，右键菜单整个不出现，而用户不会有任何提示。
    component = os.path.join(dist, 'shellmenu.dll')
    if not os.path.exists(component):
        print('找不到 shellmenu.dll：pcc 没有解出右键菜单组件。')
        print('  确认用的是新版 AiPy（system.pylib 里带 os.shellmenu 载荷）。')
        return 1
    print('  右键菜单组件：ok (%d bytes)' % os.path.getsize(component))

    # ── 安装包 ──
    #
    # 用 AiInstaller 的打包器合成：清单 + dist 里的成品，产出一个自带安装器
    # 的 exe。打包器是 Python 脚本（AiInstaller 零 C++），`--installer` 缺省
    # 指向 AiInstaller\build\AiSetup.exe，所以这里只给软件包目录与产物路径。
    #
    # 失败只警告不中断：dist 里的程序本身是可用的，安装包只是交付形态之一。
    packer = find_packer()
    if packer == '':
        print('提示：找不到 aiinstaller_pack.py（先构建 AiInstaller），未生成安装包。')
    elif not build_setup(dist, packer):
        print('提示：未能生成 AiZipSetup.exe，其余产物已就绪。')

    print('dist:')
    for name in sorted(os.listdir(dist)):
        size = os.path.getsize(os.path.join(dist, name))
        print('  ' + name + '  ' + str(size) + ' bytes')
    return 0


sys.exit(main())

