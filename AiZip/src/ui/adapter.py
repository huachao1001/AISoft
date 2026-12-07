"""列表适配器：把当前目录的子项表绑到 `ListView` 上。

── 为什么单独一个模块 ──
适配器是 ui 的扩展点（`ui.adapter()` 返回一个 C++ 定义的基类），与主窗口
的生命周期无关。它只认「谁给我数据」（`owner.rows`）和「一行怎么画」，
所以既不导入主窗口，也不被主窗口的具体实现牵着走。
"""

import ui

import src.ui.entries as entries
import src.core.util as util


class EntryAdapter(ui.adapter()):
    """把当前目录的子项表绑到列表上。

    ── 为什么 get_item 返回 dict 而不是字符串 ──
    ui.list 的 items 只能是字符串，而这里一行要显示五个字段。所以要给
    get_item 一个 dict、再让 bind_view 自己拆——这是 ui 支持多列的唯一
    通道（见 ui 文档的适配器协议）。
    """

    def __init__(self, owner):
        self.owner = owner

    def get_count(self):
        return len(self.owner.rows)

    def get_item(self, index):
        return self.owner.rows[index]

    def create_view(self, index):
        return ui.load("layouts/row")

    def bind_view(self, view, index, item):
        name = view.find("name")
        kind = view.find("type")
        size = view.find("size")
        mtime = view.find("mtime")

        # ── 先把这一行的五项全部算好，再一次性写进视图 ──
        #
        # 早先是「算一项写一项」，而图标那一行会抛：没有扩展名的文件拼出来
        # 是 `file:`，`ui.icon` 认不出它、当场报错。异常把 `bind_view` 从
        # 中间掐断之后，后面三项**保留着这个视图上一次绑的那一行**——
        # 画面上的症状正是用户报的「文件与文件夹串台、图标也错」：名称是
        # 新的，类型/大小/时间是上一行的。
        #
        # 所以顺序必须是「先全部算完，再全部写入」。任何一项算不出来都只
        # 影响它自己，不会让整行停在半路。
        display = item["display"]
        icon = entries.icon_for(item)
        kind_text = entries.type_name_for(item["path"], item["is_dir"])
        if item["is_dir"]:
            # 目录没有大小可言，留空比写「0 B」干净——0 会被读成「空目录」。
            size_text = ""
        else:
            size_text = util.format_size(item["size"])
        mtime_text = util.format_time(item["mtime"])

        name.text = display
        # 图标与名称在同一个格子里：目录走 shell 的黄色文件夹，文件按
        # 扩展名问 shell 要关联图标（与资源管理器里那张一致）。
        name.icon = icon
        kind.text = kind_text
        size.text = size_text
        mtime.text = mtime_text

    def recycle_view(self, view, index):
        # 复用的视图会带着上一行的状态（文字、图标）。bind_view 每次都会
        # 重设全部四项，所以这里不必逐项清空；留空是刻意的——一个假装
        # 清状态的实现只会掩盖「bind_view 漏了一项」。
        pass
