# 安装界面预览（不装任何东西）。
#
# ── 它是干什么的 ──
#
# 用**同一份** `assets/setup.xml` 建出真实的窗口，填入一份假清单，然后让
# 「安装」按钮走模拟进度、「浏览」按钮调真实目录对话框。改界面时看它，
# 不必打一个真安装包，也不会往磁盘上写任何东西。
#
# 为什么不做成独立的一套布局：那样预览与真安装器会各改一次，而「预览好看、
# 真装难看」正是这类工具最常见的失效方式。
#
# ── 怎么用 ──
#
#   AiInstallerPreview.exe
#
# 三个页面靠按钮切换：安装 → 进度（模拟）→ 完成；取消/完成关窗。
# 浏览按钮会真的弹出选目录对话框——如果这里能弹、正式安装器不能弹，
# 问题就不在对话框本身。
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
STEPS = [
    "正在准备安装目录...",
    "正在解压 Example.exe",
    "正在解压 config\\settings.ini",
    "正在生成卸载工具...",
    "正在登记系统集成...",
    "正在登记卸载入口...",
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
    WIN.after(180, step_tick)


def step_tick(ev=None):
    """每 180ms 推进一步，走到 100% 就翻到完成页。"""
    global PROGRESS, PROGRESS_TEXT, WORKING

    step = int(PROGRESS * len(STEPS))
    if step >= len(STEPS):
        WORKING = False
        PROGRESS = 1.0
        PROGRESS_TEXT = "完成"
        update_progress_bar()
        set_text("doneText", "「" + APP["display_name"] + "」已经装好，可以开始使用了。")
        show_stage("donePage")
        return

    PROGRESS_TEXT = STEPS[step]
    PROGRESS = float(step + 1) / float(len(STEPS))
    update_progress_bar()
    WIN.after(180, step_tick)


def auto_browse(ev=None):
    """启动参数 `--check-browse` 时自动点一次浏览。

    用来验证「按钮接线 + 对话框」这一段是否通：手动点按钮需要鼠标，而这是
    唯一能在自动化里复现那条路径的办法。不自动关窗——关窗会连带关掉刚弹出的
    对话框，验证就白做了。
    """
    browse_clicked(None)


def show_page(name):
    """`--page=progress|done` 直接停在某一页，便于逐页核对版面。"""
    global PROGRESS, PROGRESS_TEXT
    if name == "progress":
        PROGRESS = 0.55
        PROGRESS_TEXT = "正在解压 Example.exe"
        update_progress_bar()
        show_stage("progressPage")
    elif name == "done":
        set_text("doneText", "「" + APP["display_name"] + "」已经装好，可以开始使用了。")
        show_stage("donePage")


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




