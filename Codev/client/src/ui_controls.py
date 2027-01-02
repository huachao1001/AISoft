"""页面共用的弹窗与锚定弹出菜单控制器。"""

import agentui
import ui

from src.common import _px
from src.ui_utils import clamp_popup_origin


def chat_view():
    return agentui.chat_preview()


class DialogPresenter:
    """统一创建居中模态窗口，复用应用图标、窗口归属与关闭回调。"""

    def __init__(self, app):
        self.app = app

    def present(self, title, content, width, height, on_key, on_close):
        dialog = ui.window(title)
        if self.app.app_icon is not None:
            dialog.icon = self.app.app_icon
        dialog.owner = self.app.win
        dialog.width = width
        dialog.height = height
        dialog.center_on_screen = True
        dialog.resizable = False
        dialog.maximizable = False
        dialog.set_content(content)
        dialog.key = on_key
        dialog.close = on_close
        if not dialog.present():
            return None
        return dialog


class PopupController:
    """统一显示/隐藏带边距约束的锚定弹出菜单。"""

    def __init__(self, app):
        self.app = app

    def show_anchored(self, menu, popup_name, x, y, width, height,
                      popup_w, popup_h):
        popup = menu.find(popup_name)
        origin = clamp_popup_origin(x, y, width, height, popup_w, popup_h)
        popup.x = _px(origin[0])
        popup.y = _px(origin[1])
        menu.visible = True
        self.app.win.layout()
        self.app.win.invalidate()

    def hide(self, menu):
        if menu.visible:
            menu.visible = False
            self.app.win.invalidate()
