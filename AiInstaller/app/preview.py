# 安装界面预览（不装任何东西）。
#
# ── 它是干什么的 ──
#
# 用**同一份** `assets/setup.xml` 建出真实的窗口，填入一份假清单，然后让
# 「安装」按钮走一遍**接近真实节奏**的模拟流程。改界面时看它，不必打真安装
# 包，也不会往磁盘上写任何东西。
#
# 为什么不做成独立的一套布局：那样预览与真安装器会各改一次，而「预览好看、
# 真装难看」正是这类工具最常见的失效方式。
#
# ── 怎么用 ──
#
#   AiSetupPreview.exe                    配置页，点「安装」看完整流程
#   AiSetupPreview.exe --page=progress    直接停在进度页
#   AiSetupPreview.exe --page=done        直接停在完成页
#   AiSetupPreview.exe --check-browse     启动即弹目录对话框（验证接线）
#
# ── 模拟的节奏 ──
#
# 每一步的耗时按「这一步真的在干什么」来定：解压大文件慢、写注册表快。
# 全用同一个间隔的话，进度条看起来像在走秒表，而不是在装东西。
import os.filedialog
import sys
import ui

# ── 假清单：只影响显示，不参与任何安装动作 ──
APP = {
    "display_name": "示例应用",
    "version": "1.2.3",
    "publisher": "示例公司",
    "exe_name": "Example.exe",
    "after_install": "Example.exe",
}
UI = {
    "window_title": "示例应用 安装向导",
    "title": "示例应用",
    "description": "这是一个只用来预览界面的示例，不会真的安装任何东西。",
    "icon": "",
    "install_text": "安装",
    "cancel_text": "退出",
    "browse_text": "浏览...",
}

WIN = None
ROOT = None
PAGES = {}
DIR_TEXT = "D:\\AISoft\\Example"
WORKING = False
PROGRESS = 0.0
PROGRESS_TEXT = ""

# (文案, 占多少进度, 停留多久毫秒)。秒数照真实安装的观感给：
# 解压 1.4 MB 的 exe 要等一会儿，写注册表几乎瞬间。
STEPS = [
    ("正在准备安装目录...", 0.04, 220),
    ("正在解压 Example.exe", 0.30, 900),
    ("正在解压 config\\settings.ini", 0.10, 320),
    ("正在解压 assets\\logo.png", 0.08, 260),
    ("正在生成卸载工具...", 0.08, 380),
    ("正在登记系统集成...", 0.14, 620),
    ("正在登记卸载入口...", 0.06, 240),
    ("正在收尾...", 0.10, 300),
]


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

    WIN = ui.window(UI["window_title"])
    # 与正式安装器同一尺寸：预览的意义就是看真实版面。
    WIN.width = 720
    WIN.height = 210
    WIN.resizable = False
    WIN.maximizable = False

    ROOT = ui.load("setup")
    PAGES = {
        "configPage": find("configPage"),
        "progressPage": find("progressPage"),
        "donePage": find("donePage"),
    }

    set_text("title", UI["title"])
    description = find("description")
    if description is not None:
        description.text = UI["description"]
        description.visible = UI["description"] != ""

    # 预览没有随包图标，隐藏那个图片位而不是留一个空方块。
    logo = find("logo")
    if logo is not None:
        logo.visible = UI["icon"] != ""

    set_text("btnBrowse", UI["browse_text"])
    set_text("btnInstall", UI["install_text"])
    set_text("btnCancel", UI["cancel_text"])

    box = find("dir")
    if box is not None:
        box.text = DIR_TEXT

    browse = find("btnBrowse")
    if browse is not None:
        browse.on_click = browse_clicked
    install_button = find("btnInstall")
    if install_button is not None:
        install_button.on_click = start_clicked
    cancel_button = find("btnCancel")
    if cancel_button is not None:
        cancel_button.on_click = close_clicked
    open_button = find("btnOpen")
    if open_button is not None:
        open_button.text = "打开程序"
        open_button.on_click = close_clicked
        open_button.visible = APP["after_install"] != ""
    finish_button = find("btnFinish")
    if finish_button is not None:
        finish_button.text = "完成"
        finish_button.on_click = close_clicked

    WIN.set_content(ROOT)


def close_clicked(ev=None):
    if WORKING:
        return
    if WIN is not None:
        WIN.close()


def browse_clicked(ev=None):
    """调真实目录对话框。

    这一步就是正式安装器的同一条路径——预览里能弹、正式安装器不能弹，
    说明问题出在按钮接线而不是对话框。
    """
    global DIR_TEXT
    box = find("dir")
    start = box.text if box is not None else ""
    picked = os.filedialog.folder("选择安装目录", start)
    if picked is not None and picked != "":
        DIR_TEXT = picked
        if box is not None:
            box.text = picked


# ── 模拟进度 ──

def update_progress_bar():
    bar = find("bar")
    if bar is not None:
        bar.value = PROGRESS
    label = find("progressText")
    if label is not None:
        percent = int(PROGRESS * 100 + 0.5)
        suffix = "  ·  " + PROGRESS_TEXT if PROGRESS_TEXT != "" else ""
        label.text = str(percent) + "%" + suffix


def start_clicked(ev=None):
    global WORKING, PROGRESS, PROGRESS_TEXT
    WORKING = True
    PROGRESS = 0.0
    PROGRESS_TEXT = "正在准备..."
    show_stage("progressPage")
    update_progress_bar()
    WIN.after(120, step_tick)


def step_tick(ev=None):
    """按 STEPS 的顺序推进：文案换了才停够那一步的时长。

    进度值直接来自「已完成步骤的权重之和」，所以进度条的长度与文案是同一
    组数据算出来的——不会出现「进度 90% 却还写着准备目录」这种对不上。
    """
    global PROGRESS, PROGRESS_TEXT, WORKING

    done = 0.0
    for index in range(len(STEPS)):
        weight = STEPS[index][1]
        if PROGRESS < done + weight - 1e-9:
            # 还在这一步：更新文案并停这一步的时长，然后推进到它的末尾。
            PROGRESS_TEXT = STEPS[index][0]
            PROGRESS = done + weight
            update_progress_bar()
            WIN.after(STEPS[index][2], step_tick)
            return
        done += weight

    # 全部走完。
    WORKING = False
    PROGRESS = 1.0
    PROGRESS_TEXT = "完成"
    update_progress_bar()
    set_text("doneText", "「" + APP["display_name"] + "」已经装好，可以开始使用了。")
    show_stage("donePage")


def show_page(name):
    """`--page=progress|done` 直接停在某一页，便于逐页核对版面。"""
    global PROGRESS, PROGRESS_TEXT
    if name == "progress":
        PROGRESS = 0.62
        PROGRESS_TEXT = "正在解压 Example.exe"
        update_progress_bar()
        show_stage("progressPage")
    elif name == "done":
        set_text("doneText", "「" + APP["display_name"] + "」已经装好，可以开始使用了。")
        show_stage("donePage")


def auto_browse(ev=None):
    """启动参数 `--check-browse` 时自动点一次浏览。

    用来验证「按钮接线 + 对话框」这一段是否通：手动点按钮需要鼠标，而这是
    唯一能在自动化里复现那条路径的办法。不自动关窗——关窗会连带关掉刚弹出的
    对话框，验证就白做了。
    """
    browse_clicked(None)


def main():
    build_window()
    show_stage("configPage")
    args = sys.argv()
    if args is not None:
        for arg in args:
            if arg == "--check-browse":
                WIN.after(300, auto_browse)
            elif arg == "--page=progress":
                show_page("progress")
            elif arg == "--page=done":
                show_page("done")
    WIN.show()


main()
