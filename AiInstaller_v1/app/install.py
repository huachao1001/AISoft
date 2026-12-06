# 通用安装器（AiPy 实现）。
#
# ── 它做什么 ──
#
#   1. 从自己末尾读出打包清单和文件表
#   2. 让用户选安装路径，解压全部文件
#   3. 按清单里的命令执行初始化（创建右键菜单、关联文件类型等）
#   4. 生成卸载工具：它以 `--uninstall` 运行时会执行清单里的卸载命令，
#      删掉装过的文件，最后把自己也删掉
#
# 应用侧只提供一份清单和文件，不写安装代码，也不重新编译安装器。
#
# ── 两份清单 ──
#
# 安装包里带的是**打包清单**（含文件表与压缩偏移）。安装时把它另存为
# `<安装目录>/.aisetup.ini`，卸载工具读它决定删哪些文件、执行哪些命令。
# 卸载完成后这个文件一并删除。
#
# 为什么不像旧版那样把清单嵌进卸载程序自身：嵌进去要改 exe 的尾部数据，
# 任何一步算错都会让卸载程序起不来。写成明文文件的好处是能直接打开看，
# 出问题时一眼就能看出「装了什么、要执行什么」。
#
# ── 卸载工具就是安装器本体 ──
#
# 复制一份自己到安装目录，命名 uninstall.exe，并在命令行里带 `--uninstall`。
# 它不含载荷，所以不会被当成安装包。
import os
import os.filedialog
import os.path
import setup
import sys
import threading
import ui

# 清单里的一切。键名统一小写。
APP = {}
UI = {}
COMMANDS = []
UNINSTALL_COMMANDS = []
FILES = []
CONFIG_MODULE = ""

MANIFEST_TEXT = ""
MANIFEST_NAME = ".aisetup.ini"

WIN = None
ROOT = None
PAGES = {}
TARGET_DIR = ""
SCOPE_ALL = False
# 静默模式（无人值守）：不建界面、不弹模态框，也不允许配置模块拉起 GUI。
QUIET = False
WORKING = False
# 当前任务：安装还是卸载。完成页文案与标题都依赖它。
TASK_KIND = "install"

PROGRESS_VALUE = 0.0
PROGRESS_TEXT = ""
RESULT_OK = True
RESULT_MESSAGE = ""
RESULT_DONE = False


# ── 清单解析 ──

def read_sections(text):
    """清单 → {段名小写: {键小写: 值}}。值里可以有 '='，只按第一个切。"""
    sections = {}
    current = ""
    # 记事本存的 UTF-8 带 BOM，它会粘在第一行开头，让 `[app]` 不被识别成段。
    if len(text) > 0 and text[0] == "\ufeff":
        text = text[1:]
    for raw in text.split("\n"):
        line = raw.strip()
        if line == "" or line[0] == ";" or line[0] == "#":
            continue
        if line[0] == "[":
            end = line.find("]")
            if end < 0:
                continue
            current = line[1:end].strip().lower()
            if current not in sections:
                sections[current] = {}
            continue
        if current == "":
            continue
        eq = line.find("=")
        if eq < 0:
            continue
        key = line[0:eq].strip().lower()
        sections[current][key] = line[eq + 1:].strip()
    return sections


def text_of(sections, section, key, fallback):
    if section not in sections or key not in sections[section]:
        return fallback
    value = sections[section][key]
    return fallback if value == "" else value


def flag_of(sections, section, key, fallback):
    if section not in sections or key not in sections[section]:
        return fallback
    value = sections[section][key].lower()
    return value == "1" or value == "true" or value == "yes" or value == "on"


def read_commands(sections, section, prefix):
    """把 `cmd.<n>.*` 按下标归组。顺序与书写顺序无关。"""
    if section not in sections:
        return []
    grouped = {}
    for key in sections[section]:
        if not key.startswith(prefix):
            continue
        rest = key[len(prefix):]
        dot = rest.find(".")
        if dot < 0:
            continue
        index_text = rest[0:dot]
        if not index_text.isdigit():
            continue
        index = int(index_text)
        field = rest[dot + 1:]
        if index not in grouped:
            grouped[index] = {"path": "", "args": "", "text": "", "wait": True,
                              "required": True}
        entry = grouped[index]
        value = sections[section][key]
        if field == "path":
            entry["path"] = value
        elif field == "args":
            entry["args"] = value
        elif field == "text":
            entry["text"] = value
        elif field == "wait":
            entry["wait"] = value.lower() not in ("0", "false", "no")
        elif field == "required":
            entry["required"] = value.lower() not in ("0", "false", "no")

    result = []
    for index in sorted(grouped.keys()):
        if grouped[index]["path"] != "":
            result.append(grouped[index])
    return result


def load_manifest():
    """读清单。

    两条来源：安装包正文（安装器自己），以及卸载工具自己末尾的清单。

    卸载工具是安装器的一份副本，清单被 `embed_manifest` 追加在它末尾，
    所以它本身就是一个**载荷为空的合法安装包**——`package_manifest()` 一次
    就能同时服务于「安装包」和「卸载工具」两种身份。
    """
    global MANIFEST_TEXT, APP, UI, COMMANDS, UNINSTALL_COMMANDS, FILES, CONFIG_MODULE

    MANIFEST_TEXT = setup.package_manifest()
    if MANIFEST_TEXT is None:
        MANIFEST_TEXT = ""
    if MANIFEST_TEXT == "":
        # 兼容旧版本装出来的目录：那时候清单落在明文文件里。
        record = os.path.join(self_dir(), MANIFEST_NAME)
        if os.path.exists(record):
            handle = open(record, "r")
            if handle is not None:
                MANIFEST_TEXT = handle.read()
                handle.close()
    sections = read_sections(MANIFEST_TEXT)

    APP = {
        "display_name": text_of(sections, "app", "displayname", ""),
        "version": text_of(sections, "app", "version", ""),
        "publisher": text_of(sections, "app", "publisher", ""),
        "exe_name": text_of(sections, "app", "exename", ""),
        "install_subdir": text_of(sections, "app", "installsubdir", ""),
        "after_install": text_of(sections, "app", "afterinstall", ""),
    }
    UI = {
        "window_title": text_of(sections, "ui", "windowtitle", APP["display_name"]),
        "title": text_of(sections, "ui", "title", APP["display_name"]),
        "description": text_of(sections, "ui", "description", ""),
        "icon": text_of(sections, "ui", "icon", ""),
        "install_text": text_of(sections, "ui", "installtext", "安装"),
        "cancel_text": text_of(sections, "ui", "canceltext", "退出"),
        "browse_text": text_of(sections, "ui", "browsetext", "浏览..."),
        "all_users": flag_of(sections, "ui", "allusers", False),
    }
    COMMANDS = read_commands(sections, "commands", "cmd.")
    UNINSTALL_COMMANDS = read_commands(sections, "uninstall", "cmd.")
    CONFIG_MODULE = text_of(sections, "config", "module", "")

    files = setup.package_files()
    if files is None:
        # 卸载副本不带载荷，只能从清单的 [files] 段读。
        files = read_file_list(sections)
    FILES = files


def read_file_list(sections):
    """从清单的 [files] 段读文件路径（按 file.<n>.path 的下标排序）。"""
    if "files" not in sections:
        return []
    grouped = {}
    for key in sections["files"]:
        if not key.startswith("file."):
            continue
        rest = key[len("file."):]
        dot = rest.find(".")
        if dot < 0:
            continue
        index_text = rest[0:dot]
        if index_text < "0" or index_text > "9":
            continue
        field = rest[dot + 1:]
        if field != "path":
            continue
        index = int(index_text)
        grouped[index] = sections["files"][key]
    # 只装 install 不等于 0 的（只随包携带的素材不落盘）。
    result = []
    for index in sorted(grouped.keys()):
        path = grouped[index]
        if path == "":
            continue
        flag = sections["files"].get("file." + str(index) + ".install", "1")
        if flag in ("0", "false", "no"):
            continue
        result.append(path)
    return result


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
        return ""
    for arg in values:
        if arg.startswith(prefix):
            return arg[len(prefix):]
    return ""


def unquote(text):
    if len(text) >= 2 and text[0] == "\"" and text[-1] == "\"":
        return text[1:len(text) - 1]
    return text


def is_absolute(path):
    if path == "":
        return False
    if path[0] == "\\" or path[0] == "/":
        return True
    return len(path) >= 2 and path[1] == ":"


def is_bare_name(path):
    return path != "" and not is_absolute(path) and path.find("\\") < 0 and path.find("/") < 0


def self_dir():
    return os.path.dirname(setup.self_path())


def host_exe():
    """配置模块要的「宿主程序」路径：主程序在安装目录里。

    配置 dll 会把这条路径写进注册表（右键菜单的 command、关联的打开方式），
    所以它必须是**装好之后**的最终路径，不能是安装包自己的位置。
    """
    name = APP["exe_name"]
    if name == "":
        return ""
    return os.path.join(TARGET_DIR, name)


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

    # 卸载是同一个窗口、同一份布局，只有标题不同：让用户确认自己在卸什么。
    title = UI["window_title"]
    if TASK_KIND == "uninstall":
        title = "卸载 " + APP["display_name"]
    WIN = ui.window(title)
    # 宽而矮：向导要读的是路径，横向空间比纵向值钱。
    WIN.width = 720
    WIN.height = 210
    WIN.resizable = False
    WIN.maximizable = False
    # 关窗回调走 `on("close", ...)`，别用 `WIN.close = fn`：`close` 同时是
    # 「关闭窗口」这个方法名，赋值之后 `WIN.close()` 调到的是回调自己，
    # 于是无限递归——症状是关窗后进程不退、一个核 100%。
    WIN.on("close", request_close)

    ROOT = ui.load("setup")
    PAGES = {
        "configPage": find("configPage"),
        "progressPage": find("progressPage"),
        "donePage": find("donePage"),
    }

    if TASK_KIND == "uninstall":
        set_text("title", "卸载 " + APP["display_name"])
        description = find("description")
        if description is not None:
            description.visible = False
    else:
        set_text("title", UI["title"])
        description = find("description")
        if description is not None:
            description.text = UI["description"]
            description.visible = UI["description"] != ""

    # 清单指定的图标随包携带；`ui.icon` 从产物资源区取，不落盘。
    if UI["icon"] != "":
        logo = find("logo")
        if logo is not None:
            logo.icon = ui.icon(UI["icon"])
        WIN.icon = ui.icon(UI["icon"])

    set_text("btnBrowse", UI["browse_text"])
    set_text("btnInstall", UI["install_text"])
    set_text("btnCancel", UI["cancel_text"])
    browse = find("btnBrowse")
    if browse is not None:
        browse.on_click = browse_clicked
    install_button = find("btnInstall")
    if install_button is not None:
        install_button.on_click = start_install_clicked
    cancel_button = find("btnCancel")
    if cancel_button is not None:
        cancel_button.on_click = request_close
    finish_button = find("btnFinish")
    if finish_button is not None:
        finish_button.on_click = finish_clicked

    open_button = find("btnOpen")
    if open_button is not None:
        open_button.text = "打开程序"
        open_button.on_click = open_clicked
        open_button.visible = APP["after_install"] != ""

    finish_button = find("btnFinish")
    if finish_button is not None:
        finish_button.text = "完成"
        finish_button.on_click = finish_clicked

    WIN.set_content(ROOT)


# ── 界面回调 ──
#
# 每一个都收一个 `ev` 参数，即使不用它：`ui` 的事件分发统一传一个事件值
# （点击是 `[x, y]`）。写成零参数时调用会失败，而报错只落在诊断通道里——
# 界面上看起来就是「按钮点了没反应」。这条踩过。

def request_close(ev=None):
    if WORKING:
        return
    if WIN is not None:
        WIN.close()


def browse_clicked(ev=None):
    box = find("dir")
    start = box.text if box is not None else ""
    picked = os.filedialog.folder("选择安装目录", start)
    if picked is not None and picked != "" and box is not None:
        box.text = picked


def current_dir():
    box = find("dir")
    return box.text if box is not None else ""


def start_install_clicked(ev=None):
    start_install()


# ── 进度 ──

def update_progress_bar():
    bar = find("bar")
    if bar is not None:
        bar.value = PROGRESS_VALUE
    label = find("progressText")
    if label is not None:
        percent = int(PROGRESS_VALUE * 100 + 0.5)
        suffix = "  ·  " + PROGRESS_TEXT if PROGRESS_TEXT != "" else ""
        label.text = str(percent) + "%" + suffix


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
    RESULT_MESSAGE = ""
    PROGRESS_VALUE = 0.0
    PROGRESS_TEXT = "正在准备..."
    show_stage("progressPage")
    update_progress_bar()
    # 先让这一帧真的画出来，再开工。安装往往不到一秒，面板还没绘制就跳到
    # 完成页的话，用户看到的是「闪了一下」——他会怀疑到底装没装。
    WIN.after(60, poll_progress)

    thread = threading.Thread("run_task_body", kind)
    if thread.start() == False:
        RESULT_OK = False
        RESULT_MESSAGE = "无法启动安装线程"
        RESULT_DONE = True


def run_task_body(kind):
    """工作线程入口。AiPy 的线程入口必须是模块级函数。"""
    global RESULT_OK, RESULT_MESSAGE, RESULT_DONE

    if kind == "install":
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
        setup.show_message(UI["window_title"], RESULT_MESSAGE, True)
        # 卸载失败也直接关窗：留在界面上没有可做的事，而文件已经删了一部分。
        if has_arg("--uninstall"):
            WIN.close()
            return
        show_stage("configPage")
        return

    # ── 让进度页至少被看见一次 ──
    #
    # 三个文件加几条命令常常不到一秒就跑完；直接把窗口翻到完成页，用户只
    # 看到「闪了一下」，会怀疑到底装成功没有。所以先把进度条走满并显示
    # 「完成」，再留一小段时间让人看清，然后才翻页。
    PROGRESS_VALUE = 1.0
    PROGRESS_TEXT = "完成"
    update_progress_bar()
    WIN.after(400, show_done_page)


def show_done_page(ev=None):
    global WORKING
    WORKING = False
    if TASK_KIND == "uninstall":
        set_text("doneText", "「" + APP["display_name"] + "」已经卸载完成。")
        # 卸载没有「打开程序」可点：程序文件已经删了。
        open_button = find("btnOpen")
        if open_button is not None:
            open_button.visible = False
        set_text("btnFinish", "关闭")
        # 资源管理器被重启过时说明一句：任务栏闪一下是预期行为，不是出错。
        if RESULT_MESSAGE != "":
            set_text("doneText", "「" + APP["display_name"] + "」已经卸载完成。\n"
                                 + RESULT_MESSAGE)
    else:
        set_text("doneText", "「" + APP["display_name"] + "」已经装好，可以开始使用了。")
    show_stage("donePage")


# ── 安装 ──

def start_install():
    global TARGET_DIR, SCOPE_ALL

    directory = current_dir()
    if directory == "":
        setup.show_message(UI["window_title"], "请填写安装目录。", True)
        return

    SCOPE_ALL = UI["all_users"]
    # 判据是「能不能写 HKLM」，不是「令牌是否提权」——两者在 EnableLUA=0
    # 的机器上会背离（普通进程令牌也是 elevated）。
    if SCOPE_ALL and setup.can_write_machine_registry() == False:
        args = "--elevated-retry --dir=\"" + directory + "\""
        if setup.relaunch_elevated(args):
            request_close()
            return
        setup.show_message(UI["window_title"],
                           "安装到「所有用户」需要管理员权限。\n\n"
                           "请右键安装程序，选择「以管理员身份运行」。", True)
        return

    TARGET_DIR = directory
    start_task("install")


def prepare_directory(directory):
    """创建安装目录。清单随后嵌进卸载程序，不在这里落盘。"""
    if os.makedirs(directory) == False:
        return "无法创建安装目录：" + directory
    return ""


def embed_manifest_into(uninstaller):
    """把打包清单追加到卸载程序末尾。返回空串表示成功。"""
    if MANIFEST_TEXT == "":
        return "安装包没有清单"
    return setup.embed_manifest(uninstaller, MANIFEST_TEXT)


def install_one_file(relative):
    target = os.path.join(TARGET_DIR, relative)
    size = setup.package_file_size(relative)
    if size < 0:
        return "安装包里没有文件：" + relative
    # ── 内容相同才跳过，不能只看大小 ──
    # 按大小判断会静默跳过该更新的文件：两个版本的 dll 可以字节数完全相同、
    # 内容不同（实测两个版本的 dll 都是 179200 字节，只差 PE 时间戳）。
    # 症状是「改了代码、装了、还是旧行为」，而安装过程一切正常。
    #
    # 先问大小是最便宜的排除（不同就必然不一样），相同再让 setup 解压比对。
    if os.path.exists(target) and os.path.getsize(target) == size:
        if setup.package_matches(relative, target):
            return ""
    result = setup.package_extract(relative, target)
    if result == "":
        return ""
    # 覆盖失败：写一份 .new 并登记重启替换，本次安装不算失败。
    staged = target + ".new"
    if setup.package_extract(relative, staged) == "" and setup.replace_on_reboot(staged, target):
        return ""
    return result


def do_install():
    directory = TARGET_DIR
    if directory == "":
        return False, "安装目录为空"

    total = len(FILES) + len(COMMANDS) + 6
    done = 0

    report(0.0, "正在准备安装目录...")
    error = prepare_directory(directory)
    if error != "":
        return False, error
    done += 1

    for relative in FILES:
        report(float(done) / float(total), "正在解压 " + relative)
        error = install_one_file(relative)
        if error != "":
            return False, error
        done += 1

    report(float(done) / float(total), "正在生成卸载工具...")
    uninstaller = os.path.join(directory, "uninstall.exe")
    if setup.copy_self_to(uninstaller) != "":
        return False, "无法生成卸载工具"
    done += 1

    # 紧接着把清单嵌进去：副本先有了，才能往它末尾追加。
    report(float(done) / float(total), "正在写入卸载记录...")
    error = embed_manifest_into(uninstaller)
    if error != "":
        return False, error
    done += 1

    # 配置模块先于命令执行：右键菜单/文件关联是「程序已就位」之后才能注册的
    # 系统集成，而清单命令常常依赖它已经写好（比如往上追加值）。
    if CONFIG_MODULE != "":
        report(float(done) / float(total), "正在登记系统集成...")
        # 传 QUIET 是在协商「别拉起 GUI」：模块可能选择启动主程序去注册菜单，
        # 那会在无人值守的机器上留下一个关不掉的进程。模块不认这个标志也无妨，
        # 它只是被忽略。
        error = setup.apply_config(directory, host_exe(), CONFIG_MODULE, SCOPE_ALL,
                                   QUIET)
        if error != "":
            return False, error
        done += 1

    for command in COMMANDS:
        label = command["text"] if command["text"] != "" else command["path"]
        report(float(done) / float(total), label)
        error = run_command(directory, command, False)
        if error != "":
            return False, error
        done += 1

    report(float(done) / float(total), "正在登记卸载入口...")
    error = setup.register_uninstall(APP["display_name"], APP["version"], APP["publisher"],
                                     directory, uninstaller, "--uninstall", SCOPE_ALL)
    if error != "":
        return False, error
    done += 1

    report(1.0, "完成")
    return True, ""


# ── 命令 ──

def expand(text, directory):
    """展开 ${dir} 与 ${root}。

    清单是构建期产物，而「装到哪个盘」「写 HKLM 还是 HKCU」是运行期才知道的。
    """
    root = "HKLM" if SCOPE_ALL else "HKCU"
    return text.replace("${dir}", directory).replace("${root}", root)


def run_command(directory, command, uninstalling):
    exe = expand(command["path"], directory)
    args = expand(command["args"], directory)
    # 相对路径相对安装目录解析；裸文件名（reg.exe）交给系统按 PATH 找。
    if not is_bare_name(exe) and not is_absolute(exe):
        exe = os.path.join(directory, exe)
    if not command["wait"]:
        setup.launch(exe, args, directory)
        return ""
    code = setup.run(exe, args, directory)
    if code == 0:
        return ""
    # 卸载时单条命令失败不拦后续步骤：一条菜单项挂了不该让文件留在盘上。
    if uninstalling or not command["required"]:
        return ""
    label = command["text"] if command["text"] != "" else command["path"]
    return label + " 执行失败（退出码 " + str(code) + "）"


# ── 完成页 ──

def finish_clicked(ev=None):
    """「完成」：关掉向导。

    安装/卸载这时已经全部做完，界面上没有任何还没落地的动作，所以关窗就是
    「这次任务结束了」。进程的退出由 `main()` 在 `WIN.show()` 返回之后统一
    负责——见那里的注释：关窗与退出进程是两件事，只做前者会留下一个还在
    任务管理器里的「安装 AiZip」。
    """
    request_close()


def open_clicked(ev=None):
    """「打开程序」：启动装好的程序，然后关掉安装向导。

    ── 为什么启动完要自己关窗 ──
    用户的意图是「我要用这个程序了」。安装向导留在后面只是需要手动再关一次，
    而那一刻它已经没有任何可做的事（文件装完、集成登记完）。点「打开程序」
    却不消失，是最典型的「多一步」。
    """
    command = expand(APP["after_install"], TARGET_DIR)
    exe = command
    args = ""
    space = command.find(" ")
    if space >= 0:
        exe = command[0:space]
        args = command[space + 1:]
    exe = unquote(exe)
    if exe != "" and not is_absolute(exe):
        exe = os.path.join(TARGET_DIR, exe)
    if exe != "":
        # 先启动再关窗：`setup.launch` 不等待（launchDetached），所以它返回时
        # 目标程序已经独立运行，关掉本窗口不会把它带走。
        setup.launch(exe, args, TARGET_DIR)
    request_close()


# ── 卸载 ──

def run_uninstall():
    """卸载工具入口。

    顺序：撤销系统集成 → 删文件 → 删安装记录 → 安排自删。
    先撤集成再删文件：注册表先断掉指向，界面不会出现「点开报错」的窗口。
    """
    global TARGET_DIR, SCOPE_ALL, TASK_KIND

    TARGET_DIR = self_dir()
    SCOPE_ALL = setup.installed_scope(APP["display_name"], TARGET_DIR, False)
    # 全机安装的卸载项在 HKLM，删它也写 HKLM。判据同安装：真能不能写。
    if SCOPE_ALL and setup.can_write_machine_registry() == False:
        args = "--elevated-retry --mode=uninstall --dir=\"" + TARGET_DIR + "\""
        if setup.relaunch_elevated(args):
            return
    if has_arg("--silent"):
        # 静默卸载没人能点按钮：直接跑完就退出，不建窗口。
        run_uninstall_silent()
        return
    # 卸载也要窗口：`start_task` 会往进度页写文案，没有窗口时
    # `find()` 全返回 None，进度与结果都无处显示。
    TASK_KIND = "uninstall"
    build_window()
    start_task("uninstall")
    WIN.show()


def run_uninstall_silent():
    ok, message = do_uninstall()
    if ok == False:
        setup.exit_process(1, "卸载失败：" + message)
        return
    setup.exit_process(0, "")


def start_install_from_elevated():
    """提权重来的安装请求：直接继续装，不再弹界面。"""
    global TARGET_DIR, SCOPE_ALL

    TARGET_DIR = unquote(arg_value("--dir="))
    SCOPE_ALL = UI["all_users"]
    build_window()
    start_task("install")
    WIN.show()


def do_uninstall():
    directory = TARGET_DIR

    report(0.2, "正在撤销系统集成...")
    if CONFIG_MODULE != "":
        # 先撤配置再删文件：dll 就在安装目录里，删掉之后再也加载不到了。
        # 失败不拦——文件被资源管理器锁住是常态，留着菜单也比留着一堆文件好。
        setup.remove_config(directory, host_exe(), CONFIG_MODULE, SCOPE_ALL)
    for command in UNINSTALL_COMMANDS:
        label = command["text"] if command["text"] != "" else command["path"]
        report(0.2, label)
        run_command(directory, command, True)

    setup.remove_shortcut(APP["display_name"], SCOPE_ALL)
    setup.unregister_uninstall(APP["display_name"], SCOPE_ALL)

    report(0.5, "正在删除文件...")
    # ── 删不掉的先记下来，最后一轮再试 ──
    #
    # 顺序有讲究：先删普通文件、后删 dll。删到 dll 时如果它还被 explorer
    # 映射着，`remove_file_ex` 会重启资源管理器；那一下会让桌面重建，而
    # 此时若还有别的文件没删，它们的句柄状态又要重来一遍。先把不需要重启
    # 的删完，把「要惊动外壳」的留到最后。
    pending = []
    for relative in FILES:
        path = os.path.join(directory, relative)
        if not os.path.exists(path):
            continue
        lowered = relative.lower()
        if lowered.endswith(".dll"):
            pending.append(path)
            continue
        error, _restarted, _shell = setup.remove_file_ex(path, False)
        if error != "":
            pending.append(path)

    # 旧版本把清单写成明文文件；新版本嵌在卸载程序里。清理残留，免得
    # 重装一次之后目录里还留着上一代的记录。
    record = os.path.join(directory, MANIFEST_NAME)
    if os.path.exists(record):
        error, _restarted, _shell = setup.remove_file_ex(record, False)
        if error != "":
            pending.append(record)

    restarted_explorer = False
    shell_broken = False
    if len(pending) > 0:
        report(0.7, "正在释放被占用的文件...")
        still = []
        for path in pending:
            error, restarted, shell = setup.remove_file_ex(path, True)
            if restarted:
                restarted_explorer = True
            if not shell:
                shell_broken = True
            if error != "":
                still.append(path)
        # ── 重启过 explorer 之后要再扫一遍 ──
        #
        # 重启那一刻所有 shell 扩展的句柄都放开了，之前「没被占用却报失败」
        # 的文件（只读属性、杀毒软件短暂锁）往往也能删掉。再扫一遍比逐条
        # 判断原因便宜，而且能把「删了一半」的状态收敛成一个数字。
        #
        # 判据是 `restarted`（结束过 explorer），**不是** `shell`——桌面没能
        # 回来的情况下句柄同样已经释放，重扫仍有意义；用后者会把这次机会
        # 一起丢掉，留下一堆本可以删掉的文件。
        if restarted_explorer:
            pending = []
            for relative in FILES:
                path = os.path.join(directory, relative)
                if os.path.exists(path):
                    pending.append(path)
            still = []
            for path in pending:
                error, _restarted, shell = setup.remove_file_ex(path, False)
                if not shell:
                    shell_broken = True
                if error != "":
                    still.append(path)
        for path in still:
            # 真删不掉的挂到重启，不因为一个文件中断整场卸载。
            setup.delete_on_reboot(path)

    report(0.8, "正在清理目录...")
    # 只收回空掉的子目录；目录本身留给收尾脚本——它要等本进程退出。
    for relative in subdirectories_of(FILES):
        setup.remove_empty_dir(os.path.join(directory, relative))
    # uninstall.exe 正在运行，原地删必然失败。收尾脚本在退出后删它，再收回空目录。
    setup.schedule_cleanup(directory, [])

    report(1.0, "卸载完成")
    # 这句话经 `run_task_body` 落到 RESULT_MESSAGE，由完成页决定要不要显示。
    # 直接在这里赋值没用：`run_task_body` 紧接着会覆盖它。
    #
    # 桌面没能恢复时**必须说**：那是用户唯一会看到的异常，而且他不知道该
    # 自己运行 explorer。放在最前面，压过「已重启」那句。
    if shell_broken:
        return True, ("桌面没能自动恢复（资源管理器已重启但未出现任务栏）。"
                      "请按 Ctrl+Shift+Esc 打开任务管理器，运行 explorer.exe。")
    if restarted_explorer:
        return True, "已重启资源管理器，右键菜单组件已被释放。"
    return True, ""


def last_separator(text):
    cut = -1
    index = 0
    while index < len(text):
        ch = text[index]
        if ch == "\\" or ch == "/":
            cut = index
        index += 1
    return cut


def subdirectories_of(files):
    """文件表里出现过的子目录，深的在前。"""
    dirs = []
    for relative in files:
        cut = last_separator(relative)
        if cut <= 0:
            continue
        parent = relative[0:cut]
        if parent not in dirs:
            dirs.append(parent)
    decorated = []
    for item in dirs:
        depth = item.count("\\") + item.count("/")
        decorated.append(str(depth) + "|" + item)
    decorated.sort()
    decorated.reverse()
    ordered = []
    for entry in decorated:
        bar = entry.find("|")
        ordered.append(entry[bar + 1:])
    return ordered


# ── 入口 ──

def main():
    global TARGET_DIR, SCOPE_ALL, QUIET

    load_manifest()
    if MANIFEST_TEXT == "":
        setup.show_message("安装程序",
                           "这个程序没有携带安装内容。\n\n"
                           "请确认用的是打包好的安装包，而不是安装器本体。", True)
        return

    if has_arg("--uninstall"):
        run_uninstall()
        return

    # ── 双击卸载工具：进卸载，不要当安装包 ──
    #
    # 卸载工具就是安装器本体的副本，只不过清单里没有载荷。用户双击它时命令行
    # 一个参数都没有，只看参数会把它当安装包、再弹一次安装界面——他就永远
    # 找不到「卸载」。
    #
    # 判据用「有没有可安装的文件」而不是文件名：真正的安装包一定带载荷。
    # 清单里全是 install=0 的素材包除外，那种包本来也不该装东西。
    if setup.package_has_payload() == False:
        run_uninstall()
        return

    if has_arg("--elevated-retry"):
        start_install_from_elevated()
        return

    # 静默安装：无人值守部署没人能点按钮，装完就退出。
    # `--dir=` 可指定目录；不给就用默认策略（优先非系统盘）。
    #
    # 失败时**不弹消息框**：模态框要等一个永远不会来的点击，部署脚本会无限期
    # 挂住——进程还活着，连超时都不触发。原因写 stderr，退出码给 1。
    if has_arg("--silent"):
        QUIET = True
        directory = unquote(arg_value("--dir="))
        if directory == "":
            directory = setup.default_install_dir(APP["install_subdir"])
        TARGET_DIR = directory
        SCOPE_ALL = UI["all_users"]
        # ── 要写 HKLM 却没提权：直接失败，不要装出半套 ──
        #
        # 静默路径没法弹 UAC（没人点「是」），而清单要求所有用户时必然会去
        # 写 HKLM。不拦的话，文件与卸载项都装好了、只有系统集成那一步拿到
        # 「拒绝访问」，用户得到一个没有右键菜单、却显示「安装成功」的程序。
        #
        # 早先这里不判，因为「所有用户」只是文件与卸载项的范围。现在动态
        # 菜单的 CLSID 必须在 HKLM，这条就变成硬前提了。
        if SCOPE_ALL and setup.can_write_machine_registry() == False:
            setup.exit_process(
                1, "安装失败：这份安装包需要写入 HKLM（所有用户），"
                   "静默安装必须在提权后的环境里运行。")
            return
        ok, message = do_install()
        if ok == False:
            setup.exit_process(1, "安装失败：" + message)
            return
        setup.exit_process(0, "")
        return

    TARGET_DIR = setup.default_install_dir(APP["install_subdir"])
    build_window()
    box = find("dir")
    if box is not None:
        box.text = TARGET_DIR
    show_stage("configPage")
    WIN.show()


# ── 关窗之后必须结束进程 ──
#
# `WIN.show()` 在窗口销毁后返回，但「返回 main」不保证进程退出：脚本用到的
# 后台线程（`threading.Thread` 的 worker 池不分离）、图形子系统里的排帧线程，
# 都可能让进程留在任务管理器里。用户看到的是「界面关掉了，但那个『安装 AiZip』
# 还在」——他下一次点安装时还会撞上「文件被占用」。
#
# 这条路径是卸载程序的收尾：它要删自己，而把自己留在内存里就永远删不掉。
# 所以关窗即结束进程，不给「关了一半」留余地。
#
# 静默路径不走这里（它们自己调 `setup.exit_process`），所以不会出现
# 「退出码被覆盖」。失败诊断已经在各自的路径上写进 stderr 了，这里只保证
# 退出码。`main()` 里那些 return 都是「已经处理完、不需要界面」的分支。

main()
setup.exit_process(0, "")

