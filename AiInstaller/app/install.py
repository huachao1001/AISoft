# 通用安装器。
#
# ── 它一共只做四件事 ──
#
#   1. 从自己末尾拆出清单与载荷
#   2. 把载荷里的文件解到安装目录
#   3. 按清单的 `[commands]` 执行系统集成（右键菜单、文件关联……）
#   4. 生成卸载工具：它是本程序的副本 + 同一份清单
#
# 应用私有的一切（注册表路径、COM 组件、要挂到哪些对象）都在清单的命令行里。
# 安装器不认识任何一条命令的含义，只负责展开 `${dir}` / `${root}` 再执行。
import archive
import os
import os.path
import os.filedialog
import os.registry
import sys
import threading
import ui

# 清单里的一切。键名统一小写。
APP = {}
UI = {}
COMMANDS = []
UNINSTALL_COMMANDS = []
FILES = []

MANIFEST_TEXT = ''
# 载荷在产物里的绝对偏移与长度，来自 `AISETUP1` 尾部。
PAYLOAD_OFFSET = 0
PAYLOAD_SIZE = 0
FILE_COUNT = 0
# 清单起点，以及 AiPy 打包区（资源区 + 字节码 + 索引）的起点。
MANIFEST_START = 0
BUNDLE_START = 0

WIN = None
ROOT = None
PAGES = {}
TARGET_DIR = ''
SCOPE_ALL = False
WORKING = False
TASK_KIND = 'install'

PROGRESS_VALUE = 0.0
PROGRESS_TEXT = ''
RESULT_OK = True
RESULT_MESSAGE = ''
RESULT_DONE = False

# 卸载项在注册表里的相对路径。键名用显示名：同一程序只该有一个入口。
UNINSTALL_KEY = 'Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\'


# ── 安装包读取 ──
#
# 布局（从右往左读）：
#
#   [... PE 映像 ...][清单][载荷][AISETUP1 40B][资源区][资源头 12B][字节码][AIPYAPP1 16B]
#
# ── 为什么 trailer 不在文件末尾 ──
#
# 末尾 16 字节是 AiPy 自己的索引（字节码长度），它的位置不能动。安装器数据
# 插在资源区之前，所以 trailer 紧贴在**资源区起点之前**——也就是「AiPy 打包
# 区（资源区 + 字节码 + 索引）的起点」再往前 40 字节。
#
# 所以定位顺序是：先按 AIPYAPP1 算出 bundleStart，再往回 40 字节读 AISETUP1。

AIPY_TRAILER_SIZE = 16
AIPY_RESOURCE_HEADER_SIZE = 12
PACKAGE_TRAILER_SIZE = 40


def u64_at_offset(data, offset):
    """从 bytes 里读一个小端 64 位整数。

    ── 为什么手工拆 ──

    AiPy 没有 `int.from_bytes`、也没有 `struct`。而 `bytes` 支持下标取到
    int（`data[i]` 是 0..255），拼起来就是同一个数。
    """
    value = 0
    shift = 0
    while shift < 64:
        value = value | (data[offset + (shift >> 3)] << shift)
        shift += 8
    return value


def u32_at_offset(data, offset):
    value = 0
    shift = 0
    while shift < 32:
        value = value | (data[offset + (shift >> 3)] << shift)
        shift += 8
    return value


def read_tail(path):
    """读安装包的 `AISETUP1` 尾部。不是安装包时返回 None。"""
    try:
        size = os.path.getsize(path)
    except OSError:
        return None
    if size < PACKAGE_TRAILER_SIZE:
        return None
    handle = open(path, 'rb')
    if handle is None:
        return None
    # 先读整份文件末尾那 16 字节，算出 AiPy 打包区起点。
    handle.seek(size - AIPY_TRAILER_SIZE)
    last16 = handle.read(AIPY_TRAILER_SIZE)
    if len(last16) < AIPY_TRAILER_SIZE or last16[0:8] != b'AIPYAPP1':
        handle.close()
        return None
    code_size = u64_at_offset(last16, 8)
    if code_size == 0 or code_size > size - AIPY_TRAILER_SIZE:
        handle.close()
        return None
    code_start = size - AIPY_TRAILER_SIZE - code_size

    # 资源头在字节码前面 12 字节。
    bundle_start = code_start
    if code_start >= AIPY_RESOURCE_HEADER_SIZE:
        handle.seek(code_start - AIPY_RESOURCE_HEADER_SIZE)
        header = handle.read(AIPY_RESOURCE_HEADER_SIZE)
        if len(header) == AIPY_RESOURCE_HEADER_SIZE and header[0:8] == b'AIPYRES1':
            region = u32_at_offset(header, 8)
            if region > 0 and region <= code_start - AIPY_RESOURCE_HEADER_SIZE:
                bundle_start = code_start - AIPY_RESOURCE_HEADER_SIZE - region

    # trailer 紧贴在 bundle 起点之前。
    if bundle_start < PACKAGE_TRAILER_SIZE:
        handle.close()
        return None
    handle.seek(bundle_start - PACKAGE_TRAILER_SIZE)
    tail = handle.read(PACKAGE_TRAILER_SIZE)
    handle.close()
    if len(tail) < PACKAGE_TRAILER_SIZE or tail[0:8] != b'AISETUP1':
        return None

    manifest_size = u32_at_offset(tail, 12)
    manifest_start = u64_at_offset(tail, 16)
    payload_size = u64_at_offset(tail, 24)
    file_count = u64_at_offset(tail, 32)
    # 数据区必须正好填满「清单起点 → trailer 起点」。这个等式同时校验偏移
    # 没被改坏；不等就说明文件被截断或被改过。
    data_size = bundle_start - PACKAGE_TRAILER_SIZE - manifest_start
    if manifest_size > data_size or payload_size > data_size:
        return None
    return {
        'version': u32_at_offset(tail, 8),
        'manifest_size': manifest_size,
        'manifest_start': manifest_start,
        'payload_size': payload_size,
        'file_count': file_count,
        'bundle_start': bundle_start,
    }


def self_path():
    return sys.executable()


def self_dir():
    return os.path.dirname(self_path())


def read_manifest_text(tail):
    handle = open(self_path(), 'rb')
    if handle is None:
        return ''
    handle.seek(tail['manifest_start'])
    data = handle.read(tail['manifest_size'])
    handle.close()
    # 清单是 UTF-8 文本，二进制读回来是 bytes，要解码才能按行拆。
    return data.decode('utf-8')


def payload_bytes():
    """把载荷那一段整个读进内存。

    载荷是「每个文件一块」的 XPRESS_HUFF，块之间没有索引——每个块的位置与
    解压后大小都在清单的 `[files]` 里（`offset` / `packed` / `size`）。所以
    这里只需要把连续的载荷区读出来，按清单切块。
    """
    if PAYLOAD_SIZE == 0:
        return None
    handle = open(self_path(), 'rb')
    if handle is None:
        return None
    handle.seek(PAYLOAD_OFFSET)
    data = handle.read(PAYLOAD_SIZE)
    handle.close()
    return data


# ── 清单解析 ──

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
            if current not in sections:
                sections[current] = {}
            continue
        if current == '':
            continue
        eq = line.find('=')
        if eq < 0:
            continue
        key = line[0:eq].strip().lower()
        sections[current][key] = line[eq + 1:].strip()
    return sections


def text_of(sections, section, key, fallback):
    if section not in sections or key not in sections[section]:
        return fallback
    value = sections[section][key]
    return fallback if value == '' else value


def flag_of(sections, section, key, fallback):
    if section not in sections or key not in sections[section]:
        return fallback
    value = sections[section][key].lower()
    return value == '1' or value == 'true' or value == 'yes' or value == 'on'


def read_commands(sections, section):
    """把 `cmd.<n>.*` 按下标归组。顺序与书写顺序无关。"""
    if section not in sections:
        return []
    grouped = {}
    for key in sections[section]:
        if not key.startswith('cmd.'):
            continue
        rest = key[len('cmd.'):]
        dot = rest.find('.')
        if dot < 0:
            continue
        index_text = rest[0:dot]
        if not index_text.isdigit():
            continue
        index = int(index_text)
        field = rest[dot + 1:]
        if index not in grouped:
            grouped[index] = {'path': '', 'args': '', 'text': '', 'wait': True,
                              'required': True}
        entry = grouped[index]
        value = sections[section][key]
        if field == 'path':
            entry['path'] = value
        elif field == 'args':
            entry['args'] = value
        elif field == 'text':
            entry['text'] = value
        elif field == 'wait':
            entry['wait'] = value.lower() not in ('0', 'false', 'no')
        elif field == 'required':
            entry['required'] = value.lower() not in ('0', 'false', 'no')

    result = []
    for index in sorted(grouped.keys()):
        if grouped[index]['path'] != '':
            result.append(grouped[index])
    return result


def read_file_list(sections):
    """清单里要装到磁盘的文件：返回 [{path, offset, size, packed}]。

    打包器已经把 `offset` / `size` / `packed` 填好了。安装器只需要按这几个
    数字去载荷区切块、解压。
    """
    if 'files' not in sections:
        return []
    grouped = {}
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
        index = int(head)
        field = rest[dot + 1:]
        if index not in grouped:
            grouped[index] = {'path': '', 'offset': 0, 'size': 0, 'packed': 0,
                              'install': True}
        entry = grouped[index]
        value = sections['files'][key]
        if field == 'path':
            entry['path'] = value
        elif field == 'offset':
            entry['offset'] = to_int(value)
        elif field == 'size':
            entry['size'] = to_int(value)
        elif field == 'packed':
            entry['packed'] = to_int(value)
        elif field == 'install':
            entry['install'] = value not in ('0', 'false', 'no')

    result = []
    for index in sorted(grouped.keys()):
        entry = grouped[index]
        if entry['path'] == '' or not entry['install']:
            continue
        result.append(entry)
    return result


def to_int(text):
    """字符串 → 整数。空串与非数字返回 0（清单是构建期产物，写错就当 0）。"""
    if text == '':
        return 0
    value = 0
    for ch in text:
        if ch < '0' or ch > '9':
            return value
        value = value * 10 + (ord(ch) - 48)
    return value


def load_manifest():
    global MANIFEST_TEXT, APP, UI, COMMANDS, UNINSTALL_COMMANDS, FILES
    global PAYLOAD_OFFSET, PAYLOAD_SIZE, FILE_COUNT
    global MANIFEST_START, BUNDLE_START

    tail = read_tail(self_path())
    if tail is not None:
        MANIFEST_TEXT = read_manifest_text(tail)
        MANIFEST_START = tail['manifest_start']
        # 载荷紧跟在清单之后。
        PAYLOAD_OFFSET = tail['manifest_start'] + tail['manifest_size']
        PAYLOAD_SIZE = tail['payload_size']
        FILE_COUNT = tail['file_count']
        BUNDLE_START = tail['bundle_start']
    else:
        MANIFEST_TEXT = ''

    sections = read_sections(MANIFEST_TEXT)
    APP = {
        'display_name': text_of(sections, 'app', 'displayname', ''),
        'version': text_of(sections, 'app', 'version', ''),
        'publisher': text_of(sections, 'app', 'publisher', ''),
        'exe_name': text_of(sections, 'app', 'exename', ''),
        'install_subdir': text_of(sections, 'app', 'installsubdir', ''),
        'after_install': text_of(sections, 'app', 'afterinstall', ''),
    }
    UI = {
        'window_title': text_of(sections, 'ui', 'windowtitle', APP['display_name']),
        'title': text_of(sections, 'ui', 'title', APP['display_name']),
        'description': text_of(sections, 'ui', 'description', ''),
        'icon': text_of(sections, 'ui', 'icon', ''),
        'install_text': text_of(sections, 'ui', 'installtext', '安装'),
        'cancel_text': text_of(sections, 'ui', 'canceltext', '退出'),
        'browse_text': text_of(sections, 'ui', 'browsetext', '浏览...'),
        'all_users': flag_of(sections, 'ui', 'allusers', False),
    }
    COMMANDS = read_commands(sections, 'commands')
    UNINSTALL_COMMANDS = read_commands(sections, 'uninstall')
    FILES = read_file_list(sections)


# ── 参数 ──

def has_arg(name):
    values = sys.argv()
    if values is None:
        return False
    for arg in values:
        if arg == name:
            return True
    return False


def arg_value(prefix):
    values = sys.argv()
    if values is None:
        return ''
    for arg in values:
        if arg.startswith(prefix):
            return arg[len(prefix):]
    return ''


def unquote(text):
    if len(text) >= 2 and text[0] == '"' and text[-1] == '"':
        return text[1:len(text) - 1]
    return text


def is_absolute(path):
    if path == '':
        return False
    if path[0] == '\\' or path[0] == '/':
        return True
    return len(path) >= 2 and path[1] == ':'


def is_bare_name(path):
    return (path != '' and not is_absolute(path)
            and path.find('\\') < 0 and path.find('/') < 0)


# ── 界面 ──

def find(name):
    if ROOT is None:
        return None
    return ROOT.find(name)


def show_stage(name):
    for key in PAGES:
        PAGES[key].visible = key == name


def set_text(name, text):
    view = find(name)
    if view is not None:
        view.text = text


def build_window():
    global WIN, ROOT, PAGES

    title = UI['window_title']
    if TASK_KIND == 'uninstall':
        title = '卸载 ' + APP['display_name']
    WIN = ui.window(title)
    # 宽而矮：向导要读的是路径，横向空间比纵向值钱。
    WIN.width = 720
    WIN.height = 210
    WIN.resizable = False
    WIN.maximizable = False
    # 关窗回调走 `on("close", ...)`，别用 `WIN.close = fn`：`close` 同时是
    # 「关闭窗口」这个方法名，赋值之后 `WIN.close()` 调到的是回调自己，
    # 于是无限递归——症状是关窗后进程不退、一个核 100%。
    WIN.on('close', request_close)

    ROOT = ui.load('setup')
    PAGES = {
        'configPage': find('configPage'),
        'progressPage': find('progressPage'),
        'donePage': find('donePage'),
    }

    if TASK_KIND == 'uninstall':
        set_text('title', '卸载 ' + APP['display_name'])
        description = find('description')
        if description is not None:
            description.visible = False
    else:
        set_text('title', UI['title'])
        description = find('description')
        if description is not None:
            description.text = UI['description']
            description.visible = UI['description'] != ''

    # 清单指定的图标随包携带；`ui.icon` 从产物资源区取，不落盘。
    if UI['icon'] != '':
        logo = find('logo')
        if logo is not None:
            logo.icon = ui.icon(UI['icon'])
        WIN.icon = ui.icon(UI['icon'])

    set_text('btnBrowse', UI['browse_text'])
    set_text('btnInstall', UI['install_text'])
    set_text('btnCancel', UI['cancel_text'])
    browse = find('btnBrowse')
    if browse is not None:
        browse.on_click = browse_clicked
    install_button = find('btnInstall')
    if install_button is not None:
        install_button.on_click = start_install_clicked
    cancel_button = find('btnCancel')
    if cancel_button is not None:
        cancel_button.on_click = request_close

    open_button = find('btnOpen')
    if open_button is not None:
        open_button.text = '打开程序'
        open_button.on_click = open_clicked
        open_button.visible = APP['after_install'] != ''

    finish_button = find('btnFinish')
    if finish_button is not None:
        finish_button.text = '完成'
        finish_button.on_click = finish_clicked

    WIN.set_content(ROOT)


# ── 界面回调 ──
#
# 每一个都收一个 `ev` 参数，即使不用它：`ui` 的事件分发统一传一个事件值。
# 写成零参数时调用会失败，而报错只落在诊断通道里——界面上看起来就是
# 「按钮点了没反应」。这条踩过。

def request_close(ev=None):
    if WORKING:
        return
    if WIN is not None:
        WIN.close()


def browse_clicked(ev=None):
    box = find('dir')
    start = box.text if box is not None else ''
    picked = os.filedialog.folder('选择安装目录', start)
    if picked is not None and picked != '' and box is not None:
        box.text = picked


def current_dir():
    box = find('dir')
    return box.text if box is not None else ''


def start_install_clicked(ev=None):
    start_install()


# ── 进度 ──

def update_progress_bar():
    bar = find('bar')
    if bar is not None:
        bar.value = PROGRESS_VALUE
    label = find('progressText')
    if label is not None:
        percent = int(PROGRESS_VALUE * 100 + 0.5)
        suffix = '  ·  ' + PROGRESS_TEXT if PROGRESS_TEXT != '' else ''
        label.text = str(percent) + '%' + suffix


def report(fraction, text):
    global PROGRESS_VALUE, PROGRESS_TEXT
    if fraction > PROGRESS_VALUE:
        PROGRESS_VALUE = fraction
    PROGRESS_TEXT = text


def start_task(kind):
    global WORKING, RESULT_DONE, RESULT_OK, RESULT_MESSAGE
    global PROGRESS_VALUE, PROGRESS_TEXT, TASK_KIND

    TASK_KIND = kind
    WORKING = True
    RESULT_DONE = False
    RESULT_OK = True
    RESULT_MESSAGE = ''
    PROGRESS_VALUE = 0.0
    PROGRESS_TEXT = '正在准备...'
    show_stage('progressPage')
    update_progress_bar()
    # 先让这一帧真的画出来，再开工。安装往往不到一秒，面板还没绘制就跳到
    # 完成页的话，用户看到的是「闪了一下」——他会怀疑到底装没装。
    WIN.after(60, poll_progress)

    thread = threading.Thread('run_task_body', kind)
    if thread.start() == False:
        RESULT_OK = False
        RESULT_MESSAGE = '无法启动安装线程'
        RESULT_DONE = True


def run_task_body(kind):
    """工作线程入口。AiPy 的线程入口必须是模块级函数。"""
    global RESULT_OK, RESULT_MESSAGE, RESULT_DONE

    if kind == 'install':
        ok, message = do_install()
    else:
        ok, message = do_uninstall()
    RESULT_OK = ok
    RESULT_MESSAGE = message
    RESULT_DONE = True


def poll_progress(ev=None):
    update_progress_bar()
    if RESULT_DONE:
        on_work_finished()
        return
    if WORKING and WIN is not None:
        WIN.after(60, poll_progress)


def on_work_finished():
    global WORKING, PROGRESS_VALUE, PROGRESS_TEXT

    if RESULT_OK == False:
        WORKING = False
        PROGRESS_VALUE = 0.0
        os.message(UI['window_title'], RESULT_MESSAGE, True)
        # 卸载失败也直接关窗：留在界面上没有可做的事，而文件已经删了一部分。
        if has_arg('--uninstall'):
            WIN.close()
            return
        show_stage('configPage')
        return

    # ── 让进度页至少被看见一次 ──
    #
    # 三个文件加几条命令常常不到一秒就跑完；直接把窗口翻到完成页，用户只
    # 看到「闪了一下」，会怀疑到底装成功没有。
    PROGRESS_VALUE = 1.0
    PROGRESS_TEXT = '完成'
    update_progress_bar()
    WIN.after(400, show_done_page)


def show_done_page(ev=None):
    global WORKING
    WORKING = False
    if TASK_KIND == 'uninstall':
        set_text('doneText', '「' + APP['display_name'] + '」已经卸载完成。')
        open_button = find('btnOpen')
        if open_button is not None:
            open_button.visible = False
        set_text('btnFinish', '关闭')
        # 资源管理器被重启过时说明一句：任务栏闪一下是预期行为，不是出错。
        if RESULT_MESSAGE != '':
            set_text('doneText', '「' + APP['display_name'] + '」已经卸载完成。\n'
                                 + RESULT_MESSAGE)
    else:
        set_text('doneText', '「' + APP['display_name'] + '」已经装好，可以开始使用了。')
    show_stage('donePage')


# ── 安装 ──

def start_install():
    global TARGET_DIR, SCOPE_ALL

    directory = current_dir()
    if directory == '':
        os.message(UI['window_title'], '请填写安装目录。', True)
        return

    SCOPE_ALL = UI['all_users']
    # 判据是「能不能写 HKLM」，不是「令牌是否提权」——两者在 EnableLUA=0
    # 的机器上会背离（普通进程令牌也是 elevated）。
    if SCOPE_ALL and os.elevated() == False:
        args = '--elevated-retry --dir="' + directory + '"'
        if os.relaunch_elevated(args):
            request_close()
            return
        os.message(UI['window_title'],
                   '安装到「所有用户」需要管理员权限。\n\n'
                   '请右键安装程序，选择「以管理员身份运行」。', True)
        return

    TARGET_DIR = directory
    start_task('install')


def prepare_directory(directory):
    if os.makedirs(directory) == False:
        return '无法创建安装目录：' + directory
    return ''


def copy_self_with_manifest(uninstaller):
    """把本程序复制成 uninstall.exe，并把清单接在资源区之前。

    ── 卸载工具需要什么 ──

    它只需要两样东西：能运行的字节码，和那份清单。它不需要载荷。

    所以复制时按原布局重排：`[启动器][清单][AISETUP1 载荷=0][资源区][资源头]
    [字节码][索引]`。它因此是一个**载荷为空、带清单的合法安装包**——
    `read_tail` 一条路径同时服务「安装包」和「卸载工具」两种身份。

    ── 顺序不能换 ──

    必须先复制再写清单。反过来会在复制时把刚写入的数据一起截掉。
    """
    if MANIFEST_TEXT == '':
        return '安装包没有清单'

    source = open(self_path(), 'rb')
    if source is None:
        return '无法读取安装程序'
    # 只拷到清单起点之前：那一段是 PE 映像（启动器 + 应用自己的资源）。
    head_end = MANIFEST_START
    handle = open(uninstaller, 'wb')
    if handle is None:
        source.close()
        return '无法创建卸载工具'
    remaining = head_end
    buffer_size = 65536
    while remaining > 0:
        want = buffer_size if remaining > buffer_size else remaining
        chunk = source.read(want)
        if len(chunk) == 0:
            break
        handle.write(chunk)
        remaining -= len(chunk)
    source.close()

    # 然后依次写：清单、载荷=0 的 trailer、AiPy 打包区（资源区 + 字节码 + 索引）。
    # 打包区在原文件里的位置是 [BUNDLE_START, 文件末尾)；原样搬过去。
    manifest_bytes = MANIFEST_TEXT.encode('utf-8')
    handle.write(manifest_bytes)

    manifest_start = head_end
    tail = b'AISETUP1'
    tail = tail + int_to_bytes(2, 4)
    tail = tail + int_to_bytes(len(manifest_bytes), 4)
    tail = tail + int_to_bytes(manifest_start, 8)
    tail = tail + int_to_bytes(0, 8)
    tail = tail + int_to_bytes(FILE_COUNT, 8)
    handle.write(tail)

    # 打包区：从原文件的 BUNDLE_START 拷到末尾。
    source = open(self_path(), 'rb')
    if source is None:
        handle.close()
        return '无法读取安装程序'
    source.seek(BUNDLE_START)
    while True:
        chunk = source.read(buffer_size)
        if len(chunk) == 0:
            break
        handle.write(chunk)
    source.close()
    handle.close()
    return ''


def int_to_bytes(value, length):
    """小端整数 → bytes。AiPy 没有 struct / bytes()，用手工拼再编码。

    ── 为什么绕一圈 encode ──

    本语言没有 `bytes(...)` 构造（`bytes` 不是内建名），但字符串有
    `.encode()`。所以先拼成「每个字节一个字符」的字符串，再按 latin-1 编码
    ——那按字节原样输出，不做任何 UTF-8 扩展。
    """
    chars = ''
    shift = 0
    while shift < length * 8:
        code = (value >> shift) & 0xFF
        chars = chars + chr(code)
        shift += 8
    return chars.encode('latin-1')


def load_payload():
    """读载荷区。失败返回 (None, 原因)。"""
    data = payload_bytes()
    if data is None:
        return None, '安装包里没有载荷'
    return data, ''


def install_one_file(payload, entry):
    """解一个文件。内容相同才跳过，不能只看大小。

    ── 为什么按内容比 ──
    按大小判断会静默跳过该更新的文件：两个版本的 dll 可以字节数完全相同、
    内容不同（实测两个版本的 dll 都是 179200 字节，只差 PE 时间戳）。症状是
    「改了代码、装了、还是旧行为」，而安装过程一切正常。
    """
    relative = entry['path']
    target = to_platform(TARGET_DIR, relative)
    parent = os.path.dirname(target)
    if parent != '':
        os.makedirs(parent)

    packed = payload[entry['offset']:entry['offset'] + entry['packed']]
    if len(packed) != entry['packed']:
        return '安装包已损坏（' + relative + ' 的压缩块越界）'

    # `packed == size` 表示这一块没压缩（打包器压不动时存的原样）。
    if entry['packed'] == entry['size']:
        data = packed
    else:
        data = archive.decompress(packed, entry['size'])
        if data is None:
            return '无法解压：' + relative

    # 先按大小排除：不同就必然不一样，相同再读内容比。
    if os.path.exists(target) and os.path.getsize(target) == entry['size']:
        existing = read_whole(target)
        if existing == data:
            return ''

    handle = open(target, 'wb')
    if handle is None:
        # 覆盖失败：写一份 .new 并登记重启替换，本次安装不算失败。
        staged = target + '.new'
        staged_handle = open(staged, 'wb')
        if staged_handle is not None:
            staged_handle.write(data)
            staged_handle.close()
            if os.move_on_reboot(staged, target):
                return ''
        return '无法写入文件：' + target
    handle.write(data)
    handle.close()
    return ''


def to_platform(directory, relative):
    """把包内相对路径（`/` 分隔）拼到目录上，换成宿主分隔符。

    ── 为什么不用 os.sep ──
    AiPy 的 `os` 里没有 `sep` 常量。而 `os.path.join` 已经是变参、自己会补
    分隔符，所以这里只需要把清单里的 `/` 换成 `\\` 再交给 join。
    """
    return os.path.join(directory, relative.replace('/', '\\'))


def read_whole(path):
    handle = open(path, 'rb')
    if handle is None:
        return None
    data = handle.read()
    handle.close()
    return data


def do_install():
    directory = TARGET_DIR
    if directory == '':
        return False, '安装目录为空'

    total = len(FILES) + len(COMMANDS) + 5
    done = 0

    report(0.0, '正在准备安装目录...')
    error = prepare_directory(directory)
    if error != '':
        return False, error
    done += 1

    payload, error = load_payload()
    if payload is None:
        return False, error

    for entry in FILES:
        report(float(done) / float(total), '正在解压 ' + entry['path'])
        error = install_one_file(payload, entry)
        if error != '':
            return False, error
        done += 1

    report(float(done) / float(total), '正在生成卸载工具...')
    uninstaller = os.path.join(directory, 'uninstall.exe')
    error = copy_self_with_manifest(uninstaller)
    if error != '':
        return False, error
    done += 1

    for command in COMMANDS:
        label = command['text'] if command['text'] != '' else command['path']
        report(float(done) / float(total), label)
        error = run_command(directory, command, False)
        if error != '':
            return False, error
        done += 1

    report(float(done) / float(total), '正在登记卸载入口...')
    error = register_uninstall(directory, uninstaller)
    if error != '':
        return False, error
    done += 1

    report(1.0, '完成')
    return True, ''


# ── 卸载项 ──

def root_name(all_users):
    return 'HKLM' if all_users else 'HKCU'


def uninstall_key():
    return UNINSTALL_KEY + APP['display_name']


def register_uninstall(directory, uninstaller):
    """写「应用与功能」里的那一项。

    ── 为什么这些值一个都不能少 ──
    `UninstallString` 缺了就是点不动的僵尸项；`DisplayIcon` 缺了图标是空白
    方框；`InstallLocation` 缺了无法判断「装过没」。全部写。
    """
    key = uninstall_key()
    root = root_name(SCOPE_ALL)
    error = os.registry.write_text(root, key, 'DisplayName', APP['display_name'])
    if error != '':
        return '无法登记卸载项名称：' + error
    if APP['version'] != '':
        error = os.registry.write_text(root, key, 'DisplayVersion', APP['version'])
        if error != '':
            return '无法登记卸载项版本：' + error
    if APP['publisher'] != '':
        error = os.registry.write_text(root, key, 'Publisher', APP['publisher'])
        if error != '':
            return '无法登记卸载项发布者：' + error
    error = os.registry.write_text(root, key, 'InstallLocation', directory)
    if error != '':
        return '无法登记卸载项安装位置：' + error
    error = os.registry.write_text(root, key, 'UninstallString',
                                   '"' + uninstaller + '" --uninstall')
    if error != '':
        return '无法登记卸载命令：' + error
    error = os.registry.write_text(root, key, 'DisplayIcon', uninstaller + ',0')
    if error != '':
        return '无法登记卸载项图标：' + error
    return ''


def unregister_uninstall():
    """两个根键都删。

    这台机器上 HKLM 与 HKCU 可能各留过一条（先按用户装、后来改成所有用户）。
    只清一边会让另一条永远留在「应用与功能」里。
    """
    key = uninstall_key()
    os.registry.delete_tree('HKLM', key)
    os.registry.delete_tree('HKCU', key)


def installed_scope(directory):
    """这份安装当初登记在哪个根键。

    ── 为什么不靠「当前是否提权」猜 ──
    卸载器通常总是提权状态（它要删系统集成），靠这个推断会永远清错根键。
    判据只能是卸载项实际落在哪一边。
    """
    key = uninstall_key()
    location = os.registry.read_text('HKLM', key, 'InstallLocation')
    if location != '' and same_path(location, directory):
        return True
    location = os.registry.read_text('HKCU', key, 'InstallLocation')
    if location != '' and same_path(location, directory):
        return False
    return False


def same_path(a, b):
    return a.lower().replace('/', '\\') == b.lower().replace('/', '\\')


# ── 命令 ──

def expand(text, directory):
    """展开 ${dir} 与 ${root}。

    清单是构建期产物，而「装到哪个盘」「写 HKLM 还是 HKCU」是运行期才知道的。
    """
    root = root_name(SCOPE_ALL)
    return text.replace('${dir}', directory).replace('${root}', root)


def run_command(directory, command, uninstalling):
    exe = expand(command['path'], directory)
    args = expand(command['args'], directory)
    # 相对路径相对安装目录解析；裸文件名（reg.exe）交给系统按 PATH 找。
    if not is_bare_name(exe) and not is_absolute(exe):
        exe = os.path.join(directory, exe)
    if not command['wait']:
        os.launch(exe, args, directory)
        return ''
    code = os.run(exe, args, directory)
    if code == 0:
        return ''
    # 卸载时单条命令失败不拦后续步骤：一条菜单项挂了不该让文件留在盘上。
    if uninstalling or not command['required']:
        return ''
    label = command['text'] if command['text'] != '' else command['path']
    return label + ' 执行失败（退出码 ' + str(code) + '）'


# ── 完成页 ──

def finish_clicked(ev=None):
    """「完成」：关掉向导。

    安装/卸载这时已经全部做完，界面上没有任何还没落地的动作，所以关窗就是
    「这次任务结束了」。进程的退出由 `main()` 在 `WIN.show()` 返回之后统一
    负责——关窗与退出进程是两件事，只做前者会留下一个还在任务管理器里的
    「安装 MyApp」。
    """
    request_close()


def open_clicked(ev=None):
    """「打开程序」：启动装好的程序，然后关掉安装向导。

    用户的意图是「我要用这个程序了」。安装向导留在后面只是需要手动再关一次，
    而那一刻它已经没有任何可做的事。
    """
    command = expand(APP['after_install'], TARGET_DIR)
    exe = command
    args = ''
    space = command.find(' ')
    if space >= 0:
        exe = command[0:space]
        args = command[space + 1:]
    exe = unquote(exe)
    if exe != '' and not is_absolute(exe):
        exe = os.path.join(TARGET_DIR, exe)
    if exe != '':
        # 先启动再关窗：`os.launch` 不等待，所以它返回时目标程序已经独立运行，
        # 关掉本窗口不会把它带走。
        os.launch(exe, args, TARGET_DIR)
    request_close()


# ── 卸载 ──

def run_uninstall():
    """卸载工具入口。

    顺序：撤销系统集成 → 删文件 → 删安装记录 → 安排自删。
    先撤集成再删文件：注册表先断掉指向，界面不会出现「点开报错」的窗口。
    """
    global TARGET_DIR, SCOPE_ALL, TASK_KIND

    TARGET_DIR = self_dir()
    SCOPE_ALL = installed_scope(TARGET_DIR)
    # 全机安装的卸载项在 HKLM，删它也写 HKLM。判据同安装：真能不能写。
    if SCOPE_ALL and os.elevated() == False:
        # ── 重来时必须带 `--uninstall` ──
        #
        # 提权后是一个**新进程**，它要从头判定「这次是安装还是卸载」。
        # 只带 `--elevated-retry` 的话它会落到 `main()` 的安装分支上、
        # 弹一个安装向导——用户点「卸载」却看见安装界面，而且真正该删的
        # 文件一件都不动。
        args = '--uninstall --elevated-retry --dir="' + TARGET_DIR + '"'
        if has_arg('--silent'):
            args = args + ' --silent'
        if os.relaunch_elevated(args):
            return
    if has_arg('--silent'):
        # 静默卸载没人能点按钮：直接跑完就退出，不建窗口。
        run_uninstall_silent()
        return
    # 卸载也要窗口：`start_task` 会往进度页写文案，没有窗口时 `find()` 全
    # 返回 None，进度与结果都无处显示。
    TASK_KIND = 'uninstall'
    build_window()
    start_task('uninstall')
    WIN.show()


def run_uninstall_silent():
    ok, message = do_uninstall()
    if ok == False:
        os.exit(1, '卸载失败：' + message)
        return
    os.exit(0, '')


def start_install_from_elevated():
    """提权重来的安装请求：直接继续装，不再弹界面。"""
    global TARGET_DIR, SCOPE_ALL

    TARGET_DIR = unquote(arg_value('--dir='))
    SCOPE_ALL = UI['all_users']
    build_window()
    start_task('install')
    WIN.show()


def do_uninstall():
    directory = TARGET_DIR

    report(0.2, '正在撤销系统集成...')
    for command in UNINSTALL_COMMANDS:
        label = command['text'] if command['text'] != '' else command['path']
        report(0.2, label)
        run_command(directory, command, True)

    unregister_uninstall()

    report(0.5, '正在删除文件...')
    # ── 删不掉的先记下来，最后一轮再试 ──
    #
    # 顺序有讲究：先删普通文件、后删 dll。删到 dll 时如果它还被 explorer
    # 映射着，`remove_force` 会重启资源管理器；那一下会让桌面重建，而此时
    # 若还有别的文件没删，它们的句柄状态又要重来一遍。先把不需要重启的删完，
    # 把「要惊动外壳」的留到最后。
    pending = []
    for entry in FILES:
        relative = entry['path']
        path = to_platform(directory, relative)
        if not os.path.exists(path):
            continue
        if relative.lower().endswith('.dll'):
            pending.append(path)
            continue
        result = os.remove_force(path, False)
        if result[0] != '':
            pending.append(path)

    restarted_explorer = False
    shell_broken = False
    if len(pending) > 0:
        report(0.7, '正在释放被占用的文件...')
        still = []
        for path in pending:
            result = os.remove_force(path, True)
            if result[1]:
                restarted_explorer = True
            if not result[2]:
                shell_broken = True
            if result[0] != '':
                still.append(path)
        # ── 重启过 explorer 之后要再扫一遍 ──
        #
        # 重启那一刻所有 shell 扩展的句柄都放开了，之前「没被占用却报失败」
        # 的文件（只读属性、杀毒软件短暂锁）往往也能删掉。
        #
        # 判据是 `restarted`（结束过 explorer），**不是** `shell`——桌面没能
        # 回来的情况下句柄同样已经释放，重扫仍有意义。
        if restarted_explorer:
            still = []
            for entry in FILES:
                relative = entry['path']
                path = to_platform(directory, relative)
                if not os.path.exists(path):
                    continue
                result = os.remove_force(path, False)
                if not result[2]:
                    shell_broken = True
                if result[0] != '':
                    still.append(path)
        for path in still:
            # 真删不掉的挂到重启，不因为一个文件中断整场卸载。
            os.move_on_reboot(path, '')

    report(0.8, '正在清理目录...')
    # 只收回空掉的子目录；目录本身留给收尾脚本——它要等本进程退出。
    subdirs = subdirectories_of(FILES)
    for relative in subdirs:
        os.rmdir(os.path.join(directory, relative))

    # uninstall.exe 正在运行，原地删必然失败。收尾脚本在退出后删它、再收回
    # 空目录。
    report(0.9, '正在安排收尾...')
    os.cleanup_script(directory, os.path.join(directory, 'uninstall.exe'), subdirs)

    report(1.0, '卸载完成')
    # 桌面没能恢复时**必须说**：那是用户唯一会看到的异常，而且他不知道该
    # 自己运行 explorer。放在最前面，压过「已重启」那句。
    if shell_broken:
        return True, ('桌面没能自动恢复（资源管理器已重启但未出现任务栏）。'
                      '请按 Ctrl+Shift+Esc 打开任务管理器，运行 explorer.exe。')
    if restarted_explorer:
        return True, '已重启资源管理器，右键菜单组件已被释放。'
    return True, ''


def last_separator(text):
    cut = -1
    index = 0
    while index < len(text):
        ch = text[index]
        if ch == '\\' or ch == '/':
            cut = index
        index += 1
    return cut


def subdirectories_of(files):
    """文件表里出现过的子目录，深的在前。"""
    dirs = []
    for entry in files:
        relative = entry['path']
        cut = last_separator(relative)
        if cut <= 0:
            continue
        parent = relative[0:cut]
        if parent not in dirs:
            dirs.append(parent)
    decorated = []
    for item in dirs:
        depth = item.count('\\') + item.count('/')
        decorated.append(str(depth) + '|' + item)
    decorated.sort()
    decorated.reverse()
    ordered = []
    for entry in decorated:
        bar = entry.find('|')
        ordered.append(entry[bar + 1:])
    return ordered


# ── 入口 ──

def main():
    global TARGET_DIR, SCOPE_ALL

    load_manifest()
    if MANIFEST_TEXT == '':
        os.message('安装程序',
                   '这个程序没有携带安装内容。\n\n'
                   '请确认用的是打包好的安装包，而不是安装器本体。', True)
        return

    if has_arg('--uninstall'):
        run_uninstall()
        return

    # ── 双击卸载工具：进卸载，不要当安装包 ──
    #
    # 卸载工具就是安装器本体的副本，只不过载荷为空。只看参数会把它当安装包、
    # 再弹一次安装界面——用户就永远找不到「卸载」。
    #
    # 判据用「有没有载荷」而不是文件名：用户可以改名，而拷贝到别处的安装器
    # 不该因此变成卸载器。
    if PAYLOAD_SIZE == 0:
        run_uninstall()
        return

    if has_arg('--elevated-retry'):
        start_install_from_elevated()
        return

    # 静默安装：无人值守部署没人能点按钮，装完就退出。
    if has_arg('--silent'):
        directory = unquote(arg_value('--dir='))
        if directory == '':
            directory = os.default_install_dir(APP['install_subdir'])
        TARGET_DIR = directory
        SCOPE_ALL = UI['all_users']
        # ── 要写 HKLM 却没提权：直接失败，不要装出半套 ──
        #
        # 静默路径没法弹 UAC（没人点「是」），而清单要求所有用户时必然会去
        # 写 HKLM。不拦的话，文件与卸载项都装好了、只有系统集成那一步拿到
        # 「拒绝访问」，用户得到一个没有右键菜单却显示「安装成功」的程序。
        if SCOPE_ALL and os.elevated() == False:
            os.exit(1, '安装失败：这份安装包需要写入 HKLM（所有用户），'
                       '静默安装必须在提权后的环境里运行。')
            return
        ok, message = do_install()
        if ok == False:
            os.exit(1, '安装失败：' + message)
            return
        os.exit(0, '')
        return

    TARGET_DIR = os.default_install_dir(APP['install_subdir'])
    build_window()
    box = find('dir')
    if box is not None:
        box.text = TARGET_DIR
    show_stage('configPage')
    WIN.show()


# ── 关窗之后必须结束进程 ──
#
# `WIN.show()` 在窗口销毁后返回，但「返回 main」不保证进程退出：后台线程、
# 图形子系统里的排帧线程，都可能让进程留在任务管理器里。用户看到的是
# 「界面关掉了，但那个『安装 MyApp』还在」——他下一次点安装时还会撞上
# 「文件被占用」。
#
# 这条路径也是卸载程序的收尾：它要删自己，而把自己留在内存里就永远删不掉。
# 所以关窗即结束进程，不给「关了一半」留余地。
#
# 静默路径不走这里（它们自己调 `os.exit`），所以不会出现「退出码被覆盖」。

main()
os.exit(0, '')
