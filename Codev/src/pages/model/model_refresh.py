"""模型服务页刷新模型列表流程。"""

import os

import process

import src.model_store as model_store
from src.common import _truncate_text


def _curl_executable():
    for directory in os.getenv("PATH", "").split(";"):
        directory = directory.replace('"', "")
        if len(directory) > 2 and directory[1] == ":":
            path = os.path.join(directory, "curl.exe")
            if os.path.isfile(path):
                return path
    fallback = "C:\\Windows\\System32\\curl.exe"
    if os.path.isfile(fallback):
        return fallback
    return ""


class ModelRefresh:
    """模型服务页刷新模型列表流程。"""

    def __init__(self, app):
        self.app = app

    def _launch_model_refresh_url(self):
        if self.app.model_refresh_index >= len(self.app.model_refresh_urls):
            self.app.model_refresh_proc = None
            self.app.model_refresh_state = "error"
            self.app.model_refresh_message = self.app.model_refresh_error
            if self.app.model_refresh_message == "":
                self.app.model_refresh_message = "获取模型列表失败"
            self.app.show_toast(self.app.model_refresh_message)
            self.app.win.invalidate()
            return
        url = self.app.model_refresh_urls[self.app.model_refresh_index]
        self.app.model_refresh_output = ""
        self.app.model_refresh_error = ""
        curl = _curl_executable()
        if curl == "":
            self.app.model_refresh_proc = None
            if self.app.model_refresh_index + 1 < len(self.app.model_refresh_urls):
                self.app.model_refresh_index = self.app.model_refresh_index + 1
                self._launch_model_refresh_url()
                return
            self.app.model_refresh_state = "error"
            self.app.model_refresh_message = "未找到 curl.exe，无法获取模型列表"
            self.app.show_toast(self.app.model_refresh_message)
            self.app.win.invalidate()
            return
        args = [
            "-sS", "--max-time", "20", "-f",
            "-H", "Authorization: Bearer " + self.app.model_refresh_key,
            "-H", "Accept: application/json", url,
        ]
        proc = None
        try:
            proc = process.open(curl, args, "", {},
                                self._on_model_refresh_event)
        except Exception as exc:
            proc = None
            self.app.model_refresh_error = str(exc)
        if proc is None or int(proc.pid()) <= 0:
            reason = self.app.model_refresh_error
            if proc is not None:
                try:
                    reason = str(proc.error())
                except Exception:
                    reason = self.app.model_refresh_error
            self.app.model_refresh_proc = None
            if self.app.model_refresh_index + 1 < len(self.app.model_refresh_urls):
                self.app.model_refresh_index = self.app.model_refresh_index + 1
                self._launch_model_refresh_url()
                return
            self.app.model_refresh_state = "error"
            self.app.model_refresh_message = "无法启动 curl：" + _truncate_text(reason, 48)
            self.app.show_toast(self.app.model_refresh_message)
            self.app.win.invalidate()
            return
        self.app.model_refresh_proc = proc

    def _start_model_refresh(self):
        if self.app.model_refresh_state == "running":
            self.app.show_toast("正在刷新模型列表")
            return
        provider = self.app.model_state._provider_at_selection()
        if provider is None:
            self.app.show_toast("请先选择或新增模型服务")
            return
        base = str(provider.get("base_url", "")).strip()
        if base == "":
            self.app.show_toast("请先填写 API 路径")
            return
        urls = model_store.models_url_candidates(base)
        if len(urls) == 0:
            self.app.show_toast("API 路径无效")
            return
        self.app.model_refresh_provider_id = str(provider.get("id", ""))
        self.app.model_refresh_key = str(provider.get("api_key", ""))
        self.app.model_refresh_urls = urls
        self.app.model_refresh_index = 0
        self.app.model_refresh_state = "running"
        self.app.model_refresh_message = ""
        self.app.model_refresh_error = ""
        self.app.win.invalidate()
        self._launch_model_refresh_url()

    def _on_model_refresh_event(self, ev):
        if not isinstance(ev, dict):
            return
        kind = str(ev.get("event", ""))
        if kind == "stdout":
            self.app.model_refresh_output = self.app.model_refresh_output + str(
                ev.get("text", ""))
            return
        if kind == "stderr":
            text = str(ev.get("text", "")).strip()
            if text != "":
                self.app.model_refresh_error = text
            return
        if kind != "exit":
            return
        self.app.model_refresh_proc = None
        code = 0
        try:
            code = int(ev.get("code", 0))
        except Exception:
            code = 0
        if code == 0:
            models = model_store.parse_models_payload(
                self.app.model_refresh_output)
            if len(models) > 0:
                pid = self.app.model_refresh_provider_id
                count = model_store.replace_models(
                    self.app.model_store, pid, models)
                self.app.model_state._ensure_model_selection()
                self.app.chat_model_picker._sync_reasoning_levels()
                self.app.model_state._select_provider_index(
                    model_store.find_provider(self.app.model_store, pid))
                self.app.model_refresh_state = "ok"
                self.app.model_refresh_message = "已刷新 " + str(count) + " 个模型"
                self.app.show_toast(self.app.model_refresh_message)
                self.app.win.invalidate()
                return
            if self.app.model_refresh_error == "":
                self.app.model_refresh_error = "模型列表为空或响应无效"
        else:
            if self.app.model_refresh_error == "":
                self.app.model_refresh_error = "请求失败（退出码 " + str(code) + "）"
        if self.app.model_refresh_index + 1 < len(self.app.model_refresh_urls):
            self.app.model_refresh_index = self.app.model_refresh_index + 1
            self._launch_model_refresh_url()
            return
        self.app.model_refresh_state = "error"
        self.app.model_refresh_message = "刷新失败：" + _truncate_text(
            self.app.model_refresh_error, 60)
        self.app.show_toast(self.app.model_refresh_message)
        self.app.win.invalidate()
