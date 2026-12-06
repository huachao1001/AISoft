#!/usr/bin/env python3
"""aiinstaller_pack：把清单与文件合成一个成品安装包。

用法::

    python aiinstaller_pack.py --root <软件包目录> --out <产物.exe>
                               [--manifest <setup.ini>] [--installer <AiSetup.exe>]
                               [--icon <icon.ico>] [--verbose]

── 为什么打包器是 Python 脚本、不是 exe ──

它在**构建机**上跑，那里一定有解释器（与 AiPy 自己「写包用 Python、读包用
C++」是同一条分工）。做成 exe 就得为它写一套 C++：压缩、PE 资源改写、尾部
拼接——那正是旧实现里 600 行的 `pack_main.cpp`。这一侧没有任何理由付那个
代价，而安装器那一侧（终端用户机器）仍然是单个 exe。

两个缺省值是为了「拿到源码树就能打包」：

    --installer  省掉时依次试**本脚本同目录**的 `build/AiSetup.exe` 与
                 `dist/AiSetup.exe`。前者是 `build.py` 的产物，后者是发布目录。
    --manifest   省掉时取 `<root>\\setup.ini`：软件包里的清单按惯例叫这个名字。

所以只写 `python aiinstaller_pack.py --root D:\\张三的软件 --out 张三Setup.exe`
就能出包。

── 产物长什么样 ──

    [安装器 exe][清单][逐文件压缩块…][AISETUP1 40B][资源区][资源头][字节码][索引]

数据插在资源区之前，不是文件末尾：末尾 16 字节是 AiPy 的尾部索引
（`AIPYAPP1` + 字节码长度），往里插东西等于把索引算错，安装器双击就报
「读不到自己的映像文件」。

── 为什么每个文件单独压一块 ──

整包压成一个流的话，解压要么一次性占满内存（几百 MB 的包直接失败），要么写
一个流式解压器。逐文件压缩让每个块独立解压：任何时刻内存里只有一个文件，
进度也能精确到文件。

── 压缩用 Windows 自带的 compressapi（XPRESS_HUFF）──

安装包要能拷到任何一台 Windows 上跑，不能要求用户装 zlib。而**安装器那一侧
解压用的正是 AiPy 的 `archive.decompress`**——同一个 API、同一个算法，两端
不必各自实现一份，也不必约定一个自研格式。
"""

import os
import struct
import sys

# ── 包格式常量 ──
#
# Trailer 全部小端，共 40 字节：
#
#   +0   magic "AISETUP1"（8）
#   +8   u32 格式版本
#   +12  u32 清单字节数
#   +16  u64 清单起点（文件绝对偏移）
#   +24  u64 载荷长度（全部压缩块）
#   +32  u64 文件数（校验用）
TRAILER_SIZE = 40
PACKAGE_MAGIC = b'AISETUP1'
FORMAT_VERSION = 2

# AiPy 尾部索引与资源头。定位规则见 AiPy 的 aipy/bytecode.h。
AIPY_TRAILER_SIZE = 16
AIPY_RESOURCE_HEADER_SIZE = 12
AIPY_MAGIC = b'AIPYAPP1'
AIPY_RESOURCE_MAGIC = b'AIPYRES1'

COMPRESS_ALGORITHM_XPRESS_HUFF = 0x0004


def die(message):
    sys.stderr.write(message + '\n')
    raise SystemExit(2)


# ── 压缩 ──

def make_compressor():
    """拿一个 compressapi 压块函数。失败返回 None（调用方退回「不压缩」）。

    ── 为什么压缩失败不算致命 ──

    清单里有 `packed=size` 的条目等价于「这一块没压缩」，安装器照常能解（它
    先看两个数字是否相等）。所以压缩器不可用时退化成「存原样」比整场失败好。
    """
    try:
        import ctypes
        from ctypes import wintypes
    except ImportError:
        return None

    try:
        cabinet = ctypes.WinDLL('cabinet', use_last_error=True)
    except OSError:
        return None

    cabinet.CreateCompressor.restype = wintypes.BOOL
    cabinet.CreateCompressor.argtypes = [wintypes.DWORD, ctypes.c_void_p,
                                          ctypes.POINTER(ctypes.c_void_p)]
    cabinet.Compress.restype = wintypes.BOOL
    cabinet.Compress.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                 ctypes.c_size_t, ctypes.c_void_p,
                                 ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
    cabinet.CloseCompressor.restype = wintypes.BOOL
    cabinet.CloseCompressor.argtypes = [ctypes.c_void_p]

    handle = ctypes.c_void_p()
    if not cabinet.CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, None,
                                    ctypes.byref(handle)):
        return None

    def compress_block(data):
        """压一块。返回压缩后的 bytes，失败返回 None。"""
        # ── 查上界这次调用故意返回 FALSE（ERROR_INSUFFICIENT_BUFFER）──
        #
        # 但需要的字节数已经写进 bound。把返回值当判据会得到「每个文件都压缩
        # 失败」——判据只能看 bound 是否为 0。
        bound = ctypes.c_size_t(0)
        cabinet.Compress(handle, data, len(data), None, 0, ctypes.byref(bound))
        if bound.value == 0:
            return None
        out = ctypes.create_string_buffer(bound.value)
        written = ctypes.c_size_t(0)
        if not cabinet.Compress(handle, data, len(data), out, bound.value,
                                ctypes.byref(written)):
            return None
        return out.raw[0:written.value]

    compress_block._handle = handle
    compress_block._close = cabinet.CloseCompressor
    return compress_block


# ── 清单 ──

def read_sections(text):
    """清单 → {段名小写: {键小写: 值}}。值里可以有 '='，只按第一个切。"""
    sections = {}
    current = ''
    # 记事本存的 UTF-8 带 BOM，它会粘在第一行开头，让 `[app]` 不被识别成段。
    if len(text) > 0 and text[0] == '\ufeff':
        text = text[1:]
    for raw in text.split('\n'):
        line = raw.strip()
        if line == '' or line[0] == ';' or line[0] == '#':
            continue
        if line[0] == '[':
            end = line.find(']')
            if end < 0:
                continue
            current = line[1:end].strip().lower()
            sections.setdefault(current, {})
            continue
        if current == '':
            continue
        eq = line.find('=')
        if eq < 0:
            continue
        key = line[0:eq].strip().lower()
        sections[current][key] = line[eq + 1:].strip()
    return sections


def file_entries(sections):
    """要打包的文件：按 `file.<n>` 下标排序，返回 [{path, install}]。

    打包器只保留 path / install 两个字段，offset/size/packed 由它自己算，
    然后重写整个 `[files]` 段——**源清单里那些字段会被丢弃**，因为它们是
    打包期才知道的。这样源清单永远只有路径，不会出现「手改了一个旧偏移量」
    这种没人能发现的错误。
    """
    if 'files' not in sections:
        return []
    paths = {}
    for key in sections['files']:
        if not key.startswith('file.'):
            continue
        rest = key[len('file.'):]
        dot = rest.find('.')
        if dot < 0:
            continue
        head = rest[0:dot]
        if not head.isdigit():
            continue
        if rest[dot + 1:] != 'path':
            continue
        paths[int(head)] = sections['files'][key]

    entries = []
    for index in sorted(paths.keys()):
        path = paths[index]
        if path == '':
            continue
        flag = sections['files'].get('file.' + str(index) + '.install', '1')
        entries.append({
            'path': path,
            'install': flag not in ('0', 'false', 'no'),
        })
    return entries


def rewrite_files_section(manifest_text, entries):
    """把 `[files]` 段整段换成「路径 + 打包器填好的偏移」。

    其余段落原样保留（注释、顺序、用户在 `[app]` 里写的说明都不动）。这样
    安装器读到的清单与源清单只差 `[files]` 那一段，排查时一眼能对上。
    """
    lines = manifest_text.split('\n')
    if len(lines) > 0 and lines[0].startswith('\ufeff'):
        lines[0] = lines[0][1:]

    kept = []
    inside_files = False
    for line in lines:
        stripped = line.strip()
        if stripped.startswith('['):
            inside_files = stripped.lower().startswith('[files]')
            if inside_files:
                # 丢掉整个旧段。新段最后由这里统一写。
                continue
        if inside_files:
            continue
        kept.append(line)

    # 去掉尾部空行，稍后统一补一个空行再写 [files]。
    while len(kept) > 0 and kept[-1].strip() == '':
        kept.pop()

    out = '\n'.join(kept)
    if out != '':
        out += '\n\n'
    out += '[files]\n'
    for index, entry in enumerate(entries):
        prefix = 'file.' + str(index) + '.'
        out += prefix + 'path=' + entry['path'] + '\n'
        out += prefix + 'offset=' + str(entry['offset']) + '\n'
        out += prefix + 'size=' + str(entry['size']) + '\n'
        out += prefix + 'packed=' + str(entry['packed']) + '\n'
        if not entry['install']:
            out += prefix + 'install=0\n'
    return out


# ── AiPy 产物定位 ──

def u64_at(data, offset):
    return struct.unpack_from('<Q', data, offset)[0]


def resource_region_bytes(image):
    """算出安装器数据该插入（也是它右边界）的位置，并把尾部整段交出去。

    返回 (插入点, 尾部字节)。不是 AiPy 产物时返回 (None, None)。
    """
    total = len(image)
    if total < AIPY_TRAILER_SIZE + AIPY_RESOURCE_HEADER_SIZE:
        return None, None
    last16 = image[total - AIPY_TRAILER_SIZE:]
    if last16[0:8] != AIPY_MAGIC:
        return None, None
    code_size = u64_at(last16, 8)
    if code_size == 0 or code_size > total - AIPY_TRAILER_SIZE:
        return None, None
    code_start = total - AIPY_TRAILER_SIZE - code_size

    insert_at = code_start
    if code_start >= AIPY_RESOURCE_HEADER_SIZE:
        header = image[code_start - AIPY_RESOURCE_HEADER_SIZE:code_start]
        if header[0:8] == AIPY_RESOURCE_MAGIC:
            region = struct.unpack_from('<I', header, 8)[0]
            if region == 0 or region > code_start - AIPY_RESOURCE_HEADER_SIZE:
                return None, None
            insert_at = code_start - AIPY_RESOURCE_HEADER_SIZE - region
    return insert_at, image[insert_at:]


# ── 资源区 ──

def put_u32(buffer, value):
    buffer.extend(struct.pack('<I', value))


def parse_resource_region(blob):
    """资源区 → [(名字 bytes, 内容 bytes)]。

    格式：u32 条目数 + (u32 名长 + 名, u32 数据长 + 数据) * n。
    """
    entries = []
    if len(blob) < 4:
        return entries
    count = struct.unpack_from('<I', blob, 0)[0]
    pos = 4
    for _ in range(count):
        if pos + 4 > len(blob):
            return entries
        name_len = struct.unpack_from('<I', blob, pos)[0]
        pos += 4
        name = blob[pos:pos + name_len]
        pos += name_len
        if pos + 4 > len(blob):
            return entries
        data_len = struct.unpack_from('<I', blob, pos)[0]
        pos += 4
        data = blob[pos:pos + data_len]
        pos += data_len
        entries.append((name, data))
    return entries


def add_resource(image, name, data):
    """往 AiPy 资源区里写一份资源（同名替换），返回新映像。

    `ui.icon()` 只从资源区取数据、不读磁盘，所以清单里的图标必须进这里。
    """
    insert_at, tail = resource_region_bytes(image)
    if insert_at is None:
        return None

    # 尾部 = [资源区][资源头][字节码][索引]；从字节码起点反推资源区。
    total = len(tail)
    code_size = u64_at(tail, total - AIPY_TRAILER_SIZE + 8)
    code_start = total - AIPY_TRAILER_SIZE - code_size
    entries = []
    if code_start >= AIPY_RESOURCE_HEADER_SIZE:
        header = tail[code_start - AIPY_RESOURCE_HEADER_SIZE:code_start]
        if header[0:8] == AIPY_RESOURCE_MAGIC:
            region_size = struct.unpack_from('<I', header, 8)[0]
            region_start = code_start - AIPY_RESOURCE_HEADER_SIZE - region_size
            entries = parse_resource_region(
                tail[region_start:region_start + region_size])
    else:
        code_start = total - AIPY_TRAILER_SIZE - code_size

    # 同名替换而不是追加：重复条目会让「改了一份但界面没变」取决于读取端
    # 先遇到哪一条。
    name_bytes = name.encode('utf-8') if isinstance(name, str) else name
    replaced = False
    for index in range(len(entries)):
        if entries[index][0] == name_bytes:
            entries[index] = (name_bytes, data)
            replaced = True
            break
    if not replaced:
        entries.append((name_bytes, data))

    region = bytearray()
    put_u32(region, len(entries))
    for entry_name, entry_data in entries:
        put_u32(region, len(entry_name))
        region.extend(entry_name)
        put_u32(region, len(entry_data))
        region.extend(entry_data)

    rebuilt = (bytes(region) + AIPY_RESOURCE_MAGIC
               + struct.pack('<I', len(region)) + tail[code_start:])
    return image[0:insert_at] + rebuilt


# ── PE 图标改写 ──

def apply_icon(exe_path, ico_path):
    """把 .ico 写进 PE 资源段。失败返回 False（不中断打包）。

    ── 为什么用 ctypes 而不是另写一个 exe ──

    `UpdateResource` 是 kernel32 的常规 API，ctypes 直接调就够了。旧实现把它
    写成一个 600 行的 C++ 打包器，里面大半是版本资源的手工字节拼接——那部分
    现在交给 `pcc --exe --icon`（它在链接期就写好了），这里只处理「清单指定的
    图标」这一件事。

    ── 顺序陷阱 ──

    `UpdateResource` 会按节表重写整个 PE 映像，追加在映像之后的字节码与索引
    整段丢失（实测 1235651 字节的文件变成 1206272，`AIPYAPP1` 索引也没了）。
    所以调用方必须先剪下尾巴、改完资源再接回去。
    """
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)

    try:
        with open(ico_path, 'rb') as handle:
            ico = handle.read()
    except OSError:
        sys.stderr.write('读不出图标：' + ico_path + '\n')
        return False
    if len(ico) < 6 or ico[0:2] != b'\x00\x00' or ico[2:4] != b'\x01\x00':
        sys.stderr.write('图标文件格式不对（需要 .ico）：' + ico_path + '\n')
        return False
    count = struct.unpack_from('<H', ico, 4)[0]
    if count == 0 or len(ico) < 6 + count * 16:
        sys.stderr.write('图标文件里没有图像：' + ico_path + '\n')
        return False

    images = []
    for index in range(count):
        base = 6 + index * 16
        width = ico[base + 0]
        height = ico[base + 1]
        color_count = ico[base + 2]
        planes = struct.unpack_from('<H', ico, base + 4)[0]
        bit_count = struct.unpack_from('<H', ico, base + 6)[0]
        size = struct.unpack_from('<I', ico, base + 8)[0]
        offset = struct.unpack_from('<I', ico, base + 12)[0]
        if offset + size > len(ico):
            sys.stderr.write('图标数据越界：' + ico_path + '\n')
            return False
        images.append((width, height, color_count, planes, bit_count,
                       ico[offset:offset + size]))

    # ── 64 位签名必须显式声明 ──
    #
    # ctypes 默认把整型返回值当 C 的 `int`（32 位），而 `BeginUpdateResourceW`
    # 返回 `HANDLE`（64 位指针）。不声明 `restype` 的话高 32 位被截掉，
    # `UpdateResourceW` 收到一个非法句柄、返回 0、整份图标静默不写——而
    # `EndUpdateResourceW` 还会「成功」提交一次空改动。
    kernel32.BeginUpdateResourceW.restype = wintypes.HANDLE
    kernel32.BeginUpdateResourceW.argtypes = [wintypes.LPCWSTR, wintypes.BOOL]
    kernel32.EndUpdateResourceW.restype = wintypes.BOOL
    kernel32.EndUpdateResourceW.argtypes = [wintypes.HANDLE, wintypes.BOOL]
    # 类型名与资源名都可能是「整数 ID」或「字符串」两种形态（MAKEINTRESOURCE）。
    # 用 c_void_p 收，两种都能传。
    kernel32.UpdateResourceW.restype = wintypes.BOOL
    kernel32.UpdateResourceW.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, wintypes.WORD,
        ctypes.c_void_p, wintypes.DWORD]
    kernel32.LoadLibraryExW.restype = wintypes.HMODULE
    kernel32.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE,
                                        wintypes.DWORD]
    kernel32.FreeLibrary.restype = wintypes.BOOL
    kernel32.FreeLibrary.argtypes = [wintypes.HMODULE]

    update = kernel32.BeginUpdateResourceW(exe_path, False)
    if not update:
        sys.stderr.write('无法打开资源句柄：' + exe_path + '\n')
        return False

    RT_ICON = 3
    RT_GROUP_ICON = 14
    lang = 0  # LANG_NEUTRAL | SUBLANG_NEUTRAL

    # 先清掉旧的图标组，避免同一份 exe 里残留上一版尺寸。
    old_groups = []

    def enum_callback(module, type_id, name, param):
        # 只有字符串名（高 16 位非 0）才需要逐个删；整数 ID 由下面覆盖。
        if (name or 0) >> 16 != 0:
            old_groups.append(name)
        return True

    callback_type = ctypes.WINFUNCTYPE(
        wintypes.BOOL, wintypes.HMODULE, ctypes.c_void_p,
        ctypes.c_void_p, ctypes.c_void_p)
    callback = callback_type(enum_callback)
    # ── `EnumResourceNamesW` 的 argtypes 也必须声明 ──
    #
    # 不声明时 ctypes 按 C `int` 转换实参，而第一个是 `HMODULE`（64 位指针），
    # 于是一调用就抛 `OverflowError: int too long to convert`。报错指向
    # `EnumResourceNamesW` 那一行，看起来像「句柄拿错了」，实际只是缺声明。
    kernel32.EnumResourceNamesW.restype = wintypes.BOOL
    kernel32.EnumResourceNamesW.argtypes = [
        wintypes.HMODULE, ctypes.c_void_p, callback_type, ctypes.c_void_p]
    module = kernel32.LoadLibraryExW(exe_path, None, 0x00000002)  # AS_DATAFILE
    if module:
        kernel32.EnumResourceNamesW(module, RT_GROUP_ICON, callback, None)
        kernel32.FreeLibrary(module)

    for name in old_groups:
        kernel32.UpdateResourceW(update, RT_GROUP_ICON, name, lang, None, 0)

    ok = True
    for index, image in enumerate(images):
        width, height, color_count, planes, bit_count, data = image
        # 资源 ID 用 c_void_p 包一层：`lpName` 是 MAKEINTRESOURCE 形态，
        # 整数 ID 就是「低 16 位是 ID、高 16 位为 0」。
        resource_id = ctypes.c_void_p(index + 1)
        buffer = ctypes.create_string_buffer(data, len(data))
        if not kernel32.UpdateResourceW(update, ctypes.c_void_p(RT_ICON),
                                        resource_id, lang, buffer, len(data)):
            ok = False
    if not ok:
        kernel32.EndUpdateResourceW(update, True)
        sys.stderr.write('写入图标资源失败：' + exe_path + '\n')
        return False

    # 图标组：一条目录项 + 每个图像的头部（数据由 RT_ICON 各自持有）。
    group = bytearray(6)
    struct.pack_into('<H', group, 2, 1)
    struct.pack_into('<H', group, 4, len(images))
    for index, image in enumerate(images):
        width, height, color_count, planes, bit_count, data = image
        group.append(width)
        group.append(height)
        group.append(color_count)
        group.append(0)
        group.extend(struct.pack('<H', planes))
        group.extend(struct.pack('<H', bit_count))
        group.extend(struct.pack('<I', len(data)))
        group.extend(struct.pack('<H', index + 1))
    group_buffer = ctypes.create_string_buffer(bytes(group), len(group))
    if not kernel32.UpdateResourceW(update, ctypes.c_void_p(RT_GROUP_ICON),
                                    ctypes.c_void_p(1), lang, group_buffer,
                                    len(group)):
        kernel32.EndUpdateResourceW(update, True)
        sys.stderr.write('写入图标组失败：' + exe_path + '\n')
        return False

    if not kernel32.EndUpdateResourceW(update, False):
        sys.stderr.write('提交图标资源失败：' + exe_path + '\n')
        return False
    return True


# ── 命令行 ──

def module_dir():
    """本程序所在的目录。给 `--installer` 兜底用。

    ── 为什么用 `__file__` 而不是 `sys.executable` ──

    本程序是 Python 脚本、由构建机上的解释器跑（与 AiPy 自己的 `.pylib` 打包
    同一分工：写包用 Python，读包在终端用户机器上用 C++）。`sys.executable`
    在那种情况下是 `python.exe`，它的目录与 `AiSetup.exe` 无关，兜底会指向
    一个不存在的地方。脚本位置才是「与它并排放着什么」的答案。
    """
    try:
        return os.path.dirname(os.path.abspath(__file__))
    except NameError:
        pass
    try:
        return os.path.dirname(os.path.abspath(sys.argv[0]))
    except Exception:
        return ''


def parse_options(argv):
    options = {'installer': '', 'manifest': '', 'root': '', 'out': '',
               'icon': '', 'verbose': False}
    index = 1
    while index < len(argv):
        argument = argv[index]
        if argument == '--verbose':
            options['verbose'] = True
            index += 1
            continue
        matched = False
        for name in ('installer', 'manifest', 'root', 'out', 'icon'):
            flag = '--' + name
            if argument == flag:
                if index + 1 >= len(argv):
                    die('参数缺少取值：' + flag)
                options[name] = argv[index + 1]
                index += 2
                matched = True
                break
            if argument.startswith(flag + '='):
                options[name] = argument[len(flag) + 1:]
                index += 1
                matched = True
                break
        if matched:
            continue
        die('未知参数：' + argument + '\n\n用法：\n'
            '  python aiinstaller_pack.py --root <软件包目录> --out <产物.exe>\n'
            '                              [--manifest <setup.ini>] '
            '[--installer <AiSetup.exe>] [--icon <icon.ico>] [--verbose]\n\n'
            '  --manifest  默认 <root>\\setup.ini\n'
            '  --installer 默认 <本脚本目录>\\build\\AiSetup.exe')

    if options['root'] == '' or options['out'] == '':
        die('缺少必需参数：--root --out\n'
            '  --root  软件包目录（里面的 setup.ini 与文件就是要装的东西）\n'
            '  --out   产物路径')

    # 缺省值只在这里补，两个都能省：知道软件在哪、源码树在哪，就能出包。
    if options['manifest'] == '':
        options['manifest'] = os.path.join(options['root'], 'setup.ini')
    if options['installer'] == '':
        base = module_dir()
        options['installer'] = os.path.join(base, 'build', 'AiSetup.exe')
        for candidate in (os.path.join(base, 'build', 'AiSetup.exe'),
                          os.path.join(base, 'dist', 'AiSetup.exe'),
                          os.path.join(base, 'AiSetup.exe')):
            if os.path.exists(candidate):
                options['installer'] = candidate
                break
    return options


# ── 主流程 ──

def main(argv):
    options = parse_options(argv)

    # 1. 读源清单。
    try:
        with open(options['manifest'], 'r', encoding='utf-8') as handle:
            manifest_text = handle.read()
    except OSError as error:
        die('读不出清单：%s（%s）' % (options['manifest'], error))

    sections = read_sections(manifest_text)
    entries = file_entries(sections)
    if not entries:
        die('清单里没有任何文件')

    # 2. 逐文件压缩。offset 相对载荷区起点，packed 是压缩后的字节数。
    compress_block = make_compressor()
    if compress_block is None:
        sys.stderr.write('警告：compressapi 不可用，载荷将不压缩\n')

    blocks = []
    offset = 0
    for entry in entries:
        source = os.path.join(options['root'],
                              entry['path'].replace('/', os.sep))
        try:
            with open(source, 'rb') as handle:
                raw = handle.read()
        except OSError as error:
            die('读不出待打包文件：%s（%s）' % (source, error))

        packed = None
        if compress_block is not None and len(raw) > 0:
            packed = compress_block(raw)
            # 压不动（压缩后更大）就直接存原样：安装器按 packed == size
            # 判断「这一块没压缩」。
            if packed is not None and len(packed) >= len(raw):
                packed = None
        if packed is None:
            packed = raw

        entry['offset'] = offset
        entry['size'] = len(raw)
        entry['packed'] = len(packed)
        offset += len(packed)
        blocks.append(packed)

        if options['verbose']:
            sys.stdout.write('  %s  %d → %d 字节\n'
                             % (entry['path'], len(raw), len(packed)))

    if compress_block is not None:
        compress_block._close(compress_block._handle)

    payload = bytearray()
    for packed in blocks:
        payload.extend(packed)
    payload_size = len(payload)

    # 3. 重写清单的 [files] 段（带上 offset/size/packed）。
    packed_manifest = rewrite_files_section(manifest_text, entries)
    manifest_bytes = packed_manifest.encode('utf-8')

    # 4. 读安装器。原件永远不动。
    try:
        with open(options['installer'], 'rb') as handle:
            image = bytearray(handle.read())
    except OSError as error:
        die('读不出安装器：%s（%s）' % (options['installer'], error))

    # 5. 先定位插入点，并把它右边整段（资源区 + 字节码 + 索引）**存下来**。
    #
    # ── 为什么必须存下来再改资源 ──
    #
    # 实测 `UpdateResource` 会按节表重写整个 PE 映像，追加在映像之后的字节码
    # 与索引整段丢失（1235651 字节的文件变成 1206272，`AIPYAPP1` 索引也没了）。
    # 而改图标又必须做，所以顺序是「剪下尾巴 → 改资源 → 接回尾巴」。
    insert_at, tail = resource_region_bytes(image)
    if insert_at is None:
        die('安装器不是 AiPy 打包产物（找不到 AIPYAPP1 索引）')

    # 6. 写一份产物、改图标、再把尾巴接回去。
    try:
        with open(options['out'], 'wb') as handle:
            handle.write(bytes(image))
    except OSError as error:
        die('写不出产物：%s（%s）' % (options['out'], error))

    resources_changed = False
    if options['icon'] != '':
        if apply_icon(options['out'], options['icon']):
            resources_changed = True
        else:
            sys.stderr.write('图标替换失败，继续生成安装包\n')

    if resources_changed:
        try:
            with open(options['out'], 'rb') as handle:
                image = bytearray(handle.read())
        except OSError as error:
            die('改完资源后读不回产物：%s（%s）' % (options['out'], error))
        # `UpdateResource` 把尾部丢掉了，接回去。
        image = image + tail
        insert_at, tail = resource_region_bytes(image)
        if insert_at is None:
            die('接回尾部后不再是有效的 AiPy 产物')
    else:
        # 没改资源就不必重读：那样还能省一次整文件拷贝，顺便让「没有图标」
        # 的产物与输入逐字节相同（除了后面追加的清单与载荷）。
        pass

    # 7. 清单指定的图标进资源区——`ui.icon()` 只从那里取。这一步只动追加区，
    #    不碰 PE 节表，所以放在接回尾巴之后是安全的。
    icon_relative = sections.get('ui', {}).get('icon', '')
    if icon_relative != '':
        icon_source = os.path.join(options['root'],
                                   icon_relative.replace('/', os.sep))
        try:
            with open(icon_source, 'rb') as handle:
                icon_bytes = handle.read()
        except OSError as error:
            die('读不出清单指定的图标：%s（%s）' % (icon_source, error))
        # 资源名 = 相对路径去掉扩展名（`setup/aizip.png` → `setup/aizip`）。
        stem = icon_relative
        dot = stem.rfind('.')
        if dot > 0:
            stem = stem[0:dot]
        updated = add_resource(bytes(image), stem, icon_bytes)
        if updated is None:
            die('无法把图标写进资源区')
        image = bytearray(updated)

    # 8. 资源区长度可能变了，重新定位插入点。
    insert_at, tail = resource_region_bytes(image)
    if insert_at is None:
        die('资源区改写后不再是有效的 AiPy 产物')

    # 9. 拼 [清单][载荷][Trailer]，插到资源区之前。
    manifest_start = insert_at
    block = bytearray()
    block.extend(manifest_bytes)
    block.extend(payload)
    block.extend(PACKAGE_MAGIC)
    block.extend(struct.pack('<I', FORMAT_VERSION))
    block.extend(struct.pack('<I', len(manifest_bytes)))
    block.extend(struct.pack('<Q', manifest_start))
    block.extend(struct.pack('<Q', payload_size))
    block.extend(struct.pack('<Q', len(entries)))

    image = image[0:insert_at] + block + image[insert_at:]

    try:
        with open(options['out'], 'wb') as handle:
            handle.write(bytes(image))
    except OSError as error:
        die('写不出产物：%s（%s）' % (options['out'], error))

    if options['verbose']:
        sys.stdout.write('已生成 %s（%d 字节，%d 个文件）\n'
                         % (options['out'], len(image), len(entries)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
