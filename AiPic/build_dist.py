"""构建 dist/：AiPic.exe。

── dist/ 里放什么 ──
只放「拿到就能跑」的那一个 exe。不放 `.pylib`：那些是 pcc 打包时用的
输入，用户不需要（也不需要 pcc 本身）。

── 前提：AiPy 必须检出在本工程的同级目录 ──
`pcc --exe` 需要 `image.pylib` 与 `system.pylib`（里面有 `ui`）。找不到时
打包会直接报缺哪个库，不会退化成「能打开窗口、什么图都解不开」——那种
失败在运行期才暴露，而且看起来像产品本身的缺陷。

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
    # 构建目录优先于 dist：开发时改完 AiPy 直接重打，不用先跑发布拷贝。
    for candidate in (
            os.path.join(ROOT, '..', 'AiPy', 'build', 'demo', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'dist', 'pcc.exe'),
    ):
        resolved = os.path.abspath(candidate)
        if os.path.exists(resolved):
            return resolved
    return ''


def main():
    pcc = find_pcc()
    if pcc == '':
        print('找不到 pcc.exe。设 AIPY_PCC 环境变量，或先构建 AiPy。')
        return 2
    # 库与 pcc 在同一目录：build/demo 里 pcc.exe 与 *.pylib 并排放。
    lib_dir = os.path.dirname(pcc)

    entry = os.path.join(ROOT, 'aipic.py')
    if not os.path.exists(entry):
        print('找不到入口脚本：' + entry)
        return 2

    # ── 入口必须在仓库根 ──
    #
    # pcc 的资源根固定为「入口脚本所在目录的 assets/」，所以入口与 assets
    # 必须同级。把入口挪进 src/ 会让产物打包成功、但一个布局都收不到——
    # 那种失败是静默的（运行时才报「产物里没有这个布局」）。
    dist = os.path.join(ROOT, 'dist')
    if os.path.isdir(dist):
        shutil.rmtree(dist)
    os.makedirs(dist)

    command = [pcc, '--exe', entry, os.path.join(dist, 'AiPic.exe'),
               '--build-dir', lib_dir, '--lib-dir', lib_dir,
               '--icon', os.path.join(ROOT, 'assets', 'aipic.ico'),
               '--version', '1.0.0.0',
               '--description', 'AiPic（AiPy 版看图工具）']
    result = subprocess.run(command, capture_output=True, text=True,
                            encoding='utf-8', errors='replace')
    if result.returncode != 0:
        print('打包失败：')
        print(result.stdout)
        print(result.stderr)
        return 1

    print(result.stdout.strip())
    print('dist:')
    for name in sorted(os.listdir(dist)):
        size = os.path.getsize(os.path.join(dist, name))
        print('  ' + name + '  ' + str(size) + ' bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
