"""所选模型连接测试与结果状态。"""

import time

import src.codex_data as codex_data
import src.model_store as model_store
from src.common import _truncate_text



class ModelTest:
    """所选模型连接测试与结果状态。"""

    def __init__(self, app):
        self.app = app

    def _start_model_test(self):
        if (self.app.model_test_run is not None and
                not self.app.model_test_run.get("finished", False)):
            self.app.show_toast("连接测试正在进行")
            return
        provider = self.app.model_state._provider_at_selection()
        model = self.app.model_state._model_at_selection()
        if provider is None or model is None:
            self.app.show_toast("请先选择 Provider 和模型")
            return
        if str(provider.get("base_url", "")).strip() == "":
            self.app.show_toast("请先填写 Provider 的 Base URL")
            return
        choice = {
            "provider": provider,
            "model": model,
            "provider_id": provider.get("id", ""),
            "model_id": model.get("id", ""),
        }
        cwd = self.app.project_state._current_project_cwd()
        try:
            run = self.app.codex.start_run(cwd, "Reply with exactly OK.", "",
                                       choice, "test", "", {})
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.app.model_store)
            self.app.model_test_state = "error"
            self.app.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.app.win.invalidate()
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                run.get("error_text", "") or "无法启动测试", self.app.model_store)
            self.app.model_test_state = "error"
            self.app.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.app.win.invalidate()
            return
        self.app.model_test_run = run
        self.app.model_test_state = "running"
        self.app.model_test_message = "正在测试连接…"
        self.app.model_test_started = time.time()
        self.app.win.invalidate()

    def _finish_model_test(self, run):
        if run is None or run is not self.app.model_test_run:
            return
        self.app.model_test_run = None
        if run.get("cancelled", False):
            self.app.model_test_state = ""
            self.app.model_test_message = "测试已停止"
            self.app.win.invalidate()
            return
        error_text = model_store.sanitize_text(
            run.get("error_text", "") or "", self.app.model_store)
        warnings = run.get("warnings", [])
        if error_text == "" and run.get("exit_code", 0) != 0 and len(warnings) > 0:
            error_text = model_store.sanitize_text(
                str(warnings[len(warnings) - 1]), self.app.model_store)
        if error_text == "" and run.get("exit_code", 0) != 0:
            error_text = "Codex CLI 返回退出码 " + str(run.get("exit_code", -1))
        if error_text != "":
            self.app.model_test_state = "error"
            self.app.model_test_message = "连接失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 120), 110)
        else:
            answer = ""
            messages = run.get("messages", [])
            if len(messages) > 0:
                answer = model_store.sanitize_text(
                    str(messages[len(messages) - 1]), self.app.model_store)
            self.app.model_test_state = "ok"
            self.app.model_test_message = "连接成功"
            if answer.strip() != "":
                self.app.model_test_message = (
                    "连接成功：" + _truncate_text(
                        codex_data.collapse_text(answer, 64), 72))
        self.app.win.invalidate()
