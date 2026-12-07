"""单实例：让第二次启动把请求转给已在跑的窗口。

── 为什么需要 ──
右键选中十个文件时，资源管理器为**每个**文件各起一个进程（静态动词没有
`%*`，只有 `%1`）。十个进程就是十个窗口。

── 做法 ──
1. `os.dll.mutex("AIZip.SingleInstance")`：拿到 1 说明我是第一个，可以正常
   启动；拿到 0 说明已经有一个在跑，那一个才是「收集者」。
2. 后到的进程把「动作 + 路径」写进一个收件箱文件，然后退出。
3. 收集者在启动后等一小会儿（系统把同批进程拉起来需要时间），把收件箱
   读空、合并路径，只执行一次。

── 为什么不用「把窗口拉到前台」了事 ──
那样第二个进程只能告诉第一个「有人又点了一次」，却传不了「点了哪些文件」。
收件箱是唯一能把路径带过去的东西，而路径正是右键菜单的全部内容。

── 与 os.tray 的关系 ──
托盘是另一条启动路径（常驻）。两者都用这把锁，所以托盘已经在跑时右键
不会开出第二个窗口。
"""

import os
import os.path

import os.dll

import src.core.launch as launch


INSTANCE_NAME = "AIZip.SingleInstance"
INBOX_DIR_NAME = "AiZip.inbox"

# 空动作（「用爱压打开...」那一项的参数）在请求文件里的占位符。
#
# 空串没法直接写：请求文件的第二行是 `explicit`，留一个空行会让
# `read_request` 把 action 读成下一个字段、路径整段丢失（见 write_request
# 的注释）。这个字符串不可能是真实动作——所有动作都以 `-` 开头。
EMPTY_ACTION = "<none>"

# 每轮等这么久，够系统把同批进程拉起来。原版就是这个数。
SETTLE_MS = 150
# 上限：异常情况下不至于一直等。
MAX_WAIT_MS = 2000


def temp_dir():
    """收件箱放哪。

    ── 为什么不用 os.environ ──
    AiPy 的 `os` 库只有 listdir / makedirs / remove，没有 `environ`。
    `%TEMP%` 拿不到，所以用「程序所在目录」下的 `.inbox`——它一定可写
    （能跑说明在那儿有读权限，而安装目录通常也可写；不能写时这条路径
    会静默降级成「没有单实例」，见 acquire 的注释）。
    """
    import sys
    exe = sys.executable()
    directory = launch.parent_dir(exe.replace("\\", "/"))
    if directory == "":
        return ""
    return os.path.join(directory, INBOX_DIR_NAME)


def claim():
    """尝试成为唯一实例。

    返回 True 表示「我是第一个，该我干活」；False 表示「已经有人在跑，
    请求已转交」。
    """
    state = os.dll.mutex(INSTANCE_NAME)
    if state == 1:
        return True
    if state == 0:
        return False
    # -1：库不可用（比如不是 Windows）。降级成「允许启动」比拒绝启动好——
    # 单实例是体验优化，不该成为「程序打不开」的理由。
    return True


def release():
    """交出锁。收集窗口结束后立刻释放。

    ── 为什么要主动释放而不是等进程退出 ──
    原版的做法：锁只覆盖「收集同批进程」那一小段时间。持有到进程退出会让
    「对话框开着时再右键」白等一次收集超时（2 秒）。
    """
    os.dll.mutex_release(INSTANCE_NAME)


def forward(action, paths, explicit):
    """把请求写进收件箱，留给收集者取。

    ── 文件名为什么要带时间戳 ──
    同批进程几乎同时启动，只按固定文件名会撞名（两个进程写同一个文件，
    后者覆盖前者，用户丢了一个文件）。`time.monotonic()` 是毫秒级的单调
    时钟，两个进程取到的值不同，而它不需要进程 API。
    """
    directory = temp_dir()
    if directory == "":
        return False
    if not os.path.isdir(directory):
        os.makedirs(directory)
    import time
    stamp = time.monotonic()
    name = "req_" + str(int(stamp * 1000)) + "_" + str(len(paths)) + ".txt"
    return write_request(os.path.join(directory, name), action, paths, explicit)


def write_request(path, action, paths, explicit):
    """请求文件的三段：动作、是否显式、路径表。

    ── `explicit` 为什么要传过来 ──
    它是「用户写了开关」与「按后缀猜出来的」之分，而这两者的界面后果不同：
    双击压缩包 → 打开浏览；`-extract` → 问解到哪。不传的话，第二个进程的
    「打开包」请求会被收集者当成「解压」处理——用户双击一个 zip，屏幕上
    却弹出解压对话框。

    ── 空动作必须写成占位符，不能留空行 ──
    菜单第一项是「用爱压打开...」，它的参数**就是空串**（意思是「按后缀
    推断 / 打开看看」）。早先这里直接 `write(action + "\\n")`，于是文件
    第一行是空的；而 `read_request` 会过滤空行，整份请求因此**错位一行**：

        写出:  "" / "0" / "C:\\a.zip"
        读回:  action="0"  paths=[]        ← 路径全丢了

    结果是主进程拿到一个「动作是 0、没有任何路径」的请求，走到
    `paths[0]` 那一步时看到的是空列表——用户点「用爱压打开」或「压缩」，
    屏幕上却弹出「这不是压缩文件」。判据必须是「读回与写出一字不差」。
    """
    handle = open(path, "w", "utf-8")
    handle.write((action if action != "" else EMPTY_ACTION) + "\n")
    handle.write("1\n" if explicit else "0\n")
    for item in paths:
        handle.write(item + "\n")
    handle.close()
    return True


def drain():
    """取走收件箱里的全部请求并删除文件。

    返回「请求表」，每个元素是 (动作, 路径表)。
    """
    directory = temp_dir()
    if directory == "" or not os.path.isdir(directory):
        return []
    requests = []
    for name in os.listdir(directory):
        if not name.startswith("req_"):
            continue
        full = os.path.join(directory, name)
        request = read_request(full)
        if request is not None:
            requests.append(request)
        os.remove(full)
    return requests


def read_request(path):
    handle = open(path, "r", "utf-8")
    text = handle.read()
    handle.close()
    lines = []
    for raw in text.split("\n"):
        stripped = raw.strip()
        if stripped != "":
            lines.append(stripped)
    if len(lines) < 2:
        return None
    # 空动作写成了占位符（见 EMPTY_ACTION），读回来要还原成空串——上层
    # 判「没有显式开关」用的正是 `action == ""`。
    action = lines[0]
    if action == EMPTY_ACTION:
        action = ""
    explicit = lines[1] == "1"
    paths = []
    for i in range(2, len(lines)):
        paths.append(lines[i])
    return (action, paths, explicit)


def merge(requests):
    """把多条请求合成一条：动作与「是否显式」取先到的，路径依次拼接。

    ── 为什么 explicit 也跟着第一条 ──
    动作与它是一对：`-extract` + explicit=False 的意思是「打开看看」，
    配上另一条请求的 explicit=True 就会变成「问我要解到哪」。两者必须
    同源，否则合成出来的请求是一个不存在于任何单个进程里的组合。
    """
    action = ""
    explicit = False
    paths = []
    for request in requests:
        if len(request[1]) == 0:
            continue
        if len(paths) == 0:
            action = request[0]
            explicit = request[2]
        for item in request[1]:
            paths.append(item)
    return (action, paths, explicit)
