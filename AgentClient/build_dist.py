"""构建 dist/AgentClient.exe。

用法：
    python build_dist.py

优先使用 AIPY_PCC 环境变量；否则使用同级 AiPy/build/pcc.exe 或
AiPy/dist/pcc.exe。使用配套的 AiPy SDK 和本机 VS 2022 构建客户端扩展。
"""

import argparse
import os
from pathlib import Path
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


def build_native(pcc):
    """编译客户端自己的扩展，单独准备链接目录，不修改 AiPy 全局库。"""
    source = Path(HERE)
    sdk = source.parent / 'AiPy'
    build = source / 'build' / 'native'
    libs = build / 'lib'
    libs.mkdir(parents=True, exist_ok=True)
    runtime = Path(pcc).parent
    if (runtime / 'lib' / 'core.pylib').is_file():
        runtime = runtime / 'lib'
    for name in ('core.pylib', 'system.pylib', 'threading.pylib'):
        shutil.copy2(runtime / name, libs / name)
    subprocess.run(['cmake', '-S', str(source / 'src' / 'native'), '-B', str(build),
                    '-G', 'Visual Studio 17 2022', '-A', 'x64'], check=True)
    subprocess.run(['cmake', '--build', str(build), '--config', 'Release'], check=True)
    subprocess.run([sys.executable, str(sdk / 'tools' / 'pcc' / 'pack_pylib.py'),
                    '--module', 'agentui', '--library', str(build / 'Release' / 'agentui_pylib.lib'),
                    '--output', str(libs / 'agentui.pylib')], check=True)
    return str(build)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', default=os.path.join(HERE, 'dist', 'AgentClient.exe'))
    output = os.path.abspath(parser.parse_args().output)
    pcc = find_pcc()
    if pcc == '':
        print('找不到 pcc.exe。设 AIPY_PCC 环境变量，或先构建 AiPy。')
        return 2
    lib_dir = build_native(pcc)
    entry = os.path.join(HERE, 'agentclient.py')
    if not os.path.exists(entry):
        print('找不到入口脚本：' + entry)
        return 2

    dist = os.path.dirname(output)
    os.makedirs(dist, exist_ok=True)
    command = [
        pcc, '--exe', entry, output,
        '--build-dir', os.path.dirname(pcc), '--lib-dir', lib_dir,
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
    print(output, os.path.getsize(output), 'bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
