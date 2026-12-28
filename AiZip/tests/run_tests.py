"""构建并运行 AiZip 的全部自检。

── 为什么测试脚本不能就地打包 ──
`pcc` 的两件事都相对**入口脚本所在目录**解析（`shell/cli.cpp`）：

  baseDir = dirName(入口)          → `import src.main` 找 `baseDir/src/main.py`
  assets  = baseDir/assets         → `ui.load("layouts/main")` 找 `baseDir/assets/...`

测试脚本在 `tests/` 下，就地打包会找不到 `src/` 与 `assets/`。所以这里把
脚本复制到 `build/stage/`，那儿用目录联接指回 `src/` 与 `assets/`——不复制
一份代码，改完立刻生效。

── 为什么是这个顺序 ──
先造暂存区、再逐个打包、再逐个跑。任何一步失败都记下来继续跑完，
最后汇总——中途退出会让「后面那几个是不是也坏了」变成未知。
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# 要跑的自检：(脚本名, 需要的额外文件)
#
# `fixture_only` 表示这份自检自己造夹具，不需要预置文件。
SELFTESTS = (
    'selftest_util',
    'selftest_launch',
    'selftest_main',
    'selftest_dialogs',
    'selftest_instance',
    'selftest_edit',
    'selftest_dragout',
    'selftest_iconcolor',
    'selftest_iconsize',
    'selftest_layout',
    'selftest_buttons',
    'selftest_open_large',
    'selftest_open_magic',
    'selftest_codepage',
    'selftest_startup',
    'selftest_toolbar_icons',
    'selftest_show',
    # selftest_shell 会真的写注册表并卸载，默认不跑——见 --shell。
)

# 需要预先造夹具的自检：名字 → 造夹具的函数。
#
# `selftest_iconcolor` 要一个「某个像素到底该是什么颜色」的真值，而本语言
# 没有 zlib、解不了 PNG。所以真值在这里用 CPython 的 zlib 解出来写成文件，
# 由那份自检读它再与 `ui.icon()` 的读数比。
NEEDS_FIXTURE = ('selftest_iconcolor', 'selftest_codepage')


def make_codepage_fixture(stage):
    """造两份「条目名编码不同」的 zip，外加期望名字。

    ── 为什么用 struct 手工拼 ──
    `zipfile` 写出来的名字总是带 flag 0x800（UTF-8 标志），而这里要验的恰恰
    是**没有标志**时怎么解。手工写中央目录与本地目录头，就能精确控制
    「字节是什么编码」与「标志位有没有」这两件事。

    ── 为什么必须两份 ──
    只测 GBK 会诱导出一个「一律按 936 解」的错误修法——那对这份夹具是绿的，
    却把开了 UTF-8 Beta 的 Windows 资源管理器压出来的包弄坏。两份一起才能
    钉住「按坏字符数择优选代码页」这个正确行为。
    """
    import struct
    import zlib

    root = os.path.join(stage, 'fixture_codepage')
    if not os.path.isdir(root):
        os.makedirs(root)

    names = ('中文文件名.txt', '测试目录/内部文件.txt')

    def write_zip(path, encoding, utf8_flag):
        payloads = [('hello ' + name).encode('utf-8') for name in names]
        local = b''
        central = b''
        offset = 0
        for name, body in zip(names, payloads):
            raw = name.encode(encoding)
            crc = zlib.crc32(body) & 0xFFFFFFFF
            header = struct.pack('<IHHHHHIIIHH', 0x04034b50, 20, utf8_flag, 0, 0, 0,
                                 crc, len(body), len(body), len(raw), 0)
            local = local + header + raw + body
            entry = struct.pack('<IHHHHHHIIIHHHHHII', 0x02014b50, 20, 20, utf8_flag,
                                0, 0, 0, crc, len(body), len(body), len(raw), 0,
                                0, 0, 0, 0, offset)
            central = central + entry + raw
            offset = offset + len(header) + len(raw) + len(body)
        end = struct.pack('<IHHHHIIH', 0x06054b50, 0, 0, len(names), len(names),
                          len(central), len(local), 0)
        handle = open(path, 'wb')
        handle.write(local + central + end)
        handle.close()

    # GBK 字节、无标志：WinRAR / 旧工具 / 老系统的包就是这个样子。
    write_zip(os.path.join(root, 'gbk.zip'), 'gbk', 0)
    # UTF-8 字节、无标志：开了「UTF-8 Beta」的 Windows 资源管理器压出来就是这样。
    write_zip(os.path.join(root, 'utf8_nomark.zip'), 'utf-8', 0)
    print('  [fixture] codepage: gbk.zip / utf8_nomark.zip')
    return True


def make_icon_pixel_fixture(stage):
    """把 assets/aizip.ico 里某个像素的真值写进 stage。

    ── 为什么解 ico 而不是 png ──
    被测图标就是 `aizip.ico`（产物要用的那张），所以真值必须来自同一份
    文件。

    ── 为什么 ico 里的图要当 PNG 解 ──
    Vista 之后的 `.ico` 允许每张图存成**完整 PNG**（不是 DIB）。这个文件
    正是那样：目录项里位深写 32、数据却是 `\\x89PNG` 开头。用 DIB 的方式
    去读会得到一个天文数字的宽高，然后越界——症状是「解出来的像素全是
    垃圾」，而文件本身完全正常。

    ── 选点规则 ──
    挑一个**完全不透明且三个通道不全相等**的像素。全相等时红蓝互换也看
    不出来（灰度值在任何通道顺序下都一样），那样就验不到这件事。
    """
    import struct
    import zlib

    icon_path = os.path.join(ROOT, 'assets', 'aizip.ico')
    with open(icon_path, 'rb') as handle:
        data = handle.read()
    if len(data) < 6 or struct.unpack('<H', data[2:4])[0] != 1:
        print('  [fixture] aizip.ico is not an icon file')
        return False
    count = struct.unpack('<H', data[4:6])[0]
    if count == 0:
        print('  [fixture] aizip.ico has no images')
        return False

    entries = []
    for i in range(count):
        at = 6 + i * 16
        entries.append(struct.unpack('<BBBBHHII', data[at:at + 16]))

    # ── 取**最大**的那一帧 ──
    #
    # 这与 `loadImage` 的选择一致（它按面积挑最大帧，否则窗口图标就是拿
    # 16×16 放大出来的）。两边必须用同一条规则，否则真值与读数会指向
    # 不同的图，坐标对不上。
    best = None
    best_area = 0
    for entry in entries:
        width, height, _, _, _, bit_count, size, offset = entry
        if offset + size > len(data):
            continue
        blob = data[offset:offset + size]
        if len(blob) < 8 or blob[0:8] != b'\x89PNG\r\n\x1a\n':
            continue
        # 目录项里 0 表示 256。
        real_w = width if width != 0 else 256
        real_h = height if height != 0 else 256
        area = real_w * real_h
        if area > best_area:
            best_area = area
            best = blob
    if best is None:
        print('  [fixture] no usable PNG image in aizip.ico')
        return False

    found = _pixel_from_png(best)
    if found is None:
        print('  [fixture] no opaque non-gray pixel in the largest frame')
        return False
    path = os.path.join(stage, 'fixture_pixel.txt')
    with open(path, 'w') as handle:
        handle.write(str(found[0]) + ',' + str(found[1]) + ',' +
                     str(found[2]) + ',' + str(found[3]) + ',' +
                     str(found[4]) + ',' + str(found[5]))
    print('  [fixture] %dx%d pixel %d,%d = %d,%d,%d,%d' %
          (found[6], found[7], found[0], found[1], found[2], found[3],
           found[4], found[5]))
    return True


def _pixel_from_png(blob):
    """从一张 PNG 里找一个「不透明且非灰度」的像素。

    返回 (x, y, R, G, B, A, width, height)，找不到返回 None。
    只支持 8 位 RGBA（`.ico` 里的 PNG 就是这个格式）。
    """
    import struct
    import zlib

    at = 8
    idat = b''
    width = height = depth = color_type = 0
    while at < len(blob):
        length = struct.unpack('>I', blob[at:at + 4])[0]
        tag = blob[at + 4:at + 8]
        body = blob[at + 8:at + 8 + length]
        if tag == b'IHDR':
            width, height, depth, color_type = struct.unpack('>IIBB', body[:10])
        elif tag == b'IDAT':
            idat += body
        at += 12 + length
    if depth != 8 or color_type != 6 or width == 0 or height == 0:
        return None

    raw = zlib.decompress(idat)
    stride = width * 4
    previous = bytearray(stride)
    rows = []
    pos = 0
    for _ in range(height):
        kind = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = previous[i]
            c = previous[i - 4] if i >= 4 else 0
            if kind == 1:
                line[i] = (line[i] + a) & 0xFF
            elif kind == 2:
                line[i] = (line[i] + b) & 0xFF
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xFF
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                if pa <= pb and pa <= pc:
                    predicted = a
                elif pb <= pc:
                    predicted = b
                else:
                    predicted = c
                line[i] = (line[i] + predicted) & 0xFF
        rows.append(bytes(line))
        previous = line

    for y in range(height):
        for x in range(width):
            base = x * 4
            red = rows[y][base]
            green = rows[y][base + 1]
            blue = rows[y][base + 2]
            alpha = rows[y][base + 3]
            if alpha != 255:
                continue
            if red == green and green == blue:
                continue
            return (x, y, red, green, blue, alpha, width, height)
    return None

# 会改注册表的：单独开关，因为它会在用户机器上留下痕迹（虽然会卸载）。
SHELL_TESTS = ('selftest_shell',)


def find_pcc():
    """找 pcc.exe。先看环境变量，再猜构建目录。"""
    from_env = os.environ.get('AIPY_PCC', '')
    if from_env and os.path.exists(from_env):
        return from_env
    # 当前 CMake 构建目录是 `AiPy/build`；`build/demo` 是更早的输出目录，
    # 只作兜底。放前面会拿到旧 `pcc` 与旧 `system.pylib`，症状是测试产物
    # 在运行期报「新加的属性不存在」——看起来像代码没生效。
    for candidate in (
            os.path.join(ROOT, '..', 'AiPy', 'build', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'dist', 'pcc.exe'),
            os.path.join(ROOT, '..', 'AiPy', 'build', 'demo', 'pcc.exe'),
    ):
        resolved = os.path.abspath(candidate)
        if os.path.exists(resolved):
            return resolved
    return ''


def find_lib_dir(pcc):
    """pcc 旁边的库目录（core.pylib / system.pylib 在那儿）。"""
    return os.path.dirname(pcc)


def ensure_stage(stage):
    """建暂存区，用目录联接指回 src / assets。

    ── 为什么是联接而不是复制 ──
    复制一份 `src/` 意味着「改了代码但测试跑的是旧副本」——那种失败最难查，
    因为它看起来像「改动没生效」。联接让两边永远是同一份。

    ── 为什么清空内容而不是删掉根目录 ──
    目录联接在 Windows 上不是普通目录：`rmtree` 会顺着联接把**真实源码**
    一起删（旧版 CPython 的行为），而某些常驻 shell 又把 cwd 留在这里，
    于是连根目录本身也删不掉。所以只清空内容、留着根，既安全又总能成功。
    """
    if not os.path.isdir(stage):
        os.makedirs(stage)
    else:
        for name in os.listdir(stage):
            target = os.path.join(stage, name)
            # 联接必须先 `rmdir` 摘掉链接本身，不能递归进去。
            subprocess.run(['cmd', '/c', 'rmdir', target], capture_output=True)
            if os.path.isdir(target):
                shutil.rmtree(target, ignore_errors=True)
            elif os.path.exists(target):
                try:
                    os.remove(target)
                except OSError:
                    pass
    for name in ('src', 'assets'):
        source = os.path.join(ROOT, name)
        link = os.path.join(stage, name)
        # Windows 的目录联接不需要管理员权限，符号链接需要。
        result = subprocess.run(['cmd', '/c', 'mklink', '/J', link, source],
                                capture_output=True, text=True)
        if result.returncode != 0:
            # 退路：直接复制（慢，但能用）。
            shutil.copytree(source, link)
    # ── 这里不再拷 AiZipKernel.dll ──
    #
    # 7-Zip 内核静态链在产物里（`archive7z` 系统库），所以产物在 stage 里
    # 跑时不需要任何同目录的 dll。留着那一步的症状反而更糟：文件早就不存在，
    # `if os.path.exists` 每次都跳过，而读代码的人会以为「某个测试还依赖它」。


def build_one(pcc, lib_dir, stage, name):
    """把一个自检打包成 exe。返回 (exe 路径, 错误文本)。"""
    script = os.path.join(ROOT, 'tests', name + '.py')
    if not os.path.exists(script):
        return ('', 'missing script: ' + script)
    staged = os.path.join(stage, name + '.py')
    shutil.copy2(script, staged)
    exe = os.path.join(stage, name + '.exe')
    result = subprocess.run(
        [pcc, '--exe', staged, exe, '--build-dir', lib_dir, '--lib-dir', lib_dir],
        capture_output=True, text=True)
    if result.returncode != 0:
        return ('', (result.stdout + result.stderr).strip())
    return (exe, '')


def run_one(exe, timeout):
    """跑一个产物，返回 (是否通过, 输出)。"""
    try:
        result = subprocess.run([exe], capture_output=True, text=True,
                                timeout=timeout, cwd=os.path.dirname(exe))
    except subprocess.TimeoutExpired:
        return (False, 'TIMEOUT after ' + str(timeout) + 's')
    output = result.stdout + result.stderr
    failed = result.returncode != 0
    if 'FAIL' in output:
        failed = True
    return (not failed, output)


def main(argv):
    want_shell = '--shell' in argv
    pcc = find_pcc()
    if pcc == '':
        print('找不到 pcc.exe。设 AIPY_PCC 环境变量，或先构建 AiPy。')
        return 2
    lib_dir = find_lib_dir(pcc)
    stage = os.path.join(ROOT, 'build', 'stage')
    ensure_stage(stage)

    names = list(SELFTESTS)
    if want_shell:
        names = names + list(SHELL_TESTS)

    # 夹具要在打包**之前**就位：资源在打包期收，而截图真值是运行时读的文件。
    # 只有 iconcolor 需要——它要一张对得上的 PNG 真值。
    if 'selftest_iconcolor' in names:
        make_icon_pixel_fixture(stage)
    if 'selftest_codepage' in names:
        make_codepage_fixture(stage)

    results = []
    for name in names:
        exe, error = build_one(pcc, lib_dir, stage, name)
        if exe == '':
            results.append((name, False, 'BUILD FAILED\n' + error))
            print('[build-fail] ' + name)
            continue
        passed, output = run_one(exe, 300)
        results.append((name, passed, output))
        print(('[' + ('ok' if passed else 'FAIL') + '] ') + name)

    print('')
    failures = 0
    for name, passed, output in results:
        if passed:
            continue
        failures = failures + 1
        print('=== ' + name + ' ===')
        for line in output.splitlines():
            if 'FAIL' in line or 'error' in line.lower():
                print('  ' + line.strip())
    print('')
    print(str(len(results) - failures) + '/' + str(len(results)) + ' passed')
    return 0 if failures == 0 else 1


sys.exit(main(sys.argv))
