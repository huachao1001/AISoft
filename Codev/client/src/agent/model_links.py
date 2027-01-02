"""只在内存中合并已接入的模型，远端不能指定本机请求地址或令牌。"""

from src.pages.remote.device_info import display_name


def clean_catalog(data):
    result = []
    if not isinstance(data, list):
        return result
    seen = []
    for item in data[:32]:
        if not isinstance(item, dict):
            continue
        source = item.get("id")
        name = item.get("name")
        models = item.get("models")
        if not isinstance(source, str) or len(source) != 32 or source in seen:
            continue
        valid = True
        for ch in source:
            if ch not in "0123456789abcdef":
                valid = False
        if not valid or not isinstance(name, str) or not isinstance(models, list):
            continue
        ids = []
        for model in models[:256]:
            if not isinstance(model, str) or not model or len(model) > 256 or model in ids:
                continue
            # IDs reach the app-server command line, including Windows .cmd launchers.
            valid = True
            for ch in model:
                if ch not in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./:-+@":
                    valid = False
            if valid:
                ids.append(model)
        if ids:
            seen.append(source)
            wire = "chat" if item.get("wire") == "chat" else "responses"
            label = name.replace("\r", " ").replace("\n", " ").strip()[:80]
            contexts = {}
            if isinstance(item.get("contexts"), dict):
                for mid in ids:
                    value = item["contexts"].get(mid)
                    if isinstance(value, int) and 0 < value <= 10000000:
                        contexts[mid] = value
            result.append({"id": source, "name": label or source[:8], "wire": wire,
                           "models": ids, "contexts": contexts})
    return result


def imported_providers(device, access, catalog):
    providers = []
    port = access.get("port", 0)
    if not port:
        return providers
    for src in catalog:
        key = src["id"]
        allow = access.get("imports", {}).get(key, [])
        token = access.get("tokens", {}).get(key)
        models = []
        for mid in src["models"]:
            if mid in allow:
                model = {"id": mid, "name": mid}
                if mid in src["contexts"]:
                    model["context"] = src["contexts"][mid]
                models.append(model)
        if not models or not token:
            continue
        peer = device["id"]
        label = device.get("name") or display_name(device)
        providers.append({
            "id": "codev_remote_" + peer + "_" + key,
            "name": src["name"], "device": label, "peer": peer,
            "wire_api": src["wire"], "base_url": "http://127.0.0.1:" + str(port) + "/v1",
            "remote_token": token, "models": models,
        })
    return providers


class ModelLinks:
    def __init__(self, manager):
        self.manager = manager
        self.access = {}
        self.transport = False
        self.catalog = {}

    def status(self, data):
        self.access = data.get("modelAccess", {})
        self.transport = data.get("transport", False)
        for peer in list(self.catalog):
            if not self.manager.connected(peer, self.catalog[peer]["epoch"]):
                self.catalog.pop(peer)
        # Only make configured connections during startup. Others are
        # discovered on demand from the device page.
        self.sync()
        if self.transport:
            self.discover(False, True)

    def discover(self, force, saved_only=False):
        for device in self.manager.host.devices:
            peer = device["id"]
            if not self.manager.connected(peer, device.get("epoch")):
                continue
            if saved_only and not self.access.get(peer, {}).get("imports"):
                continue
            info = self.catalog.get(peer, {})
            if info.get("loading") or (info and not force):
                continue
            self.catalog[peer] = {"loading": True, "epoch": device["epoch"],
                                  "sources": info.get("sources", [])}
            self.manager.send(peer, "model.catalog", {})

    def receive(self, peer, data):
        self.catalog[peer] = {"epoch": self.manager.device(peer)["epoch"],
                              "sources": clean_catalog(data.get("result")),
                              "error": data.get("error", "")}
        self.sync()
        self.manager.devices.refresh()

    def sync(self):
        providers = []
        if self.transport:
            for device in self.manager.host.devices:
                peer = device["id"]
                if self.manager.connected(peer, device.get("epoch")):
                    info = self.catalog.get(peer, {})
                    providers = providers + imported_providers(
                        device, self.access.get(peer, {}), info.get("sources", []))
        self.manager.app.chat_model_picker.set_remote_providers(providers)
