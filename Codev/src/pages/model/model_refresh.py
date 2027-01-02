"""模型服务页获取模型列表与后台补全模型能力信息流程。"""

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
    """模型服务页获取模型列表与后台补全模型能力信息流程。"""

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
            self.app.show_toast("正在获取模型列表")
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

    def _start_catalog_fetch(self):
        # 能力目录只在用户选中模型后后台补全，不阻塞“获取模型列表”弹窗打开。
        if self.app.model_catalog_proc is not None:
            return
        self.app.model_catalog_attempted = True
        curl = _curl_executable()
        if curl == "":
            self._finish_catalog_refresh(False)
            return
        urls = model_store.model_catalog_urls()
        if len(urls) == 0:
            self._finish_catalog_refresh(False)
            return
        path = model_store.model_catalog_path()
        parent = os.path.dirname(path)
        if parent != "" and not os.path.isdir(parent):
            try:
                os.makedirs(parent)
            except Exception:
                pass
        tmp = path + ".tmp"
        # models.dev 对普通 UA 会返回 403，沿用已验证可用的 opencode UA。
        args = [
            "-sS", "--connect-timeout", "5", "--max-time", "15", "-f",
            "-A", "opencode/1.0", "-o", tmp, urls[0],
        ]
        proc = None
        try:
            proc = process.open(curl, args, "", {},
                                self._on_model_catalog_event)
        except Exception:
            proc = None
        if proc is None or int(proc.pid()) <= 0:
            self.app.model_catalog_proc = None
            self._finish_catalog_refresh(False)
            return
        self.app.model_catalog_proc = proc

    def _on_model_catalog_event(self, ev):
        if not isinstance(ev, dict):
            return
        if str(ev.get("event", "")) != "exit":
            return
        self.app.model_catalog_proc = None
        code = 0
        try:
            code = int(ev.get("code", 0))
        except Exception:
            code = 0
        self._finish_catalog_refresh(code == 0)

    def _finish_catalog_refresh(self, ok):
        self.app.model_catalog_proc = None
        self.app.model_catalog_attempted = True
        path = model_store.model_catalog_path()
        tmp = path + ".tmp"
        if ok and os.path.isfile(tmp):
            try:
                if os.path.isfile(path):
                    os.remove(path)
                os.rename(tmp, path)
            except Exception:
                pass
        if os.path.isfile(tmp):
            try:
                os.remove(tmp)
            except Exception:
                pass
        index = model_store.load_model_catalog_index()
        if not isinstance(index, dict):
            index = {}
        self.app.model_catalog_index = index
        self.app.model_catalog_loaded = True
        if len(index) > 0:
            if self.app.model_modal == "pick_models":
                self._enrich_pick_checked(index)
            if len(self.app.model_catalog_saved_targets) > 0:
                self._enrich_saved_targets(index)
        self.app.win.invalidate()

    def _schedule_pick_catalog_refresh(self):
        models = self.app.model_pick_models
        checked = self.app.model_pick_checked
        if len(models) == 0 or len(checked) == 0:
            return
        has_checked = False
        i = 0
        while i < len(checked):
            if checked[i]:
                has_checked = True
                break
            i = i + 1
        if not has_checked:
            return
        index = self.app.model_catalog_index
        if (self.app.model_catalog_loaded and isinstance(index, dict) and
                len(index) > 0):
            self._enrich_pick_checked(index)
            return
        if self.app.model_catalog_attempted:
            return
        if self.app.model_catalog_proc is None:
            self._start_catalog_fetch()

    def _schedule_saved_catalog_refresh(self, provider_id, model_ids):
        if provider_id == "" or len(model_ids) == 0:
            return
        index = self.app.model_catalog_index
        if (self.app.model_catalog_loaded and isinstance(index, dict) and
                len(index) > 0):
            self._enrich_saved_models(provider_id, model_ids, index)
            return
        targets = self.app.model_catalog_saved_targets
        bucket = targets.get(provider_id, None)
        if not isinstance(bucket, dict):
            bucket = {}
            targets[provider_id] = bucket
        i = 0
        while i < len(model_ids):
            bucket[str(model_ids[i])] = True
            i = i + 1
        if self.app.model_catalog_attempted:
            return
        if self.app.model_catalog_proc is None:
            self._start_catalog_fetch()

    def _enrich_pick_checked(self, index):
        models = self.app.model_pick_models
        checked = self.app.model_pick_checked
        changed = False
        i = 0
        while i < len(models):
            if i < len(checked) and checked[i]:
                old = models[i]
                enriched = model_store.enrich_model_with_catalog(old, index)
                if enriched != old:
                    models[i] = enriched
                    changed = True
            i = i + 1
        if changed:
            self.app.model_pick_list.notify()
            self.app.win.invalidate()

    def _enrich_saved_models(self, provider_id, model_ids, index):
        provider_index = model_store.find_provider(
            self.app.model_store, provider_id)
        if provider_index < 0:
            return
        providers = self.app.model_store.get("providers", [])
        provider = providers[provider_index]
        models = provider.get("models", [])
        wanted = {}
        i = 0
        while i < len(model_ids):
            wanted[str(model_ids[i])] = True
            i = i + 1
        changed = False
        i = 0
        while i < len(models):
            model = models[i]
            model_id = str(model.get("id", ""))
            if wanted.get(model_id, False):
                enriched = model_store.enrich_model_with_catalog(model, index)
                if enriched != model:
                    models[i] = enriched
                    changed = True
            i = i + 1
        if changed:
            model_store.save_store(self.app.model_store)
            self.app.chat_model_picker._sync_reasoning_levels()
            self.app.win.invalidate()

    def _enrich_saved_targets(self, index):
        targets = self.app.model_catalog_saved_targets
        for provider_id in targets:
            bucket = targets[provider_id]
            model_ids = []
            if isinstance(bucket, dict):
                for model_id in bucket:
                    model_ids.append(model_id)
            if len(model_ids) > 0:
                self._enrich_saved_models(provider_id, model_ids, index)
        self.app.model_catalog_saved_targets = {}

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
                # 直接展示接口返回的模型列表，能力目录稍后按勾选结果后台刷新。
                pid = self.app.model_refresh_provider_id
                if self.app.model_dialog._open_model_pick(pid, models):
                    self.app.model_refresh_state = "ok"
                    self.app.model_refresh_message = (
                        "已获取 " + str(len(models)) + " 个模型")
                    self.app.show_toast(
                        self.app.model_refresh_message + "，请勾选要使用的模型")
                    self.app.win.invalidate()
                    return
                self.app.model_refresh_error = "模型服务已不存在"
            elif self.app.model_refresh_error == "":
                self.app.model_refresh_error = "模型列表为空或响应无效"
        else:
            if self.app.model_refresh_error == "":
                self.app.model_refresh_error = "请求失败（退出码 " + str(code) + "）"
        if self.app.model_refresh_index + 1 < len(self.app.model_refresh_urls):
            self.app.model_refresh_index = self.app.model_refresh_index + 1
            self._launch_model_refresh_url()
            return
        self.app.model_refresh_state = "error"
        self.app.model_refresh_message = "获取失败：" + _truncate_text(
            self.app.model_refresh_error, 60)
        self.app.show_toast(self.app.model_refresh_message)
        self.app.win.invalidate()
