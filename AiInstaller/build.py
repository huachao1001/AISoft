#!/usr/bin/env python3
"""build.py：把 app/install.py 打成 AiSetup.exe（通用安装器）。

用法::

    python build.py [--pcc <pcc.exe>] [--out <AiSetup.exe>]

    --pcc  省略时依次试 $AIPY_PCC、../AiPy/build/pcc.exe、../AiPy/dist/pcc.exe
    --out  省略时写 build/AiSetup.exe

── 为什么只有一个构建步骤 ──

安装器的全部逻辑都在 `app/install.py` 里，界面是 `app/assets/setup.xml`。
`pcc --exe` 会把脚本编成字节码、把 `assets/` 里的布局编成二进制、再连同
用到的 pylib 一起链成单个 exe。所以这里没什么可编的——没有 C++、没有 CMake、
没有链接脚本。

── 为什么这脚本属于仓库、产物不属于 ──

`build/` 与 `dist/` 都被 `.gitignore` 忽略。安装器 exe 是派生物：改了一行
脚本就该重新打一次，而提交一个 1.2 MB 的二进制只会让 diff 变成噪声。
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def find_pcc():
    from_env = os.environ.get('AIPY_PCC', '')
    if from_env != '' and os.path.exists(from_env):
        return from_env
    for candidate in (os.path.join(HERE, '..', 'AiPy', 'build', 'pcc.exe'),
                      os.path.join(HERE, '..', 'AiPy', 'dist', 'pcc.exe')):
        resolved = os.path.abspath(candidate)
        if os.path.exists(resolved):
            return resolved
    return ''


def main(argv):
    pcc = find_pcc()
    out = os.path.join(HERE, 'build', 'AiSetup.exe')
    index = 1
    while index < len(argv):
        argument = argv[index]
        if argument == '--pcc' and index + 1 < len(argv):
            pcc = argv[index + 1]
            index += 2
            continue
        if argument == '--out' and index + 1 < len(argv):
            out = argv[index + 1]
            index += 2
            continue
        sys.stderr.write('未知参数：' + argument + '\n'
                         '  python build.py [--pcc <pcc.exe>] [--out <AiSetup.exe>]\n')
        return 2

    if pcc == '' or not os.path.exists(pcc):
        sys.stderr.write('找不到 pcc.exe。设 AIPY_PCC 环境变量，或先构建 AiPy。\n')
        return 2

    # `--build-dir` 与 `--lib-dir` 是同一个目录：pcc 在那里面找 .pylib。
    lib_dir = os.path.dirname(os.path.abspath(pcc))
    entry = os.path.join(HERE, 'app', 'install.py')
    if not os.path.exists(entry):
        sys.stderr.write('找不到入口脚本：' + entry + '\n')
        return 2

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    command = [pcc, '--exe', entry, out, '--build-dir', lib_dir,
               '--lib-dir', lib_dir]
    result = subprocess.run(command, capture_output=True, text=True,
                            encoding='utf-8', errors='replace')
    if result.stdout:
        sys.stdout.write(result.stdout)
    if result.returncode != 0:
        sys.stderr.write(result.stderr)
        return result.returncode

    # 发布形态：把打包器与安装器并排放进 dist/。打包器是脚本，拷过去即可
    # ——它没有编译产物，而「两个东西在一起」才是用户拿到 dist 时的用法。
    dist = os.path.join(HERE, 'dist')
    os.makedirs(dist, exist_ok=True)
    shutil.copy2(out, os.path.join(dist, 'AiSetup.exe'))
    shutil.copy2(os.path.join(HERE, 'pack.py'),
                 os.path.join(dist, 'aiinstaller_pack.py'))
    sys.stdout.write('已发布 dist/AiSetup.exe 与 dist/aiinstaller_pack.py\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
