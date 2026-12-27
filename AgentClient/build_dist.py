"""构建 dist/AgentClient.exe。

用法：
    python build_dist.py

优先使用 AIPY_PCC 环境变量；否则使用同级 AiPy/build/pcc.exe 或
AiPy/dist/pcc.exe。pcc 同目录下的 *.pylib 会作为 --build-dir / --lib-dir。
"""

import os
import shutil
import subprocess
import sys


HERE = os.path.dirname(os.path.abspath(__file__))


def find_pcc():
    from_env = os.environ.get('AIPY_PCC', '')
    if from_env and os.path.exists(from_env):
        return from_env
    for candidate in (
            os.path.join(HERE, '..', 'AiPy', 'build', 'pcc.exe'),
            os.path.join(HERE, '..', 'AiPy', 'dist', 'pcc.exe'),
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
    lib_dir = os.path.dirname(pcc)
    entry = os.path.join(HERE, 'agentclient.py')
    if not os.path.exists(entry):
        print('找不到入口脚本：' + entry)
        return 2

    dist = os.path.join(HERE, 'dist')
    if os.path.isdir(dist):
        shutil.rmtree(dist)
    os.makedirs(dist)

    command = [
        pcc, '--exe', entry, os.path.join(dist, 'AgentClient.exe'),
        '--build-dir', lib_dir, '--lib-dir', lib_dir,
        '--icon', os.path.join(HERE, 'assets', 'images', 'agentclient.ico'),
        '--version', '1.0.0.0',
        '--description', 'AgentClient（AiPy 微信风格桌面客户端）',
    ]
    result = subprocess.run(
        command, capture_output=True, text=True, encoding='utf-8',
        errors='replace')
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
