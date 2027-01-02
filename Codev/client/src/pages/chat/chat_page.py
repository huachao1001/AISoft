"""聊天页功能组合与页面级命中/点击分发。"""

import src.common as common
from src.agent.turn_inputs import can_share_turn



class ChatPage:
    """聊天页功能组合与页面级命中/点击分发。"""

    def __init__(self, app):
        self.app = app

    def chat_page_hover_target(self, x, y, width, height):
        right = width - 4
        input_top = common._input_top(height)
        if common._in_rect(x, y, 274, 40, 32, 34):
            return "plus"
        if common._in_rect(x, y, right - 72, 40, 52, 32):
            return "chat_menu"
        sx = self.app.composer_box_x + self.app.composer_box_width - 60
        if common._in_rect(x, y, sx, input_top + 116, 48, 27):
            return "send"
        rects = self.app.chat_model_picker._selector_rects(height)
        sel = rects[0]
        if common._in_rect(x, y, sel[0], sel[1], sel[2], sel[3]):
            return "model_selector"
        ar = rects[1]
        if common._in_rect(x, y, ar[0], ar[1], ar[2], ar[3]):
            return "access"
        tool = common._tool_hit(x, y, input_top, sx, self.app.composer_box_x - 7)
        if tool != "":
            return "tool_" + tool
        return ""

    def handle_chat_surface_click(self, x, y, width, height):
        right = width - 4
        input_top = common._input_top(height)
        if common._in_rect(x, y, 274, 40, 32, 34):
            self.app.chat_sessions._new_codex_session()
            return
        if common._in_rect(x, y, right - 72, 40, 52, 32):
            self.app.chat_sessions._refresh_sessions("", "", self.app.new_session)
            size = self.app.design_client_size()
            self.app.chat_history._sync_chat_preview(size[0], size[1], False)
            self.app.chat_list.notify()
            self.app.win.invalidate()
            self.app.show_toast("已刷新会话列表")
            return
        sx = self.app.composer_box_x + self.app.composer_box_width - 60
        if common._in_rect(x, y, sx, input_top + 116, 48, 27):
            if (self.app.active_run is not None and
                    not self.app.active_run.get("finished", False) and
                    not (self.app.composer_active and can_share_turn(self.app.active_run))):
                self.app.chat_run._stop_active_run()
            else:
                self.app.chat_composer.on_composer_submit(self.app.composer_input.text)
            return
        rects = self.app.chat_model_picker._selector_rects(height)
        sel = rects[0]
        if common._in_rect(x, y, sel[0], sel[1], sel[2], sel[3]):
            self.app.chat_access._close_access_popup()
            self.app.chat_model_picker.focus_selected()
            self.app.reasoning_hover = -1
            self.app.model_popup_hover_side = ""
            self.app.model_popup_hover_row = -1
            self.app.model_selector_open = True
            self.app.hover = ""
            self.app.file_tips.hide_file_tip()
            self.app.model_popup_view.visible = True
            self.app.model_popup_view.x = 0
            self.app.model_popup_view.y = 0
            self.app.model_popup_view.width = common._px(width)
            self.app.model_popup_view.height = common._px(height)
            self.app.win.layout()
            self.app.win.invalidate()
            return
        ar = rects[1]
        if common._in_rect(x, y, ar[0], ar[1], ar[2], ar[3]):
            self.app.chat_access._open_access_popup()
            return
        tool = common._tool_hit(x, y, input_top, sx, self.app.composer_box_x - 7)
        if tool == "attach":
            self.app.chat_composer.attachments.browse()
        elif tool == "mic":
            self.app.show_toast("按住说话")
